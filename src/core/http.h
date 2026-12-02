// SPDX-License-Identifier: AGPL-3.0-only
// Minimal blocking HTTP/1.1 client for numeric LAN addresses (no DNS, no proxy).
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct
{
	int status;
	char *body; // NUL-terminated
	size_t body_len;
} HttpResponse;

typedef enum
{
	HTTP_OK = 0,
	HTTP_REFUSED = -1,  // something answered at the address and refused the port
	HTTP_NETWORK = -2,  // timeout, unreachable, reset
	HTTP_PROTOCOL = -3, // malformed or oversized answer
} HttpResult;

// `headers` is extra "Name: value\r\n" lines (may be NULL). A body is sent with
// its Content-Length; POST without a body sends Content-Length: 0.
HttpResult http_request(const char *host, int port, const char *method, const char *path, const char *headers,
                        const void *body, size_t body_len, int timeout_ms, size_t limit, HttpResponse *out);
void http_response_free(HttpResponse *r);

// Open a TCP connection with a connect timeout; returns the fd or -1 (errno set).
int tcp_connect(const char *host, int port, int timeout_ms);
bool send_all(int fd, const void *data, size_t len);
