/* base C1, code-only: the second step writes the state, then spins on safepoints. */
#define TM_STEP TM_STEP_STALL
#define TM_IR IR_TM_STALL
#define TM_BASE IR_C1
#include "cell_tm_counter.h"
