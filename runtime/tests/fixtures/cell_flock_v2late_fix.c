/* Code-only repair of cell_flock_v2late (same state type, growing step): it
 * supersedes the late-trapping generation and retains that generation's
 * snapshot for a snapshot rollback. */
#define FIXTURE_FLOCK
#define FLOCK_IR H64("fa7efb0b")
#define FLOCK_BASE H64("fa7efa7e")
#define FLOCK_STATE 2
#define FLOCK_STEP FSTEP_GROW
#include "cell_fixture.h"
