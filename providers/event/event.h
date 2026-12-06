#ifndef AGENTLANG_EVENT_PROVIDER_H
#define AGENTLANG_EVENT_PROVIDER_H

#include "agentlang_rt.h"

al_handle_t al_event_open(al_ctx_t *ctx);
int64_t al_event_add(al_ctx_t *ctx, al_handle_t h, uint64_t value);
int64_t al_event_take(al_ctx_t *ctx, al_handle_t h);
bool al_event_close(al_ctx_t *ctx, al_handle_t h);

#endif
