/* base C1, code-only, imports the clock: steps 1, 2, 3 take 15, 30, 5 ms. */
#define TM_STEP TM_STEP_SCHED
#define TM_IR IR_TM_SCHED
#define TM_BASE IR_C1
#include "cell_tm_counter.h"
