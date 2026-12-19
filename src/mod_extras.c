/*
 * mod_extras.c -- the engine's side of SWOS 2020's match extras (include/mod_api.h, "match extras";
 * docs/MODS.md §35), for the mods that port them: AUTOPLAY's team control, the ball for its trails,
 * the HUD's sprites for the new scoreboard, the next match's pitch and PLAY MATCH for SELECT PITCH,
 * and the connection for the network quality overlay. SDL builds (the Amiga runs none of those
 * mods: their drawing is matchDrawn's, their keys SDL's).
 *
 * What changes how a match plays (a team's control, the pitch) only happens in an offline match
 * that is not a rig's (ModApi_OfflineMatch), as the offline tweaks do (tweaks.c Tweaks_On).
 */
#include "mod_api.h"

#ifdef SWOS_SDL_BUILD
#include "game_types.h"
#include "pitch.h"          /* Pitch_Picture */
#include "team_colors.h"    /* ConvertTeamColor, SHIRT_ORDINARY */
#include "kit_variants.h"
#include "mod_hooks.h"      /* ModHooks_PitchPicture */
#include <stdlib.h>
#include "netplay_match.h"
#include "replay_test.h"    /* ReplayTest_Running */
#include "srp_resim.h"      /* SrpResim_Armed */
#include "rollback_rig.h"   /* Rollback_Enabled */

#include <stdio.h>
#include <string.h>

extern int32_t CareerAutopilot_Active(void);
extern int32_t ModMatch_Active(void);
extern int32_t NetplayMatch_Resimulating(void);  /* netplay_match.c */
extern Sprite _ballSprite, _currentTimeSprite, _currentPlayerNameSprite;
extern TeamGeneralInfo _topTeamData, _bottomTeamData;

static int32_t rigs_or_online(void)
{
    return NetplayMatch_Enabled() || ReplayTest_Running() || SrpResim_Armed() || Rollback_Enabled() ||
           CareerAutopilot_Active();
}

int32_t ModApi_OfflineMatch(void) { return ModApi_InMatch() && !rigs_or_online(); }
int32_t ModApi_AnyModMatch(void) { return ModMatch_Active(); }

/* ---- the ball ---- */
int32_t ModApi_Ball(ModBall *out)
{
    if (!out || !ModApi_InMatch())
        return 0;
    out->x = _ballSprite.x.s.i;
    out->y = _ballSprite.y.s.i;
    out->z = _ballSprite.z.s.i;
    out->deltaX = _ballSprite.deltaX.s.i;
    out->deltaY = _ballSprite.deltaY.s.i;
    out->deltaZ = _ballSprite.deltaZ.s.i;
    out->speed = _ballSprite.speed;
    out->free = (uint8_t)(_topTeamData.playerHasBall == 0 && _bottomTeamData.playerHasBall == 0);
    return 1;
}

int32_t ModApi_SpriteKind(const struct Sprite *sprite)
{
    if (sprite == &_ballSprite)
        return MODSPRITE_BALL;
    if (sprite == &_currentTimeSprite)
        return MODSPRITE_CLOCK;
    if (sprite == &_currentPlayerNameSprite)
        return MODSPRITE_PLAYER_NAME;
    return MODSPRITE_OTHER;
}

/* ---- a team's control (SWOS 2020's setAutoPlayMode / closeAutoPlayMode) ----
 * The computer plays a team while its playerNumber is 0 (as SWOS 2020 sets it each frame);
 * the number it had is kept here and given back. */
static struct { uint8_t taken; int16_t playerNumber; } s_control[2];

static TeamGeneralInfo *team_info(int32_t team)
{
    return _topTeamData.teamNumber == team + 1 ? &_topTeamData : &_bottomTeamData;
}

/* Every team its own again: at the final whistle and the next kick-off (mod_match.c). */
void ModExtras_RestoreControl(void)
{
    for (int32_t t = 0; t < 2; t++)
        if (s_control[t].taken) {
            if (ModApi_InMatch())
                team_info(t)->playerNumber = s_control[t].playerNumber;
            s_control[t].taken = 0;
        }
}

