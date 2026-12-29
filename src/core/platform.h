// Platform hooks for the portable core.
#ifndef PLATFORM_H
#define PLATFORM_H

#if defined(PICO_BUILD) || defined(PICO_PLATFORM)
#include "pico.h"
// hot code runs from SRAM, not through the XIP cache
#define PLATFORM_HOT(f) __not_in_flash_func(f)
#define PLATFORM_RAM_DATA __not_in_flash("ns1")
#else
#define PLATFORM_HOT(f) f
#define PLATFORM_RAM_DATA
#endif

#endif
