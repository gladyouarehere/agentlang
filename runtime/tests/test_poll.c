#define _XOPEN_SOURCE 700
#include "agentlang_resource.h"
#include "agentlang_host_base.h"

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <unistd.h>

#define MS UINT64_C(1000000)

static void recorded_input(void)
{
    al_resources_t table = {0};
    al_ctx_host_t host = {.resources = &table};
    al_ctx_t ctx = {.host = &host};
    int a[2], b[2];
    assert(pipe(a) == 0 && pipe(b) == 0);
    al_handle_t first = al_resource_adopt(&ctx, AL_RESOURCE_EVENT, a[0]);
    al_handle_t second = al_resource_adopt(&ctx, AL_RESOURCE_EVENT, b[0]);
    uint64_t now = 1000 * MS;

    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT, first, 4, POLLIN) == 0);
    assert(al_resources_poll_timer(&ctx, 9, 10, now) == 0);
    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT, second, 1, POLLIN) == 0);
    assert(al_resources_poll_timer(&ctx, 2, 10, now) == 0);
    assert(al_resources_poll_timer(&ctx, 2, 0, now) == -EEXIST);
    assert(al_resources_poll_timer(&ctx, 0, 0, now) == -EINVAL);
    assert(al_resources_poll_timer(&ctx, UINT64_MAX, 0, now) == -EINVAL);
    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT + 1, first, 3, POLLIN) == -EBADF);
    assert(al_resources_poll_next(&ctx, now) == 0);

    al_resources_poll_wait(&ctx, 30, now);
    struct pollfd fds[AL_POLL_LIMIT];
    uint64_t deadline;
    assert(al_resources_poll_fds(&table, fds, &deadline) == 2);
    assert(deadline == now + 10 * MS);
    assert(write(a[1], "a", 1) == 1 && write(b[1], "b", 1) == 1);
    assert(al_resources_poll_next(&ctx, now + 10 * MS) == 1);
    assert(al_resources_poll_next(&ctx, now + 10 * MS) == 2);
    assert(al_resources_poll_next(&ctx, now + 10 * MS) == 4);
    assert(al_resources_poll_next(&ctx, now + 10 * MS) == 9);
    assert(al_resources_poll_next(&ctx, now + 10 * MS) == 0);

    assert(al_resources_poll_timer(&ctx, 20, 1, now) == 0);
    assert(al_resources_poll_cancel(&ctx, 20));
    assert(!al_resources_poll_cancel(&ctx, 20));
    assert(al_resources_poll_next(&ctx, now + MS) == 0);
    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT, first, 21, POLLIN) == 0);
    al_resources_begin(&table);
    assert(al_resource_close(&ctx, AL_RESOURCE_EVENT, first));
    assert(al_resources_poll_timer(&ctx, 22, 0, now) == 0);
    al_resources_poll_wait(&ctx, 1, now);
    al_resources_finish(&table, false);
    assert(table.poll.wait_deadline_ns == now + 30 * MS);
    assert(al_resources_poll_next(&ctx, now) == 21);
    assert(al_resources_poll_next(&ctx, now) == 0);

    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT, first, 23, POLLIN) == 0);
    assert(al_resource_close(&ctx, AL_RESOURCE_EVENT, first));
    assert(al_resources_poll_next(&ctx, now) == 0);
    int replacement = dup(b[0]);
    assert(replacement >= 0);
    al_handle_t newer = al_resource_adopt(&ctx, AL_RESOURCE_EVENT, replacement);
    assert(newer.index == first.index && newer.gen != first.gen);
    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT, first, 24, POLLIN) == -EBADF);
    assert(al_resources_poll_watch(&ctx, AL_RESOURCE_EVENT, newer, 24, POLLIN) == 0);
    assert(al_resources_poll_next(&ctx, now) == 24);

    al_resources_destroy(&table);
    close(a[1]);
    close(b[1]);
}

int main(void)
{
    recorded_input();
    recorded_input();
    al_resources_t table = {0};
    al_ctx_host_t host = {.resources = &table};
    al_ctx_t ctx = {.host = &host};
    for (uint64_t id = 1; id <= AL_POLL_LIMIT; id++)
        assert(al_resources_poll_timer(&ctx, id, 100, 0) == 0);
    assert(al_resources_poll_timer(&ctx, AL_POLL_LIMIT + 1, 0, 0) == -ENOSPC);
    assert(al_resources_poll_cancel(&ctx, 17));
    assert(al_resources_poll_timer(&ctx, AL_POLL_LIMIT + 1, 0, 0) == 0);
    assert(al_resources_poll_next(&ctx, 0) == AL_POLL_LIMIT + 1);
    al_resources_poll_wait(&ctx, 1, UINT64_MAX - 1);
    assert(table.poll.wait_deadline_ns == UINT64_MAX);
    return 0;
}
