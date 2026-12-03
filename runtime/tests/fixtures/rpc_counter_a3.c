/* test_rpc: a valid program-changing patch of counter C1 whose step adds 3. */
#define FIXTURE_COUNTER
#define COUNTER_IR H64("a3a3a3a3")
#define COUNTER_BASE IR_C1
#define COUNTER_MULT 3
#include "cell_fixture.h"
