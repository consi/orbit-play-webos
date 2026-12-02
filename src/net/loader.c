// SPDX-License-Identifier: AGPL-3.0-only
#include "net/loader.h"
#include "core/http.h"
#include "core/json.h"
#include "core/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NAME "orbit-play.elf"
#define UPLOAD_SLOT "local/orbit-play"

static HttpResult manager(const char *host, int port, const char *path, const void *body, size_t len, bool action,
                          int timeout_ms, HttpResponse *res)
{
	char headers[160] = "";
	if(body)
		strcat(headers, "Content-Type: application/octet-stream\r\n");
	if(action || body)
		strcat(headers, "X-PLDMGR-Request: 1\r\n");
	return http_request(host, port, (action || body) ? "POST" : "GET", path, headers, body, len, timeout_ms, 1024 * 1024,
	                    res);
}

// Payload Manager's stored payload paths; since 0.6.0 also "items" with slots.
static JVal *listing(const char *host, int port, int timeout_ms)
{
	HttpResponse res;
	if(manager(host, port, "/list_payloads", NULL, 0, false, timeout_ms, &res) != HTTP_OK)
		return NULL;
	JVal *data = res.status == 200 ? json_parse(res.body, res.body_len) : NULL;
	http_response_free(&res);
	JVal *payloads = json_get(data, "payloads");
	if(!payloads || payloads->type != J_ARR)
	{
		json_free(data);
		return NULL;
	}
	return data;
}

static bool body_ok(const HttpResponse *res)
{
	if(res->status != 200 || !res->body)
		return false;
	const char *b = res->body;
	while(*b == ' ' || *b == '\n' || *b == '\r')
		b++;
	return !strncmp(b, "OK", 2);
}

static bool url_part(char *out, size_t cap, const char *s)
{
	size_t o = 0;
	for(; *s; s++)
	{
		unsigned char c = (unsigned char)*s;
		bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("-_.~", c);
		if(o + 4 >= cap)
			return false;
		if(plain)
			out[o++] = (char)c;
		else
			o += (size_t)snprintf(out + o, cap - o, "%%%02X", c);
	}
	out[o] = 0;
	return true;
}

static bool start_with_manager(const char *host, int port, const uint8_t *elf, size_t len, FlowErr *err)
{
	HttpResponse res;
	HttpResult r = manager(host, port, "/manage:upload?filename=" NAME "&mode=replace", elf, len, true, 180000, &res);
	bool ok = r == HTTP_OK && body_ok(&res);
	http_response_free(&res);
	if(!ok)
	{
		flow_err_set(err, "loader_failed", "Payload Manager did not confirm the upload. Check the PS5, then try again.");
		return false;
	}
	JVal *data = listing(host, port, 15000);
	if(!data)
	{
		flow_err_set(err, "loader_failed", "Payload Manager stopped responding after the upload. Nothing was started.");
		return false;
	}
	// Prefer the item in our upload slot; otherwise any stored path ending in our name.
	const char *target = NULL;
	int matches = 0;
	JVal *items = json_get(data, "items");
	for(JVal *it = items && items->type == J_ARR ? items->child : NULL; it; it = it->next)
	{
		const char *slot = json_str(it, "slot"), *path = json_str(it, "path");
		if(slot && path && !strcmp(slot, UPLOAD_SLOT))
		{
			target = path;
			matches = 1;
		}
	}
	if(!target)
		for(JVal *p = json_get(data, "payloads")->child; p; p = p->next)
		{
			size_t pl = p->type == J_STR ? strlen(p->s) : 0;
			if(pl > strlen(NAME) && !strcmp(p->s + pl - strlen(NAME), NAME) && p->s[pl - strlen(NAME) - 1] == '/')
			{
				target = p->s;
				matches++;
			}
		}
	if(!target || matches != 1 || target[0] != '/' || strstr(target, "/../") || strlen(target) > 1024)
	{
		json_free(data);
		flow_err_set(err, "loader_failed", matches > 1 ? "Payload Manager lists more than one Orbit Play helper. Start it from Payload Manager on the PS5."
		                                               : "The uploaded helper was not listed by Payload Manager.");
		return false;
	}
	char path[3200] = "/loadpayload:";
	size_t o = strlen(path);
	char seg[1100];
	const char *s = target;
	while(*s)
	{
		const char *slash = strchr(s + 1, '/');
		size_t n = slash ? (size_t)(slash - s) : strlen(s);
		char part[1100];
		memcpy(part, s + 1, n - 1);
		part[n - 1] = 0;
		if(!url_part(seg, sizeof(seg), part) || o + strlen(seg) + 2 >= sizeof(path))
			break;
		o += (size_t)snprintf(path + o, sizeof(path) - o, "/%s", seg);
		s += n;
	}
	json_free(data);
	r = manager(host, port, path, NULL, 0, true, 15000, &res);
	ok = r == HTTP_OK && body_ok(&res);
	http_response_free(&res);
	if(!ok)
	{
		flow_err_set(err, "launch_unconfirmed", "Payload Manager received the helper but did not confirm starting it. Check Payload Manager on the PS5.");
		return false;
	}
	return true;
}

bool loader_start_helper(const char *host, const uint8_t *elf, size_t elf_len, int manager_port, int loader_port,
                         const char **method, FlowErr *err)
{
	*method = "";
	JVal *probe = listing(host, manager_port, 4000);
	if(probe)
	{
		json_free(probe);
		log_msg("loader: using Payload Manager on port %d", manager_port);
		if(start_with_manager(host, manager_port, elf, elf_len, err))
		{
			*method = "payload-manager";
			return true;
		}
		if(!strcmp(err->code, "launch_unconfirmed"))
		{
			*method = "unconfirmed";
			return true; // never upload or launch twice
		}
		return false;
	}
	// A raw ELF loader takes the whole file over one TCP connection.
	int fd = tcp_connect(host, loader_port, 4000);
	if(fd < 0)
	{
		flow_err_set(err, "loader_unavailable",
		             "Neither Payload Manager nor an ELF loader answered on the PS5. Load the jailbreak and open Payload Manager or the ELF loader, then try again.");
		return false;
	}
	log_msg("loader: sending the helper to the ELF loader on port %d", loader_port);
	bool ok = send_all(fd, elf, elf_len);
	close(fd);
	if(!ok)
	{
		flow_err_set(err, "loader_failed", "The ELF loader stopped receiving the helper. Check the PS5, then try again.");
		return false;
	}
	*method = "elf-loader";
	return true;
}

bool loader_manager_stop(const char *host, int manager_port, long long pid, FlowErr *err)
{
	char path[64];
	snprintf(path, sizeof(path), "/process_kill?pid=%lld", pid);
	HttpResponse res;
	HttpResult r = manager(host, manager_port, path, NULL, 0, true, 15000, &res);
	JVal *reply = r == HTTP_OK && res.status == 200 ? json_parse(res.body, res.body_len) : NULL;
	http_response_free(&res);
	bool ok = json_is_true(reply, "ok");
	json_free(reply);
	if(!ok)
		flow_err_set(err, "replace_manual", "Payload Manager could not stop the running helper. Stop it in Payload Manager on the PS5, or restart the PS5.");
	return ok;
}
