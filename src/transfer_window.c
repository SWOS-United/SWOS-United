/*
 * transfer_window.c -- World 2026-27's transfer windows (include/transfer_window.h).
 *
 * A date goes into the season's calendar as the game's own keys do: the month (January 0) times 8,
 * the day an eighth of it, and 96 more for a date in the season's second year -- one earlier than
 * three months before the club's league begins (a European season's January window; a calendar
 * year's league keeps its January). "Now" is the calendar entry just played (NatQual_Week): a window
 * is open from its first day through its deadline day, so the deadline falls between the last match
 * before it and the first after.
 */
#include "transfer_window.h"
#include "nat_qual.h"
#include "game_types.h"

#if SWOS_WORLDS

extern uint16_t _gameType, _isNationalSelector, _selTeamNumber;
extern uint8_t *_currentCompetitionPtr;

static const uint8_t kDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

static int32_t key_of(int32_t m, int32_t d)
{
    if (m < 1 || m > 12)
        return 0;
    return (m - 1) * 8 + (d - 1) * 8 / kDays[m - 1];
}

/* The career club's country's row, or one by its league's calendar. */
static TransferWindowRow row(int32_t begin)
{
    const uint8_t c = World_FileCountry((uint8_t)(_selTeamNumber >> 8));
    for (int32_t i = 0; i < g_transferWindowsCount; i++)
        if (g_transferWindows[i].country == c)
            return g_transferWindows[i];
    {   /* (a country the table does not have: its calendar's -- scripts/worldgen/transfer_windows.py) */
        static const TransferWindowRow spring = { 0, 1, 1, 3, 31, 7, 1, 7, 31 };
        static const TransferWindowRow autumn = { 0, 7, 1, 9, 1, 1, 1, 2, 1 };
        return begin >= 40 ? autumn : spring;
    }
}

/* The rule exemption (Playa, 2026-12-03): in a league of 10 clubs or more, a window holding
 * fewer than TW_MIN_MATCHES of the career club's matches (any competition: its fixture list,
 * the team selection key cache -- one entry a match date, in date order) stays open through
 * its TW_EXTENDED-th match from the window's start: its deadline falls after that match. */
#define TW_MIN_MATCHES  5
#define TW_EXTENDED     6
#define TW_MIN_CLUBS    10
extern CompetitionSlotBuffer _primaryCompetitionBuf;
extern uint8_t  _teamSelectionKeyCache[];
extern uint16_t _teamSelectionKeyCacheCount;

static void extend_short(int32_t *open, int32_t *close)
{
    if ((int16_t)_primaryCompetitionBuf.tourn.header.numTeams < TW_MIN_CLUBS)
        return;
    const uint8_t *p = _teamSelectionKeyCache;
    int32_t inside = 0, nth = -1, seen = 0;
    for (uint16_t i = 0; i < _teamSelectionKeyCacheCount; i++) {
        const uint16_t stride = ((const TeamSelectionKeyCacheEntry *)p)->entryStride;
        const int32_t key = p[1];
        if (key >= *open) {
            inside += key <= *close;
            if (++seen == TW_EXTENDED)
                nth = key;
        }
        if (stride < 10 || stride > KEYCACHE_STRIDE_MAX)
            break;
        p += stride;
    }
    if (inside < TW_MIN_MATCHES && nth > *close)
        *close = nth;
}

static int32_t season_begin(void)
{
    const Competition *c = (const Competition *)_currentCompetitionPtr;
    return c ? (uint8_t)c->beginMonth : 56;
}

/* The two windows as calendar keys: k[0..1] window 1, k[2..3] window 2; md[] their dates. */
static void windows(int32_t k[4], uint8_t md[8])
{
    const int32_t begin = season_begin();
    const TransferWindowRow r = row(begin);
    const uint8_t d[8] = { r.m1s, r.d1s, r.m1e, r.d1e, r.m2s, r.d2s, r.m2e, r.d2e };
    for (int32_t i = 0; i < 4; i++) {
        k[i] = key_of(d[2 * i], d[2 * i + 1]);
        if (k[i] < begin - 24)
            k[i] += 96;
    }
    for (int32_t w = 0; w < 4; w += 2)      /* (a window from 31 December into a calendar year's league: */
        if (begin < 40 && d[2 * w] == 12 && d[2 * w + 2] <= 3)   /*  its pre-season, from the year's */
            k[w] = 0;                                            /*  start -- not the season's end) */
    if (k[1] < k[0])
        k[1] += 96;
    if (k[3] < k[2])
        k[3] += 96;
    extend_short(&k[0], &k[1]);
    extend_short(&k[2], &k[3]);
    for (int32_t i = 0; i < 8; i++)
        md[i] = d[i];
}

int32_t TransferWindow_On(void)
{
    return World_Current() == WORLD_2627 && _gameType == 4 && !_isNationalSelector;
}

int32_t TransferWindow_Open(void)
{
    int32_t k[4];
    uint8_t md[8];
    if (!TransferWindow_On())
        return 1;
    windows(k, md);
    const int32_t now = NatQual_Week();
    return (now >= k[0] && now <= k[1]) || (now >= k[2] && now <= k[3]);
}

int32_t TransferWindow_Between(int32_t prevKey, int32_t key)
{
    int32_t k[4];
    uint8_t md[8];
    if (!TransferWindow_On())
        return 0;
    windows(k, md);
    for (int32_t w = 0; w < 2; w++) {
        if (prevKey <= k[2 * w + 1] && key > k[2 * w + 1] && prevKey >= 0)
            return 2;                       /* (the deadline between them) */
        if (prevKey < k[2 * w] && key >= k[2 * w])
            return 1;                       /* (it opens between them -- or before the first row) */
    }
    return 0;
}

void TransferWindow_ClosedMemo(void)
{
    static const char *const kMonth[12] = { "JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY",
                                           "AUGUST", "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER" };
    static char l1[] = "THE TRANSFER WINDOW IS CLOSED:";
    static char l2[48];
    int32_t k[4];
    uint8_t md[8];
    windows(k, md);
    const int32_t now = NatQual_Week();
    int32_t w = now < k[0] ? 0 : now < k[2] ? 2 : 0;    /* (the next to open; after both, window 1 again) */
    const uint8_t m = md[2 * w], d = md[2 * w + 1];
    char *p = l2;
    const char *s = "IT OPENS AGAIN ON ";
    while (*s)
        *p++ = *s++;
    if (d >= 10)
        *p++ = (char)('0' + d / 10);
    *p++ = (char)('0' + d % 10);
    *p++ = ' ';
    for (s = kMonth[(m >= 1 && m <= 12 ? m : 1) - 1]; *s; )
        *p++ = *s++;
    *p++ = '.';
    *p = 0;
    NatQual_Memo(l1, l2);
}

#else

int32_t TransferWindow_On(void) { return 0; }
int32_t TransferWindow_Open(void) { return 1; }
int32_t TransferWindow_Between(int32_t prevKey, int32_t key) { (void)prevKey; (void)key; return 0; }
void    TransferWindow_ClosedMemo(void) {}

#endif
