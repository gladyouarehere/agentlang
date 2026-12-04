#define _XOPEN_SOURCE 700
#include <stdint.h>
#include <stddef.h>

/* No linked host/provider profile has a finite reviewed bound. Keep this in a
 * separate object: qualification inspects the full dispatcher in the final ELF. */
const size_t al_native_service_bound = SIZE_MAX;
