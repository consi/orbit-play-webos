// SPDX-License-Identifier: AGPL-3.0-only
// Start the bundled PS5 helper through Payload Manager (web API) or a raw TCP ELF loader.
#pragma once
#include "core/util.h"

#include <stddef.h>
#include <stdint.h>

#define LOADER_MANAGER_PORT 8084
#define LOADER_ELF_PORT 9021

// Returns true when a loader accepted the helper. *method is "payload-manager",
// "elf-loader" or "unconfirmed" (sent, but the launch was not acknowledged).
bool loader_start_helper(const char *host, const uint8_t *elf, size_t elf_len, int manager_port, int loader_port,
                         const char **method, FlowErr *err);
// Stop a process through Payload Manager (as its own Stop does).
bool loader_manager_stop(const char *host, int manager_port, long long pid, FlowErr *err);
