/*
 * netplay_compat.h -- which builds can play each other online.
 *
 * Two games play a match only when NETPLAY_COMPAT is the same (src/p2p_link.c), and
 * the matchmaking server lists a game only to players with the same number
 * (VERSION:OPENSWOS/<n>, mm_client.c; Connections.cpp). Until 2026-10-25 the two had
 * to be the same COMMIT, which turned away most players who had not updated that
 * day, for changes that could never have parted their matches.
 *
 * RAISE IT whenever a change could make two games play a match differently:
 *   - anything the match simulation does (the SIM tier, src/sim_state.c), its
 *     input, clock or random numbers -- the replay and netplay rigs show it;
 *   - the rules a match is played by (team data, tactics, a host switch);
 *   - what the two games say to each other: the link (p2p_link.c), the lobby
 *     (netplay_lobby.c), GGPO-X, or the recorder's stream.
 *
 * scripts/check_netplay_compat.sh catches the first kind: it plays the test
 * recordings and FAILS when the SIM hashes change and this number did not
 * (record: tests/netplay_compat.txt, --update after raising it). It cannot see the
 * other two, nor a match the recordings never reach (a booking, a penalty
 * shoot-out) -- those are on whoever makes the change. A build with uncommitted
 * changes plays only its own commit (the handshake's dirty flag): its number
 * vouches for nothing.
 *
 * A desync between two different commits with the same number means a raise was
 * missed: the recorder names both builds (docs/NETPLAY.md §7).
 */
#ifndef NETPLAY_COMPAT_H
#define NETPLAY_COMPAT_H

#define NETPLAY_COMPAT 34     /* 34: in the AMIGA style a break and the bench wait until the camera rests, as on the Amiga (game_loop.c cameraRests); 34: three places as in the originals: a keeper who is the pass's receiver claims the ball the other team touched last (update_players.c), the player's name stays while he has the ball and 50 frames after (game_hud.c; its timer is match state), the bench cursor passes over a man already replaced, as on the Amiga (bench_subs.c; DOS stops on him); 33: main's 32 and amiga-support's 32 merged (both changes in one build); 32 (main): a second leg starts with the injuries and sendings-off of the first, which the teams' init had taken off again (netplay_setup.c NetplaySetup_InitTeams, version 10; issue #55); 32 (amiga-support): the two games compare one frame in eight by SimState_Checksum, taken before the clock moves, and the setup says whether a side has a fixed display -- so that an Amiga can be the other player (netplay_match.c, p2p_link.c, docs/AMIGA_NETPLAY.md, 2026-12-26); 31: KICK-OFF BACK holds at the kick-off after a goal too, which 30 played forwards whatever the rule (game_timers.c handleGoalScored; netplay_setup.c version 9); 30: KICK-OFF BACK, the host's switch 0x40 (ANY WAY, on, by default): a kick-off may go backwards, in the match setup (netplay_setup.c version 8, match_setup.c PrepareForInitialKick); 29: both players kick off from the start-up state, no longer the host's; the joiner checks the host's setup against the lobby; the match's random numbers from the server when the matchmaker paired the two (issue #28: netplay_lobby.c version 11, seed_proto.h); ALL TEAMS EQUAL never online (game_init.c); 28: highlights scenes are SWOS 2020's ~7 seconds on SDL -- the replay ring, in the match's state and a resync's, is 81000 bytes, a scene the newest 61000 (goal_ring.h; 2026-12-09); 27: the HUD (clock, result panel, player name, spinning S) placed against the game camera at its row in the simulation view, not the picture -- DOS widescreen against DOS 4:3, the Xbox against the PC parted at kick-off (game_hud.c, game_state.c, adverts.c; cd130fe7, 2026-12-06); 26: after a goal the crowd's stand at the camera's half cheers for its own team's goals, as the originals (animated_patterns.c DrawAnimatedPatterns): the crowd's state decides its Rand() calls; 25: the ball at the crossbar inside the goal stops or deflects by its height BEFORE the frame's move, as the originals do (ball_physics.c UpdateBall, Redhair's PR 7); 24: the XBLA gameplay style in XBOX's place (the handshake's style byte 2 plays XBLA's rules, not XBOX's: dos_mode.h) and its state in the match state -- the sound timers, the bench lists' repeat, the renderer's picture, the picture's camera (sim_state.c: _xblaSoundState, _xblaBenchRepeat, _xblaView, _xblaPicture); 23: online kits by who chose one on the UNIFORM screen -- nobody: SWOS's rule, as offline; one side: it as chosen, the other in its first or second kit; both: as chosen (team_colors.c SetInGameTeamsOnlineKits; netplay_lobby.c version 10, netplay_setup.c version 7); 22: each player's KIT COLOURS in the lobby -- the variants and the CIEDE2000 rule only when both have them on (netplay_lobby.c version 9); 21: a team's kit bytes carry a colour's variant and a pattern of ours in their upper nibble (kit_variants.h) -- the lobby sends them as they are; 20: the kit clash rule in the match setup -- EXTENDED (CIEDE2000, kit_variants.h) by default, the host's choice (netplay_setup.c version 6); 19: each player's CALL BENCH in the lobby and the match setup -- BUTTON ONLY's taps call no bench online too, per team (bench_subs.c bench_taps_off, netplay_setup.c version 5); 18: an online cup match's shoot-out is PRACTICE's -- each player's keeper his to dive, the short stops, the keeper's choice in the match state (mod_match.c online_shootout, sim_state.c); 17: online is 96/97 whatever world is played offline -- no -<world> in the server tag, a world's mod out of the online signature (world_online.c, mods.c); 16: no long bench online -- every netplay match has the game's bench of 5 (long_bench.c match_bench); 15: a World 2026-27 friendly's long bench -- up to 26 places a team, their state while it has one (long_bench.c); 14: main's 13 and mod41-match's 13 merged (both changes in one build); 13 (main): SWOS 2020's AMIGA60 and MOON gameplay styles (the handshake's style byte 3 and 4: dos_mode.h); 13 (mod41-match): a world's stoppage time -- the host's switch 0x20 and its state in the match state (stoppage.c); 12: a two-legged tie's first leg leaves its injuries and sendings-off on the second (netplay_lobby.c leg_carry); 11: the replay ring is 38000 bytes on SDL, the resync state with it (10: the handshake carries the mods that change the match; 9: the XBOX gameplay style, the handshake's style byte; 8: the host's crowd in the setup; 7: the lobby's match mode and service ids; 6: the lobby chat) */

#endif
