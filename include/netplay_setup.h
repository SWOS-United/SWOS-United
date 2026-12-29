/*
 * netplay_setup.h -- the match setup one peer sends the other before kick-off.
 *
 * The teams, the user tactics, the match options and the random seed: the thing
 * a kick-off state is DERIVED from, not the state itself. Both peers then run
 * the same deterministic init over it and agree on every frame -- the same way
 * the corpus two-peer test gets two identical machines from one recording.
 *
 * ~3.6 KB. p2p_link chunks it across (include/p2p_link.h, "the match setup").
 */
#ifndef NETPLAY_SETUP_H
#define NETPLAY_SETUP_H

#if defined(SWOS_SDL_BUILD) || defined(SWOS_AMIGA_NETPLAY)

#include "swos_types.h"
#include "game_types.h"

/* One team record as it crosses the wire: the 684 bytes of TeamFileEx, with its one
 * multi-byte field (globalTeamNumber) big-endian. The lobby sends each player's team
 * this way too (src/netplay_lobby.c). */
#define NETPLAY_TEAM_BYTES 684
void     NetplaySetup_WriteTeam(uint8_t *out, const TeamFileEx *team);
void     NetplaySetup_ReadTeam(TeamFileEx *team, const uint8_t *in);

/* Bytes a setup can take; the buffer to hand NetplaySetup_Encode. */
uint32_t NetplaySetup_MaxBytes(void);

/* Pack this machine's current match setup. Returns the size, or -1. */
int32_t  NetplaySetup_Encode(uint8_t *out, uint32_t cap);

/* Adopt a peer's. 0 on success; non-zero leaves this machine's setup alone. */
int32_t  NetplaySetup_Apply(const uint8_t *in, uint32_t len);

/* InitTeams for the match of the last setup applied: as a friendly's, but a second leg's
 * players keep the injuries and sendings-off the first left on them (version 10). */
void     NetplaySetup_InitTeams(void);

/* The setup carries how a draw is settled -- extra time, penalties, a second leg and
 * the first leg's score (the lobby's cup rules). The friendly init clears those, so
 * the setup's are put back from inside it: Arm(1) just before InitAndPlayGame and the
 * init Takes them, once (Arm(0) if the match then does not start). Unarmed, Take does
 * nothing, so a friendly from the menus is never a cup tie left over from online. */
void     NetplaySetup_ArmTieRules(int32_t armed);
void     NetplaySetup_TakeTieRules(void);
/* The host's crowd for pitch file `mapIndex` (include/pitch.h), once, for the match the
 * setup was armed for (NetplaySetup_ArmTieRules); NULL when there is none. */
const uint16_t *NetplaySetup_TakeCrowd(uint16_t mapIndex);

/* CALL BENCH (0 button or taps, 1 taps only, 2 button only): Set each player's, the host before
 * Encode (player 1 the host); BenchTapsOff -- 1 when that player's taps call no bench in the
 * match the last setup applied is played by (bench_subs.c). */
void     NetplaySetup_SetCallBench(int32_t player1, int32_t player2);
int32_t  NetplaySetup_BenchTapsOff(int32_t player);
/* The kit clash rule of the last setup applied (KIT_RULE_*, include/kit_variants.h): the original's
 * for a setup from before it was sent. */
int32_t  NetplaySetup_KitRule(void);
/* The rule the setup this game sends carries: the lobby's, EXTENDED only if both players are. */
void     NetplaySetup_SetKitRule(int32_t rule);
/* Whether each player chose his kit on the UNIFORM screen: Set, the host before Encode (player 1
 * the host); KitChosen -- the last setup applied's, 1 or 0, or -1 when none was applied or it is
 * from before it was sent (game_init.c then dresses the match as those builds did). */
void     NetplaySetup_SetKitChosen(int32_t player1, int32_t player2);
int32_t  NetplaySetup_KitChosen(int32_t player);
/* KICK-OFF BACK (the host's switch, netplay_match.h): Set, the host before Encode (and the joiner
 * before its check); KickoffBack -- 1 when the match of the last setup applied lets a kick-off go
 * backwards, 0 when not, or none was applied, or it is from before it was sent (match_setup.c). */
void     NetplaySetup_SetKickoffBack(int32_t on);
int32_t  NetplaySetup_KickoffBack(void);
/* The same at the kick-off after a goal: 0 for a setup from before version 9, whose build played
 * that kick-off forwards whatever the rule. */
int32_t  NetplaySetup_KickoffBackAfterGoal(void);
/* Round-trip check: encode, scribble over every global it covers, apply, and
 * require equality. Part of --netplay-selftest. 0 on success. */
int32_t  NetplaySetup_SelfTest(void);

/* The match's random numbers (issue #28): every word the setup carries of the generators,
 * derived from one 64-bit value -- the server's (include/seed_proto.h), the same for both
 * players and known to neither before both have agreed to this setup. Into an encoded setup;
 * 0 done, 1 not a setup of this version. */
int32_t  NetplaySetup_PutSeed(uint8_t *setup, uint32_t len, uint64_t value);
/* The joiner's check of the host's setup (issue #28): `expected` is the setup this game built
 * from the lobby as the host does, `got` the host's. 0 when they agree on all that makes the
 * match -- not the seeds (the server's, put in after), the replays, the control words the init
 * sets, the crowd, the season or the OPTIONS pitch, the copy's renumbering, nor tactics no team
 * plays; else 1 and in `why` what differs, for the notice and the log. */
int32_t  NetplaySetup_Compare(const uint8_t *expected, uint32_t expectedLen,
                              const uint8_t *got, uint32_t gotLen, char *why, uint32_t whyCap);

#endif /* SWOS_SDL_BUILD */
#endif /* NETPLAY_SETUP_H */
