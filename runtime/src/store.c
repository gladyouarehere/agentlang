#define _XOPEN_SOURCE 700
/* Durable generation store (DESIGN.md §7.8). Placeholder until the journal lands. */
#include "agentlang_store.h"

const al_host_ext_t al_ext_store = {.name = "store", .usage = NULL};
