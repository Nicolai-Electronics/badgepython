/*
 * Storage for the spinlock behind MICROPY_BEGIN_ATOMIC_SECTION() and
 * MICROPY_END_ATOMIC_SECTION() (see mpconfigport.h). It has to be one
 * shared object, so it can't live in the header.
 */

#include "freertos/FreeRTOS.h"

portMUX_TYPE mp_atomic_mux = portMUX_INITIALIZER_UNLOCKED;