/* A new match: nothing taken (its teams were just set up afresh). */
void ModExtras_KickOff(void)
{
    s_control[0].taken = s_control[1].taken = 0;
}

int32_t ModApi_SetTeamControl(int32_t team, int32_t cpu)
{
    if (team < 0 || team > 1 || !ModApi_OfflineMatch())
        return 1;
    TeamGeneralInfo *t = team_info(team);
    if (cpu) {
        if (!s_control[team].taken) {
            s_control[team].taken = 1;
            s_control[team].playerNumber = t->playerNumber;
        }
        t->playerNumber = 0;
    } else if (s_control[team].taken) {
        t->playerNumber = s_control[team].playerNumber;
        s_control[team].taken = 0;
    }
    return 0;
}

int32_t ModApi_TeamControl(int32_t team)
{
    if (team < 0 || team > 1 || !ModApi_InMatch())
        return MODSIDE_CPU;
    const TeamGeneralInfo *t = team_info(team);
    const int32_t n = t->playerNumber ? t->playerNumber : t->playerCoachNumber;
    return n == 1 ? MODSIDE_PLAYER1 : n == 2 ? MODSIDE_PLAYER2 : MODSIDE_CPU;
}

/* ---- the next match's pitch ---- */
static int8_t s_nextPitch;

/* An online session's line-up screen (the lobby's, before the match is one to NetplayMatch):
 * its PLAY MATCH is CONFIRM, and the match that follows is the online one. */
static int32_t online_lineup(void)
{
    extern int32_t NetplayLobby_IsOpen(void);   /* (netplay_lobby.c: 0 in a build without netplay) */
    return NetplayLobby_IsOpen();
}

int32_t ModApi_SetMatchPitch(int32_t number)
{
    if (number < 0 || number > 6 || rigs_or_online() || online_lineup())
        return 1;
    s_nextPitch = (int8_t)number;
    return 0;
}

/* SetPitchTypeAndNumber (highlight.c, through mod_match.c ModMatch_PitchNumber): the pitch to play,
 * 1..6, 0 the one drawn -- never online or in a rig. */
int16_t ModExtras_PitchNumber(void)
{
    return s_nextPitch && !rigs_or_online() ? s_nextPitch : 0;
}

int32_t ModApi_PitchNumber(void)
{
    extern uint16_t _pitchNumberAndType;
    return ModApi_InMatch() ? (int32_t)(_pitchNumberAndType >> 8) + 1 : 0;
}

/* A kit colour byte as the fans wear it: a variant's own colour by the EXTENDED rule, else the
 * game palette's entry for the base colour (ConvertTeamColor), from the pitch's palette. */
static void fan_rgb(uint8_t colour, const uint8_t rgb[768], uint8_t out[3])
{
    if (KitVariants_MatchRule() == KIT_RULE_EXTENDED && KitVariants_ColourIndex(colour) >= 10) {
        const uint16_t c = KitVariants_Rgb12(colour);
        out[0] = (uint8_t)(((c >> 8) & 15) * 17);
        out[1] = (uint8_t)(((c >> 4) & 15) * 17);
        out[2] = (uint8_t)((c & 15) * 17);
        return;
    }
    memcpy(out, rgb + 3 * (ConvertTeamColor(colour) & 0xFF), 3);
}

/* The fans' two colours of a team, as pitch.c fan_colours takes them from its first kit: the
 * shirt (kit slot 11), and its second colour or for a plain shirt the shorts (slot 10). */
static void fan_kit(const TeamFile *team, const uint8_t rgb[768], uint8_t out[2][3])
{
    const uint8_t shirt = team->prStripesColor;
    const uint8_t second = KitPattern_Base(team->prShirtType) != SHIRT_ORDINARY ? team->prBasicColor : shirt;
    fan_rgb(ConvertTeamColor(second) != ConvertTeamColor(shirt) ? second : team->prShortsColor, rgb, out[0]);
    fan_rgb(shirt, rgb, out[1]);
}

