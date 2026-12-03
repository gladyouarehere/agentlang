/* test_rpc: a code-only patch of rpc_flock_spin whose step adds 10. */
#define FIXTURE_FLOCK
#define FLOCK_IR H64("5c5b5c5b")
#define FLOCK_BASE H64("5b5b5b5b")
#define FLOCK_STEP FSTEP_PLUS10
#include "cell_fixture.h"
