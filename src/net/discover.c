// SPDX-License-Identifier: AGPL-3.0-only
#include "net/discover.h"
#include "core/log.h"
#include "core/util.h"

#include <arpa/inet.h>
#include <chiaki/discovery.h>
#include <chiaki/discoveryservice.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ChiakiDiscoveryService g_service;
static bool g_running;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static Discovered g_hosts[DISCOVER_MAX];
static int g_count;

static void hosts_cb(ChiakiDiscoveryHost *hosts, size_t count, void *user)
{
	(void)user;
	pthread_mutex_lock(&g_lock);
	g_count = 0;
	for(size_t i = 0; i < count && g_count < DISCOVER_MAX; i++)
	{
		ChiakiDiscoveryHost *h = &hosts[i];
		if(!h->host_addr)
			continue;
		Discovered *d = &g_hosts[g_count++];
		memset(d, 0, sizeof(*d));
		STRSET(d->host, h->host_addr);
		STRSET(d->name, h->host_name ? h->host_name : "PlayStation");
		d->ps5 = chiaki_discovery_host_is_ps5(h);
		d->ready = h->state == CHIAKI_DISCOVERY_HOST_STATE_READY;
		static char seen[DISCOVER_MAX][48];
		bool known = false;
		for(int k = 0; k < DISCOVER_MAX; k++)
			known |= !strcmp(seen[k], d->host);
		if(!known)
		{
			for(int k = 0; k < DISCOVER_MAX; k++)
				if(!seen[k][0])
				{
					STRSET(seen[k], d->host);
					break;
				}
			log_msg("discover: %s \"%s\" %s %s", d->host, d->name, d->ps5 ? "PS5" : "PS4", d->ready ? "ready" : "standby");
		}
	}
	pthread_mutex_unlock(&g_lock);
}

void discover_start(void)
{
	if(g_running)
		return;
	log_msg("discover: searching");
	ChiakiDiscoveryServiceOptions opt;
	memset(&opt, 0, sizeof(opt));
	opt.ping_ms = 1500;
	opt.ping_initial_ms = 100;
	opt.hosts_max = DISCOVER_MAX;
	opt.host_drop_pings = 4;
	opt.cb = hosts_cb;
	struct sockaddr_in all;
	memset(&all, 0, sizeof(all));
	all.sin_family = AF_INET;
	all.sin_addr.s_addr = htonl(INADDR_BROADCAST);
	opt.send_addr = (struct sockaddr_storage *)&all;
	opt.send_addr_size = sizeof(all);

	// Also each interface's own broadcast address: some routers drop 255.255.255.255.
	struct sockaddr_storage bcast[4];
	struct ifaddrs *ifs = NULL;
	if(getifaddrs(&ifs) == 0)
	{
		for(struct ifaddrs *i = ifs; i && opt.broadcast_num < 4; i = i->ifa_next)
		{
			if(!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_BROADCAST) ||
			   (i->ifa_flags & IFF_LOOPBACK) || !i->ifa_broadaddr)
				continue;
			memset(&bcast[opt.broadcast_num], 0, sizeof(bcast[0]));
			memcpy(&bcast[opt.broadcast_num], i->ifa_broadaddr, sizeof(struct sockaddr_in));
			opt.broadcast_num++;
		}
		freeifaddrs(ifs);
	}
	opt.broadcast_addrs = opt.broadcast_num ? bcast : NULL;
	if(chiaki_discovery_service_init(&g_service, &opt, log_chiaki()) == CHIAKI_ERR_SUCCESS)
		g_running = true;
	else
		log_msg("discover: could not start");
}

void discover_stop(void)
{
	if(!g_running)
		return;
	chiaki_discovery_service_fini(&g_service);
	g_running = false;
}

int discover_list(Discovered *out, int max)
{
	pthread_mutex_lock(&g_lock);
	int n = g_count < max ? g_count : max;
	memcpy(out, g_hosts, sizeof(Discovered) * (size_t)n);
	pthread_mutex_unlock(&g_lock);
	return n;
}
