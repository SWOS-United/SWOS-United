/* xbla_hil.h -- the Xbox 360 game's highlights played as a replay (src/xbla_hil.c). */
#ifndef XBLA_HIL_H
#define XBLA_HIL_H

#include "game_types.h"

/* 1 when the file is the Xbox 360 game's .HIL */
int32_t XblaHil_Is(const uint8_t *file, uint32_t len);

/* The scenes as a replay file in memory (magic SWXR, META and FRMS stored), for
 * ReplayV2's loader; NULL when it is not one or broken. The caller frees it. */
uint8_t *XblaHil_ToReplay(const uint8_t *hil, uint32_t len, uint32_t *outLen);

#endif
