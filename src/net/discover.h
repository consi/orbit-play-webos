// SPDX-License-Identifier: AGPL-3.0-only
// Finds PlayStations on the local network with Remote Play's own discovery
// broadcast, so the address rarely needs typing.
#pragma once
#include <stdbool.h>

#define DISCOVER_MAX 8

typedef struct
{
	char host[48];
	char name[64];
	bool ps5;
	bool ready; // awake (not in rest mode)
} Discovered;

void discover_start(void);
void discover_stop(void);
int discover_list(Discovered *out, int max);
