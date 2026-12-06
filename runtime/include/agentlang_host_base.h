#ifndef AGENTLANG_HOST_BASE_H
#define AGENTLANG_HOST_BASE_H

/* What al_ctx_t.host points to; private to the host and its providers. */
struct al_guard;
struct al_domain;

typedef struct al_ctx_host {
    struct al_guard *guard;
    struct al_domain *domain;
    void *user;
    struct al_resources *resources;
} al_ctx_host_t;

#endif
