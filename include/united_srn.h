/*
 * united_srn.h -- who may play whom in a ranked match, by their SRN (src/united_srn.c).
 */
#ifndef UNITED_SRN_H
#define UNITED_SRN_H

#include "swos_types.h"

enum { SRN_AMIGA = 5, SRN_XBLA = 8, SRN_PC = 13 };      /* the site's rankings */
int32_t Srn_RankingForStyle(int32_t style);             /* GAMEPLAY_* */

/* How far apart two players may be, and the SRN from which on (both) it does not matter: the
 * site's login_check.php ([SRN_DIFF_LIMIT]), 750 and 1200 until it has answered. */
void    Srn_Limits(int32_t *apart, int32_t *free);
int32_t Srn_HaveLimits(void);
void    Srn_ReadLimits(const char *body);
int32_t Srn_RankedAllowed(int32_t a, int32_t b, int32_t ranking);

/* MATCH MAKING, each frame it is drawn: the rankings of these styles are wanted (a bit a
 * GAMEPLAY_*), asked for in the background and kept for some minutes. */
void    Srn_Frame(uint32_t styles);
/* 0: this player and `name` are too far apart for a ranked match in this style. 1: they may
 * play, or it is not known (yet): the lobby checks again before the kick-off. */
int32_t Srn_MayPlay(const char *name, int32_t style);

#endif
