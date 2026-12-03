/* test_rpc: a root cell whose step spins on safepoints until it is interrupted. */
#define FIXTURE_FLOCK
#define FLOCK_IR H64("5b5b5b5b")
#define FLOCK_STEP FSTEP_SPIN
#include "cell_fixture.h"
