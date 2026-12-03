/* test_rpc: a code-only patch of counter C1 whose step writes count = 999, logs
 * "rpc-p999" and spins on safepoints until it is interrupted. */
#define RPC_SLOW 2
#include "rpc_counter_migspin.c"
