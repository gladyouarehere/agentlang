/* Counter patch (base C1) importing al_log_str under a canonical signature that
 * differs from the platform's in one byte: E_IMPORT_UNAVAILABLE. */
#include "agentlang_rt.h"

#define al_cell_describe al_fx_base_describe
const al_cell_descriptor_t *al_fx_base_describe(void);
#define FIXTURE_COUNTER
#define COUNTER_IR H64("c9c9c9c9")
#define COUNTER_BASE IR_C1
#define COUNTER_IMPORT IMPORT_LOG
#define COUNTER_CAP_NAME "log"
#define COUNTER_DESTROY 1
#include "cell_fixture.h"
#undef al_cell_describe

/* "... -> void" with its last byte changed. */
static const al_import_t badsig_imports[] = {{"al_log_str", "fn al_log_str(in str) caps [log] -> voif", "log"}};

static al_cell_descriptor_t badsig_descriptor;

const al_cell_descriptor_t *al_cell_describe(void)
{
    badsig_descriptor = *al_fx_base_describe();
    badsig_descriptor.imports = badsig_imports;
    return &badsig_descriptor;
}
