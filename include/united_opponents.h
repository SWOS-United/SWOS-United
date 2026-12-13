/*
 * united_opponents.h -- who this player still has league or cup matches against
 * (src/united_opponents.c): yellow in MATCH MAKING's list of players, as SWOS 2020 had it.
 */
#ifndef UNITED_OPPONENTS_H
#define UNITED_OPPONENTS_H

#include "swos_types.h"

/* Each frame MATCH MAKING is drawn: asks the site, in the background, when the menu is (back) up
 * and every few minutes while it stays up. */
void    Opponents_Frame(void);
/* 1: an open league or cup match against `name` that this player has not played yet. */
int32_t Opponents_Open(const char *name);

#endif
