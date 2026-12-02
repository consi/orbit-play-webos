// SPDX-License-Identifier: AGPL-3.0-only
#include "core/http.h"
#include "core/json.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int tcp_connect(const char *host, int port, int timeout_ms)
{
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)port);
	if(inet_pton(AF_INET, host, &addr.sin_addr) != 1)
	{
		errno = EINVAL;
		return -1;
	}
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if(fd < 0)
		return -1;
	int flags = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	int r = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
	if(r < 0 && errno != EINPROGRESS)
	{
		int e = errno;
		close(fd);
		errno = e;
		return -1;
	}
	if(r < 0)
	{
		struct pollfd pfd = { fd, POLLOUT, 0 };
		r = poll(&pfd, 1, timeout_ms);
		if(r <= 0)
		{
			close(fd);
			errno = r == 0 ? ETIMEDOUT : errno;
			return -1;
		}
		int err = 0;
		socklen_t len = sizeof(err);
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
		if(err)
		{
			close(fd);
			errno = err;
			return -1;
		}
	}
	fcntl(fd, F_SETFL, flags);
	struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	int one = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	return fd;
}

bool send_all(int fd, const void *data, size_t len)
{
	const char *p = data;
	while(len)
	{
		ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
		if(n < 0 && errno == EINTR)
			continue;
		if(n <= 0)
			return false;
		p += n;
		len -= (size_t)n;
	}
	return true;
}

// Decode a chunked body in place; returns the new length or -1.
static long dechunk(char *body, size_t len)
{
	size_t in = 0, out = 0;
	for(;;)
	{
		char *eol = memmem(body + in, len - in, "\r\n", 2);
		if(!eol)
			return -1;
		unsigned long size = strtoul(body + in, NULL, 16);
		in = (size_t)(eol - body) + 2;
		if(size == 0)
			return (long)out;
		if(in + size > len)
			return -1;
		memmove(body + out, body + in, size);
		out += size;
		in += size + 2;
		if(in > len)
			return -1;
	}
}

HttpResult http_request(const char *host, int port, const char *method, const char *path, const char *headers,
                        const void *body, size_t body_len, int timeout_ms, size_t limit, HttpResponse *out)
{
	memset(out, 0, sizeof(*out));
	int fd = tcp_connect(host, port, timeout_ms);
	if(fd < 0)
		return errno == ECONNREFUSED ? HTTP_REFUSED : HTTP_NETWORK;

	SBuf req;
	sb_init(&req);
	sb_printf(&req, "%s %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\nAccept-Encoding: identity\r\n", method, path,
	          host, port);
	if(body_len || !strcmp(method, "POST"))
		sb_printf(&req, "Content-Length: %zu\r\n", body_len);
	if(headers)
		sb_puts(&req, headers);
	sb_puts(&req, "\r\n");
	bool sent = send_all(fd, req.buf, req.len) && (!body_len || send_all(fd, body, body_len));
	sb_free(&req);
	if(!sent)
	{
		close(fd);
		return HTTP_NETWORK;
	}

	size_t cap = 4096, len = 0, max = limit + 16384;
	char *buf = malloc(cap + 1);
	if(!buf)
	{
		close(fd);
		return HTTP_NETWORK;
	}
	HttpResult result = HTTP_OK;
	size_t body_at = 0, want = SIZE_MAX; // where the body starts, and its Content-Length
	for(;;)
	{
		if(len == cap)
		{
			if(cap >= max)
			{
				result = HTTP_PROTOCOL;
				break;
			}
			cap *= 2;
			char *nb = realloc(buf, cap + 1);
			if(!nb)
			{
				result = HTTP_NETWORK;
				break;
			}
			buf = nb;
		}
		ssize_t n = recv(fd, buf + len, cap - len, 0);
		if(n < 0 && errno == EINTR)
			continue;
		if(n < 0)
		{
			result = len ? HTTP_OK : HTTP_NETWORK; // a server that never closes still answered
			break;
		}
		if(n == 0)
			break;
		len += (size_t)n;
		// Stop early once a Content-Length body is complete.
		buf[len] = 0;
		if(!body_at)
		{
			char *hdr_end = strstr(buf, "\r\n\r\n");
			if(hdr_end)
			{
				body_at = (size_t)(hdr_end + 4 - buf);
				char *cl = strcasestr(buf, "\r\ncontent-length:");
				want = cl && cl < hdr_end ? (size_t)strtoul(cl + 17, NULL, 10) : SIZE_MAX;
			}
		}
		if(body_at && want != SIZE_MAX && len >= body_at + want)
			break;
	}
	close(fd);
	if(result != HTTP_OK)
	{
		free(buf);
		return result;
	}
	buf[len] = 0;
	char *hdr_end = strstr(buf, "\r\n\r\n");
	int status = 0;
	if(!hdr_end || sscanf(buf, "HTTP/1.%*d %d", &status) != 1)
	{
		free(buf);
		return HTTP_PROTOCOL;
	}
	*hdr_end = 0;
	bool chunked = strcasestr(buf, "\r\ntransfer-encoding: chunked") != NULL;
	char *b = hdr_end + 4;
	size_t blen = len - (size_t)(b - buf);
	memmove(buf, b, blen);
	buf[blen] = 0;
	if(chunked)
	{
		long n = dechunk(buf, blen);
		if(n < 0)
		{
			free(buf);
			return HTTP_PROTOCOL;
		}
		blen = (size_t)n;
		buf[blen] = 0;
	}
	if(blen > limit)
	{
		free(buf);
		return HTTP_PROTOCOL;
	}
	out->status = status;
	out->body = buf;
	out->body_len = blen;
	return HTTP_OK;
}

void http_response_free(HttpResponse *r)
{
	free(r->body);
	memset(r, 0, sizeof(*r));
}