int32_t ModApi_PitchPicture(int32_t number, uint8_t *rgba, int32_t w, int32_t h, int32_t match)
{
    extern TeamFileEx *_playMatchTeam1Ptr, *_playMatchTeam2Ptr;
    const TeamFileEx *team1 = _playMatchTeam1Ptr, *team2 = _playMatchTeam2Ptr;
    uint8_t rgb[768];
    uint8_t *idx, *fan = NULL, *full;
    const size_t px = (size_t)PITCH_PICTURE_W * PITCH_PICTURE_H;
    {   /* test (SWOS_PITCH_PICTURE_TEAMS=<id>,<id>, hex): these two teams' fans, no match set up */
        static TeamFileEx test[2];
        const char *e = getenv("SWOS_PITCH_PICTURE_TEAMS");
        unsigned a = 0, b = 0;
        if (e && sscanf(e, "%x,%x", &a, &b) == 2 && ModApi_TeamRecord((uint16_t)a, &test[0]) &&
            ModApi_TeamRecord((uint16_t)b, &test[1])) {
            team1 = &test[0];
            team2 = &test[1];
        }
    }
    const int32_t teams = match && team1 && team2 && team1->team.teamName[0] && team2->team.teamName[0];
    if (!rgba || w < 1 || h < 1 || w > PITCH_PICTURE_W || h > PITCH_PICTURE_SEEN_H)
        return 0;
    idx = (uint8_t *)malloc(px);
    full = (uint8_t *)malloc(px * 4);
    if (teams)
        fan = (uint8_t *)malloc(px);
    if (!idx || !full || (teams && !fan) || !Pitch_Picture(number, idx, rgb, fan)) {
        free(idx);
        free(full);
        free(fan);
        return 0;
    }
    for (size_t i = 0; i < px; i++) {
        memcpy(full + i * 4, rgb + 3 * idx[i], 3);
        full[i * 4 + 3] = 255;
    }
    if (fan) {
        /* FixupAndColorPitchFile: the first team's fans are the map's second group, the other's
         * its first -- the other way round when the first team's name starts with an odd letter;
         * a tile of both groups is the first team's (coloured first). */
        uint8_t kit[2][2][3];           /* team, slot 10 / 11 */
        const int32_t swapped = team1->team.teamName[0] & 1;
        fan_kit(&team1->team, rgb, kit[0]);
        fan_kit(&team2->team, rgb, kit[1]);
        for (size_t i = 0; i < px; i++)
            if (fan[i]) {
                const int32_t g = fan[i] & 3;
                const int32_t team = g == 3 ? 0 : (g == 2) == !swapped ? 0 : 1;
                memcpy(full + i * 4, kit[team][(fan[i] >> 2) & 1], 3);
            }
    }
    if (match)
        ModHooks_PitchPicture(number, full);
    for (int32_t y = 0; y < h; y++) {
        const int32_t y0 = PITCH_PICTURE_SEEN_Y + y * PITCH_PICTURE_SEEN_H / h,
                      y1 = PITCH_PICTURE_SEEN_Y + (y + 1) * PITCH_PICTURE_SEEN_H / h;
        for (int32_t x = 0; x < w; x++) {
            const int32_t x0 = x * PITCH_PICTURE_W / w, x1 = (x + 1) * PITCH_PICTURE_W / w;
            uint32_t sum[3] = { 0, 0, 0 }, n = 0;
            for (int32_t sy = y0; sy < y1 || sy == y0; sy++)
                for (int32_t sx = x0; sx < x1 || sx == x0; sx++, n++) {
                    const uint8_t *c = full + 4 * ((size_t)sy * PITCH_PICTURE_W + sx);
                    sum[0] += c[0];
                    sum[1] += c[1];
                    sum[2] += c[2];
                }
            uint8_t *out = rgba + ((size_t)y * w + x) * 4;
            out[0] = (uint8_t)((sum[0] + n / 2) / n);
            out[1] = (uint8_t)((sum[1] + n / 2) / n);
            out[2] = (uint8_t)((sum[2] + n / 2) / n);
            out[3] = 255;
        }
    }
    free(idx);
    free(full);
    free(fan);
    return 1;
}

void ModExtras_MatchEnded(void)
{
    ModExtras_RestoreControl();
    s_nextPitch = 0;
}

