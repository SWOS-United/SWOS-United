#ifndef SKILL_EXT_H
#define SKILL_EXT_H

/* skill_ext.h -- a match skill past 7 (the Ballon d'Or holder's +1: ballon_dor.c, match_sim.c).
 *
 * The match engine's skill tables have 8 entries, 0..7, and the original never gives a player
 * more. The Ballon d'Or holder plays one step past 7: SKILL_TABLE reads a table for 0..7 exactly as
 * before -- so every other match, online included, is the original's to the bit -- and for 8 takes
 * the table one step further on its own last step (7 plus the 6-to-7 difference). SKILL_DIFF clamps
 * an index made from a difference of skills to the table it reads. */

#include "swos_types.h"

static inline int16_t skill_table(const uint16_t *t, int32_t skill)
{
    if (skill <= 7)
        return (int16_t)t[skill < 0 ? 0 : skill];
    return (int16_t)((int16_t)t[7] + ((int16_t)t[7] - (int16_t)t[6]) * (skill - 7));
}
#define SKILL_TABLE(table, skill) skill_table((const uint16_t *)(table), (int32_t)(skill))

static inline int32_t skill_index(int32_t index, int32_t lo, int32_t hi)
{
    return index < lo ? lo : index > hi ? hi : index;
}
#define SKILL_DIFF(index, lo, hi) skill_index((int32_t)(index), (lo), (hi))

#endif
