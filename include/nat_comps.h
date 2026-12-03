#ifndef NAT_COMPS_H
#define NAT_COMPS_H

/* nat_comps.c -- World 2026-27's national competitions (the owner's spec, "World 2026-27 National
 * Competitions", phase 2: the cycle and the Euro; docs/NATIONAL_COMPETITIONS_2627.md). Only in
 * World 2026-27: 96/97 and Europe 1984-85 keep the game's own cycle (every entry point returns at
 * once elsewhere). Both targets.
 *
 * The cycle follows the real calendar, by the season's year, 4 seasons long from 2026/27:
 *
 *   step  season   Europe                      the other confederations
 *   0     2026/27  Nations League (*)          AFCON (CAF), Gold Cup (CONCACAF)
 *   1     2027/28  Euro 2028, 24 teams         Asian Cup (AFC), Copa America (CONMEBOL), OFC Nations Cup
 *   2     2028/29  Nations League (*)          World Cup qualifying (**)
 *   3     2029/30  WC qualifying + WC, 48      World Cup, 48 teams
 *
 * (*) not built yet (phase 6): a season with an invitation tournament and friendlies.
 * (**) the game's own qualifying groups until phase 5. UEFA's World Cup qualifying is played in the
 *      World Cup's season (nat_wcq.c), as the Euro's in the Euro's (nat_qual.c).
 *
 * Each step is a season-flags byte the rest of the game already reads (_someTeamFlags: 0x80 the
 * World Cup's season, 0x40 its qualifying, 0x02 a tournament's -- Europe's Euro, elsewhere the
 * continental cup --, 0 none). */

#include <stdint.h>

int32_t NatComps_On(void);              /* World 2026-27 is the current world */
int32_t NatComps_Step(void);            /* this season's step, 0..3 (above) */

/* This season's flags for the career's national team (_selTeamNumber), in place of the game's
 * 20-season table; and its season start: the European Championship's place when the season has
 * one (_qualifyingStage1PendingFlag1: the team is in it), no host anywhere. Called by
 * InitializeNewSeason for a national coach, World 2026-27 only. */
uint8_t NatComps_SeasonFlags(void);
void    NatComps_SeasonStart(void);

/* The Euro's teams: the 24 best-ranked UEFA teams (Russia banned) until qualifying is built
 * (phase 4), written into the career's European Championship record with today's format: 6 groups
 * of 4, the 4 best thirds, the round of 16, quarter-finals, semi-finals, the final. 1 when the
 * career's team is one of them. */
int32_t NatComps_FillEuro(void);
/* The same from the qualifiers (nat_qual.c, n = 24): best-ranked first for the pots, then drawn. */
int32_t NatComps_FillEuroWith(const uint16_t *teams, int32_t n);

/* The continental cups (the spec's "Continental cups", step A: the field by the ranking): the coach's
 * cup this season -- AFCON, the Gold Cup, the Asian Cup, the Copa America or the OFC Nations Cup, by
 * his team's confederation and the cycle -- given today's format and its field, drawn, in the
 * career's copy (at the season's start); on a load the copy's format and names put back. The record
 * and whether the coach's team is in it (else invitation and friendlies); NULL no cup this season.
 * NatComps_CupDrawn: the compId's list is taken in group order (diy_competition.c isDrawnEuro). */
void    NatComps_CupSeasonStart(void);
void    NatComps_CupRestore(void);
void   *NatComps_CupRecord(int32_t *in);
int32_t NatComps_CupDrawn(uint8_t compId);
/* Step B (nat_wcrest.c's qualifying): the coach's cup filled from its qualifiers once decided (1 the
 * coach's team in it); a cup's career copy (0 AFCON, 1 Gold Cup, 2 Asian Cup, 3 Copa, 4 OFC); its
 * short name for the notices. */
int32_t NatComps_CupQualified(const uint16_t *teams, int32_t n);
void   *NatComps_CupCopy(int32_t cup);
const char *NatComps_CupShortName(int32_t cup);

/* The World Cup's teams: each confederation's best-ranked up to its direct places (UEFA 16, CAF 9,
 * AFC 8, CONCACAF 6, CONMEBOL 6, OFC 1) + the 2 best-ranked of the six play-off teams, until
 * qualifying is built (phases 4-5); drawn from 4 pots of 12 into 12 groups and written into the
 * career's World Cup record with the 48-team format. 1 when the career's team is one of them. */
/* The inter-confederation play-off's six (CAF, CONMEBOL, CONCACAF x2, AFC, OFC): from qualifying
 * where decided, else by ranking; their confederations in conf. n written. */
int32_t NatComps_IcField(uint16_t *six, uint8_t *conf);
int32_t NatComps_FillWorldCup(void);
/* National jobs (World 2026-27): a nation with a squad in the clubs' database -- 4 goalkeepers
 * and 30 outfield players of its nationality -- offers them, from the first season; its
 * nationality is a career manager's to choose. */
int32_t NatComps_NationalityEligible(uint8_t nat);
int32_t NatComps_TeamEligible(uint16_t team);     /* (UEFA's and CONMEBOL's from qualifying once decided:
                                         *  nat_wcq.c) */

/* The 48-team World Cup's knockout bracket: at the group stage's end (after the engine's merit order:
 * the tournament working buffer `diy`, a DIYTournamentState), the round of 32 drawn by the spec's
 * rule -- each third v a winner of another group, no two of one group meeting before the
 * quarter-finals -- into its list; the knockouts keep that order (1: the round of 32 to the
 * semi-finals; the engine's draw otherwise). Nothing in any other competition. */
void    NatComps_WcGroupsEnd(uint8_t *diy, int32_t after);
int32_t NatComps_WcKnockoutDraw(uint8_t *diy, uint16_t numTeams, uint16_t doubled);

/* A knockout stage's end (after the engine's grid copy): the semi-finals' losers put before their
 * winners, so the last stage plays the third-place match first and the final last. */
void    NatComps_WcKnockoutEnd(uint8_t *diy);

/* 1 while the tournament being played is the 48-team World Cup's last stage: the third-place match
 * (its first tie) and the final (its second: the champion is taken from it). */
int32_t NatComps_WcLastStage(void);

/* The 48-team World Cup over (`tourn` the tournament buffer, the working one or a career slot's):
 * `team`'s place from its last stage -- 1 the final's winner, 2 its loser, 3 the third-place
 * match's winner, 4 its loser; 0 otherwise (another competition, not over, out before). The game's
 * own place for a last stage of 2 does not tell the four apart (MANAGEMENT RECORD said REACHED
 * SEMI-FINAL for a lost final: the owner, 2026-11-29). */
int32_t NatComps_WcFinalPlace(const uint8_t *tourn, uint16_t team);
/* The same from the last stage's image itself (a DIYCompetitionEx): 1..4, 0 not in it. */
int32_t NatComps_WcStagePlace(const uint8_t *stage, uint16_t team);

/* 1 when the tournament working buffer `diy` (a DIYTournamentState) is the 48-team World Cup: its
 * COMPETITION INFO shows 7 rounds (the last stage as THIRD PLACE and FINAL) under red arrows. */
int32_t NatComps_WcTournament(const uint8_t *diy);

#endif