/* ---- PLAY MATCH pressed (play_match_menu.c PlayMatchSelected) ---- */
enum { PLAY_MATCH_FNS = 8 };
static struct { char slug[32]; void (*fn)(void); } s_playMatch[PLAY_MATCH_FNS];
static int32_t s_playMatchCount;
static int32_t s_playMatchAway;         /* the screen the functions run from: the away team's */

void ModExtras_ResetForReload(void) { s_playMatchCount = 0; }   /* (Mods_Reload) */

int32_t ModApi_OnPlayMatch(const char *slug, void (*fn)(void))
{
    if (!slug || !fn || s_playMatchCount >= PLAY_MATCH_FNS)
        return 1;
    for (int32_t i = 0; i < s_playMatchCount; i++)
        if (strcmp(s_playMatch[i].slug, slug) == 0)
            return 1;
    snprintf(s_playMatch[s_playMatchCount].slug, sizeof s_playMatch[0].slug, "%s", slug);
    s_playMatch[s_playMatchCount].fn = fn;
    s_playMatchCount++;
    return 0;
}

void ModExtras_PlayMatchPressed(int32_t away)
{
    if (rigs_or_online() || online_lineup() || ModMatch_Active())
        return;                 /* (online a mod is not asked: SELECT PITCH came up at the lobby's CONFIRM) */
    s_playMatchAway = away != 0;
    for (int32_t i = 0; i < s_playMatchCount; i++)
        s_playMatch[i].fn();
    s_playMatchAway = 0;
}

int32_t ModApi_PlayMatchAway(void) { return s_playMatchAway; }

/* ---- the connection ---- */
int32_t ModApi_NetStats(ModNetStats *out)
{
    int32_t ping = -1, jitter = 0, local = 0, remote = 0, delay = 0;
    uint32_t rollbacks = 0, holds = 0, frame = 0;
    if (!out)
        return 0;
    memset(out, 0, sizeof *out);
    if (!NetplayMatch_Stats(&ping, &jitter, &local, &remote, &delay, &rollbacks, &holds, &frame,
                            out->rollbacksBySize))
        return 0;
    out->resimulating = (uint8_t)(NetplayMatch_Resimulating() != 0);
    out->pingMs = (int16_t)ping;
    out->jitterMs = (int16_t)jitter;
    out->localBehindX10 = (int16_t)local;
    out->remoteBehindX10 = (int16_t)remote;
    out->delay = (int16_t)delay;
    out->rollbacks = rollbacks;
    out->holds = holds;
    out->frame = frame;
    return 1;
}

#else   /* the Amiga: none of the mods that use these is built there */

int32_t ModApi_OfflineMatch(void) { return 0; }
int32_t ModApi_AnyModMatch(void) { return 0; }
int32_t ModApi_Ball(ModBall *out) { (void)out; return 0; }
int32_t ModApi_SpriteKind(const struct Sprite *sprite) { (void)sprite; return MODSPRITE_OTHER; }
int32_t ModApi_SetTeamControl(int32_t team, int32_t cpu) { (void)team; (void)cpu; return 1; }
int32_t ModApi_TeamControl(int32_t team) { (void)team; return MODSIDE_CPU; }
int32_t ModApi_SetMatchPitch(int32_t number) { (void)number; return 1; }
int32_t ModApi_PitchNumber(void) { return 0; }
int32_t ModApi_PitchPicture(int32_t number, uint8_t *rgba, int32_t w, int32_t h, int32_t match) { (void)number; (void)rgba; (void)w; (void)h; (void)match; return 0; }
int32_t ModApi_OnPlayMatch(const char *slug, void (*fn)(void)) { (void)slug; (void)fn; return 1; }
int32_t ModApi_PlayMatchAway(void) { return 0; }
void ModExtras_ResetForReload(void) { }
int32_t ModApi_NetStats(ModNetStats *out) { (void)out; return 0; }
void ModExtras_RestoreControl(void) { }
void ModExtras_KickOff(void) { }
void ModExtras_MatchEnded(void) { }
int16_t ModExtras_PitchNumber(void) { return 0; }

#endif
