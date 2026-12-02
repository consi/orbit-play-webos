// SPDX-License-Identifier: AGPL-3.0-only
#include "core/util.h"

#include <arpa/inet.h>
#include <string.h>
#include <sys/resource.h>

void flow_err_set(FlowErr *err, const char *code, const char *msg)
{
	if(!err)
		return;
	memset(err, 0, sizeof(*err));
	STRSET(err->code, code);
	STRSET(err->msg, msg);
}

bool is_hex64(const char *s)
{
	if(!s || strlen(s) != 64)
		return false;
	for(; *s; s++)
		if(!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f')))
			return false;
	return true;
}

void hex_encode(char *out, const uint8_t *bytes, size_t n)
{
	for(size_t i = 0; i < n; i++)
		sprintf(out + i * 2, "%02x", bytes[i]);
}

bool hex_decode(uint8_t *out, const char *s, size_t n)
{
	if(!s || strlen(s) != n * 2)
		return false;
	for(size_t i = 0; i < n; i++)
	{
		unsigned v;
		if(sscanf(s + i * 2, "%2x", &v) != 1)
			return false;
		out[i] = (uint8_t)v;
	}
	return true;
}

bool lan_address(const char *value, char *out, size_t out_size, FlowErr *err)
{
	struct in_addr a;
	if(!value || inet_pton(AF_INET, value, &a) != 1)
	{
		flow_err_set(err, "address", "Enter your PS5's local IPv4 address, as shown in its network settings.");
		return false;
	}
	uint32_t ip = ntohl(a.s_addr);
	bool private_net = (ip >> 24) == 10 || (ip >> 20) == (0xAC100000u >> 20) || (ip >> 16) == 0xC0A8;
	if(!private_net)
	{
		flow_err_set(err, "address", "Use a private local address. Orbit Play connects only on your home network.");
		return false;
	}
	inet_ntop(AF_INET, &a, out, (socklen_t)out_size);
	return true;
}

bool thread_priority(int nice_value)
{
	// On Linux, "process" 0 here is the calling thread.
	return setpriority(PRIO_PROCESS, 0, nice_value) == 0;
}
