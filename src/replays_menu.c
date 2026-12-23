/*
 * replays_menu.c -- MATCH REPLAYS: every whole-match replay by who played, not by file name.
 *
 * A row a match: the day, the players (offline: the teams), the score, what it was played for;
 * the row under the cursor in full below. SEARCH finds them by a player, a team or a competition,
 * and lists whom you played how often. What is shown is the index's (src/replay_files.c). The
 * menus are JSON only, made by scripts/make_replays_menus.py, and flagged dos_redraw: their onDraw
 * runs every frame.
 */
#include "replays_menu.h"

#include "menu_load_json.h"
#include "menu_system.h"
#include "mod_api.h"
#include "replay_files.h"
#include "text_render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { kRows = 14, kPlayers = 12 };
enum {                                  /* matchReplaysMenu.json */
    L_header, L_row, L_cell = L_row + kRows, L_info = L_cell + 5 * kRows, L_exit, L_sort, L_search, L_delete, L_up, L_down
};
enum {                                  /* searchReplaysMenu.json */
    S_header, S_textLabel, S_text, S_showLabel, S_kind, S_playersLabel = S_kind + 6, S_player,
    S_games = S_player + kPlayers, S_up = S_games + kPlayers, S_down, S_exit, S_all, S_search
};
enum { kBrown = 4, kOrange = 5, kGray = 9, kRed = 10, kGreen = 14 };
enum { SHOW_ALL, SHOW_RANKED, SHOW_LEAGUE_CUP, SHOW_FRIENDLY, SHOW_OFFLINE, SHOW_SWOS2020 };

extern void    SetExitMenuFlag(void);
extern void    SetCurrentEntry(uint16_t ordinal);
extern void    ShowHighlights(void);
extern int32_t ReplayV2_Load(const uint8_t *name);
extern void    ReplayV2_Unload(void);
extern void    DosReplay_ClearRpl(void);
extern int     DosReplay_LoadRpl(uint8_t *filename);
extern uint16_t _fireResetFlag;

static const ReplayFile *s_all;         /* the index's, replay_files.c */
static int32_t  s_numAll;
static int32_t *s_view, s_num;          /* those shown, in order: places in s_all */
static int32_t  s_top, s_chosen;        /* the first row's, the last one under the cursor (in s_view) */
static int32_t  s_oldest;               /* OLDEST FIRST */

static char     s_find[40];             /* SEARCH's text, "" none */
static int32_t  s_exact;                /* ... is a player picked from the list: that one alone */
static int32_t  s_show;                 /* SHOW_* */

/* ---- drawing ---- */

static MenuEntry *at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

/* `s` cut to the entry's width, "..." at its end */
static void fit(int32_t ordinal, char *s, size_t cap)
{
    extern void *_charTables[];
    uint8_t *table = (uint8_t *)_charTables[0];
    const int32_t limit = (int32_t)at(ordinal)->dwWidth - 4;
    size_t n = strlen(s);
    if (!table || GetTextWidth((uint8_t *)s, table) <= limit)
        return;
    while (n > 1) {
        n--;
        snprintf(s + n, cap - n, "...");
        if (GetTextWidth((uint8_t *)s, table) <= limit)
            return;
    }
}

static const char *kind_text(int32_t kind)
{
    static const char *const kText[] = { "OFFLINE", "ONLINE", "FRIENDLY", "LEAGUE", "CUP", "RANKED", "SWOS 2020",
                                         "DAMAGED" };
    return kText[kind];
}

/* who is in the row: the players online, the teams offline, the file's name when it cannot be read */
static const char *side(const ReplayFile *r, int32_t i)
{
    if (r->f.player[i][0])
        return r->f.player[i];
    if (r->f.team[i][0])
        return r->f.team[i];
    if (i)
        return "";
    const char *name = strrchr(r->path, '/');
    return name ? name + 1 : r->path;
}

static void date_text(const ReplayFile *r, char *out, size_t cap, const char *format)
{
    const time_t t = (time_t)r->f.when;
    const struct tm *tm = localtime(&t);
    out[0] = 0;
    if (tm)
        strftime(out, cap, format, tm);
}

/* ---- what is shown ---- */

static int32_t same(const char *a, const char *b) { return strcmp(a, b) == 0; }     /* (all in capitals) */

static int32_t wanted(const ReplayFile *r)
{
    const ReplayFacts *f = &r->f;
    if ((s_show == SHOW_RANKED && f->kind != REPLAY_RANKED) ||
        (s_show == SHOW_LEAGUE_CUP && f->kind != REPLAY_LEAGUE && f->kind != REPLAY_CUP) ||
        (s_show == SHOW_FRIENDLY && f->kind != REPLAY_FRIENDLY) ||
        (s_show == SHOW_OFFLINE && f->kind != REPLAY_OFFLINE) || (s_show == SHOW_SWOS2020 && f->kind != REPLAY_SWOS2020))
        return 0;
    if (!s_find[0])
        return 1;
    if (s_exact)
        return same(f->player[0], s_find) || same(f->player[1], s_find);
    return strstr(f->player[0], s_find) || strstr(f->player[1], s_find) || strstr(f->team[0], s_find) ||
           strstr(f->team[1], s_find) || strstr(f->comp, s_find) || strstr(f->round, s_find) || strstr(r->path, s_find);
}

/* LATEST.SRP is the last match's; with a dated copy of it kept (AUTO SAVE REPLAYS) it is the same
 * match twice, so it is listed only without one. */
static int32_t is_copy(const ReplayFile *r)
{
    if (strcmp(r->path, "LATEST.SRP"))
        return 0;
    for (int32_t i = 0; i < s_numAll; i++)
        if (&s_all[i] != r && s_all[i].f.when == r->f.when && s_all[i].size == r->size)
            return 1;
    return 0;
}

static int in_order(const void *a, const void *b)
{
    const ReplayFile *x = &s_all[*(const int32_t *)a], *y = &s_all[*(const int32_t *)b];
    const int c = x->f.when != y->f.when ? (x->f.when < y->f.when ? 1 : -1) : strcmp(y->path, x->path);
    return s_oldest ? -c : c;
}

static void make_view(void)
{
    free(s_view);
    s_num = 0;
    s_view = (int32_t *)malloc(((size_t)s_numAll + 1) * sizeof *s_view);
    for (int32_t i = 0; s_view && i < s_numAll; i++)
        if (wanted(&s_all[i]) && !is_copy(&s_all[i]))
            s_view[s_num++] = i;
    if (s_num > 1)
        qsort(s_view, (size_t)s_num, sizeof *s_view, in_order);
}

static void to_top(void)
{
    s_top = s_chosen = 0;
    SetCurrentEntry((uint16_t)(s_num ? L_row : L_search));
}

/* ---- the list ---- */

static void matchReplays_OnInit(void)
{
    s_find[0] = 0;
    s_exact = s_show = 0;
    s_numAll = ReplayFiles_Open(&s_all);
    make_view();
    to_top();
}

static void matchReplays_OnDraw(void)
{
    static char title[80], date[kRows][12], one[kRows][44], score[kRows][12], two[kRows][44], info[200];
    static const char *const kShown[] = { "", "RANKED", "LEAGUE / CUP", "FRIENDLY", "OFFLINE", "SWOS 2020" };
    const int32_t most = s_num > kRows ? s_num - kRows : 0;
    int32_t cur = ModApi_MenuCurrentEntry(), rows, onRow;

    s_top = s_top > most ? most : s_top < 0 ? 0 : s_top;
    rows = s_num - s_top < kRows ? s_num - s_top : kRows;
    onRow = cur >= L_row && cur < L_row + kRows;
    if (onRow && cur - L_row >= rows) {                 /* (its row went: the last one, or none) */
        cur = rows ? L_row + rows - 1 : L_search;
        SetCurrentEntry((uint16_t)cur);
        onRow = rows > 0;
    }
    if (onRow)
        s_chosen = s_top + cur - L_row;
    if (s_chosen >= s_num)
        s_chosen = s_num ? s_num - 1 : 0;

    snprintf(title, sizeof title, "MATCH REPLAYS (%d)%s%s%s%s", (int)s_num, s_find[0] ? " - " : "", s_find,
             s_show ? " - " : "", kShown[s_show]);
    fit(L_header, title, sizeof title);
    ModApi_MenuText(L_header, title);
    for (int32_t i = 0; i < kRows; i++) {
        const int32_t cell = L_cell + 5 * i, row = L_row + i;
        const ReplayFile *r = i < rows ? &s_all[s_view[s_top + i]] : NULL;
        const int32_t marked = r && !onRow && cur == L_delete && s_top + i == s_chosen;    /* what DELETE deletes */
        ModApi_MenuVisible(row, r != NULL);
        for (int32_t c = 0; c < 5; c++)
            ModApi_MenuVisible(cell + c, r != NULL);
        if (!r)
            continue;
        date_text(r, date[i], sizeof date[i], "%d.%m.%y");
        snprintf(one[i], sizeof one[i], "%.39s", side(r, 0));
        snprintf(two[i], sizeof two[i], "%.39s", side(r, 1));
        fit(cell + 1, one[i], sizeof one[i]);
        fit(cell + 3, two[i], sizeof two[i]);
        snprintf(score[i], sizeof score[i], "%u-%u", (unsigned)(r->f.goals[0] % 1000), (unsigned)(r->f.goals[1] % 1000));
        ModApi_MenuText(cell, date[i]);
        ModApi_MenuText(cell + 1, one[i]);
        ModApi_MenuText(cell + 2, r->f.kind == REPLAY_DAMAGED ? "-" : score[i]);
        ModApi_MenuText(cell + 3, two[i]);
        ModApi_MenuText(cell + 4, kind_text(r->f.kind));
        for (int32_t c = 0; c < 4; c++)
            ModApi_MenuColour(cell + c, marked ? kRed : c == 2 ? kBrown : kOrange);
        ModApi_MenuNav4(row, -1, most ? (i < kRows / 2 ? L_up : L_down) : -1, i ? row - 1 : -1,
                        i + 1 < rows ? row + 1 : L_exit);
    }

    info[0] = 0;
    if (!s_num)
        snprintf(info, sizeof info, "%s", s_find[0] || s_show ? "NO REPLAY LIKE THAT" : "NO REPLAYS YET");
    else {
        const ReplayFile *r = &s_all[s_view[s_chosen]];
        char when[24];
        date_text(r, when, sizeof when, "%d.%m.%y %H:%M");
        if (r->f.kind == REPLAY_DAMAGED)
            snprintf(info, sizeof info, "%s  %s", when, r->path);
        else
            snprintf(info, sizeof info, "%s  %s - %s%s%s%s%s", when, r->f.team[0], r->f.team[1], r->f.comp[0] ? "  " : "",
                     r->f.comp, r->f.round[0] ? ", " : "", r->f.round);
        fit(L_info, info, sizeof info);
    }
    ModApi_MenuText(L_info, info);

    ModApi_MenuText(L_sort, s_oldest ? "OLDEST FIRST" : "NEWEST FIRST");
    ModApi_MenuColour(L_search, s_find[0] || s_show ? kGreen : 13);
    ModApi_MenuVisible(L_up, most > 0);
    ModApi_MenuVisible(L_down, most > 0);
    ModApi_MenuVisible(L_delete, s_num > 0);
    {
        const int32_t last = rows ? L_row + rows - 1 : -1;
        ModApi_MenuNav4(L_exit, -1, L_sort, last, -1);
        ModApi_MenuNav4(L_sort, L_exit, L_search, last, -1);
        ModApi_MenuNav4(L_search, L_sort, s_num ? L_delete : -1, last, -1);
        ModApi_MenuNav4(L_delete, L_search, -1, most ? L_down : last, -1);
        ModApi_MenuNav4(L_up, L_row, -1, -1, L_down);
        ModApi_MenuNav4(L_down, last, -1, L_up, L_delete);
    }
}

static void again(void)                 /* the folders have changed: read them again, the place kept */
{
    const int32_t top = s_top;
    s_numAll = ReplayFiles_Open(&s_all);
    make_view();
    s_top = top;
}

static void matchReplays_Row(void)
{
    const int32_t i = s_top + ModApi_MenuCurrentEntry() - L_row;
    int32_t failed;
    if (i < 0 || i >= s_num)
        return;
    const ReplayFile *r = &s_all[s_view[i]];
    char path[1024];
    snprintf(path, sizeof path, "%s", r->path);
    DosReplay_ClearRpl();
    ReplayV2_Unload();
    failed = r->f.kind == REPLAY_SWOS2020 ? DosReplay_LoadRpl((uint8_t *)path) != 0
                                          : ReplayV2_Load((const uint8_t *)path) != 0;
    if (failed) {
        again();
        for (int32_t k = 0; k < s_numAll; k++)
            if (same(s_all[k].path, path)) {
                ModApi_ShowError("NOT A MATCH REPLAY");
                return;
            }
        ModApi_ShowError("THIS REPLAY IS NO LONGER THERE");
        return;
    }
    ShowHighlights();
    DosReplay_ClearRpl();
    ReplayV2_Unload();
}

static void matchReplays_Sort(void)
{
    s_oldest = !s_oldest;
    make_view();
    s_top = s_chosen = 0;
}

static void matchReplays_Delete(void)
{
    static const char *const kYesNo[2] = { "YES", "NO" };
    char text[200], when[24];
    if (s_chosen >= s_num)
        return;
    const ReplayFile *r = &s_all[s_view[s_chosen]];
    date_text(r, when, sizeof when, "%d.%m.%y %H:%M");
    snprintf(text, sizeof text, "%s|%s - %s  %d-%d", when, side(r, 0), side(r, 1), (int)r->f.goals[0], (int)r->f.goals[1]);
    _fireResetFlag = 1;                 /* (the fire that led here is not the answer) */
    if (ModApi_ShowDialog("DELETE THIS REPLAY?", text, kYesNo, 2, 1) != 0)
        return;
    if (ReplayFiles_Delete(r->path) != 0) {
        ModApi_ShowError("IT CANNOT BE DELETED");
        return;
    }
    again();
}

static void matchReplays_Up(void)   { s_top -= kRows; }
static void matchReplays_Down(void) { s_top += kRows; }

/* ---- SEARCH ---- */

typedef struct { const char *name; int32_t games; } Player;
static Player *s_players;
static int32_t s_numPlayers, s_playersTop, s_newShow, s_ownOut;
static char    s_newFind[40];

static int by_name(const void *a, const void *b) { return strcmp(((const Player *)a)->name, ((const Player *)b)->name); }

static int by_games(const void *a, const void *b)
{
    const Player *x = a, *y = b;
    return x->games != y->games ? y->games - x->games : strcmp(x->name, y->name);
}

/* Everybody in the replays, those met most first. Who is in most of them is the player himself:
 * left out (the log-in's name would miss the matches played under another). */
static void count_players(void)
{
    int32_t n = 0, games = 0;
    free(s_players);
    s_numPlayers = s_ownOut = 0;
    s_players = (Player *)malloc(((size_t)s_numAll * 2 + 1) * sizeof *s_players);
    if (!s_players)
        return;
    for (int32_t i = 0; i < s_numAll; i++) {
        if (is_copy(&s_all[i]) || !s_all[i].f.player[0][0] || !s_all[i].f.player[1][0])
            continue;
        games++;
        for (int32_t k = 0; k < 2; k++) {
            s_players[n].name = s_all[i].f.player[k];
            s_players[n++].games = 1;
        }
    }
    if (n)
        qsort(s_players, (size_t)n, sizeof *s_players, by_name);
    for (int32_t i = 0; i < n; i++)
        if (s_numPlayers && same(s_players[s_numPlayers - 1].name, s_players[i].name))
            s_players[s_numPlayers - 1].games++;
        else
            s_players[s_numPlayers++] = s_players[i];
    if (s_numPlayers)
        qsort(s_players, (size_t)s_numPlayers, sizeof *s_players, by_games);
    if (s_numPlayers > 2 && s_players[0].games * 2 > games && s_players[0].games > s_players[1].games) {
        memmove(s_players, s_players + 1, (size_t)--s_numPlayers * sizeof *s_players);
        s_ownOut = 1;
    }
}

static void searchReplays_OnInit(void)
{
    count_players();
    s_playersTop = 0;
    s_newShow = s_show;
    snprintf(s_newFind, sizeof s_newFind, "%s", s_find);
    SetCurrentEntry((uint16_t)(s_numPlayers ? S_player : S_text));
}

static void searchReplays_OnDraw(void)
{
    static char label[40], name[kPlayers][44], games[kPlayers][12];
    const int32_t most = s_numPlayers > kPlayers ? s_numPlayers - kPlayers : 0;
    const int32_t cur = ModApi_MenuCurrentEntry();
    int32_t rows, last;

    s_playersTop = s_playersTop > most ? most : s_playersTop < 0 ? 0 : s_playersTop;
    rows = s_numPlayers - s_playersTop < kPlayers ? s_numPlayers - s_playersTop : kPlayers;
    last = rows ? S_player + rows - 1 : -1;
    snprintf(label, sizeof label, "%s (%d)", s_ownOut ? "YOUR OPPONENTS" : "PLAYERS", (int)s_numPlayers);
    ModApi_MenuText(S_playersLabel, label);
    ModApi_MenuText(S_text, s_newFind);
    for (int32_t i = 0; i < 6; i++)
        ModApi_MenuColour(S_kind + i, i == s_newShow ? kGreen : kBrown);
    for (int32_t i = 0; i < kPlayers; i++) {
        const int32_t e = S_player + i;
        ModApi_MenuVisible(e, i < rows);
        ModApi_MenuVisible(S_games + i, i < rows);
        if (i >= rows)
            continue;
        snprintf(name[i], sizeof name[i], "%s", s_players[s_playersTop + i].name);
        fit(e, name[i], sizeof name[i]);
        snprintf(games[i], sizeof games[i], "%d", (int)s_players[s_playersTop + i].games);
        ModApi_MenuText(e, name[i]);
        ModApi_MenuText(S_games + i, games[i]);
        ModApi_MenuNav4(e, i < 2 ? S_text : i < 4 ? S_kind + 1 : i < 5 ? S_kind + 3 : S_kind + 5,
                        most ? (i < kPlayers / 2 ? S_up : S_down) : -1, i ? e - 1 : -1, i + 1 < rows ? e + 1 : S_search);
    }
    ModApi_MenuVisible(S_up, most > 0);
    ModApi_MenuVisible(S_down, most > 0);
    ModApi_MenuNav4(S_text, -1, rows ? S_player : -1, -1, S_kind);
    for (int32_t i = 0; i < 6; i++)
        ModApi_MenuNav4(S_kind + i, i & 1 ? S_kind + i - 1 : -1, i & 1 ? (rows ? S_player : -1) : S_kind + i + 1,
                        i < 2 ? S_text : S_kind + i - 2, i < 4 ? S_kind + i + 2 : i & 1 ? S_all : S_exit);
    ModApi_MenuNav4(S_up, S_player, -1, -1, S_down);
    ModApi_MenuNav4(S_down, last, -1, S_up, S_search);
    ModApi_MenuNav4(S_exit, -1, S_all, S_kind + 4, -1);
    ModApi_MenuNav4(S_all, S_exit, S_search, S_kind + 5, -1);
    ModApi_MenuNav4(S_search, S_all, -1, rows ? last : S_kind + 5, -1);
    (void)cur;
}

static void search(const char *text, int32_t exact, int32_t showKind)
{
    char s[40];
    snprintf(s, sizeof s, "%s", text);
    snprintf(s_find, sizeof s_find, "%s", s);
    s_exact = exact;
    s_show = showKind;
    make_view();
    s_top = s_chosen = 0;
    SetExitMenuFlag();
}

static void searchReplays_Text(void)
{
    if (ModApi_MenuInputText(S_text, s_newFind, 30))
        SetCurrentEntry(S_search);
}
static void searchReplays_Kind(void)   { s_newShow = ModApi_MenuCurrentEntry() - S_kind; }
static void searchReplays_Player(void)
{
    const int32_t i = s_playersTop + ModApi_MenuCurrentEntry() - S_player;
    if (i >= 0 && i < s_numPlayers)
        search(s_players[i].name, 1, s_newShow);
}
static void searchReplays_Up(void)     { s_playersTop -= kPlayers; }
static void searchReplays_Down(void)   { s_playersTop += kPlayers; }
static void searchReplays_All(void)    { search("", 0, SHOW_ALL); }
static void searchReplays_Now(void)    { search(s_newFind, s_exact && same(s_newFind, s_find), s_newShow); }

static void matchReplays_Search(void)
{
    ModApi_ShowMenu("openswos/searchReplaysMenu");
    SetCurrentEntry((uint16_t)(s_num ? L_row : L_search));
}

/* ---- */

void ReplaysMenu_Register(void)
{
    static const MenuSymbol kHandlers[] = {
#define H(f) { #f, (void *)f, SYM_FUNC }
        H(matchReplays_OnInit), H(matchReplays_OnDraw), H(matchReplays_Row), H(matchReplays_Sort),
        H(matchReplays_Search), H(matchReplays_Delete), H(matchReplays_Up), H(matchReplays_Down),
        H(searchReplays_OnInit), H(searchReplays_OnDraw), H(searchReplays_Text), H(searchReplays_Kind),
        H(searchReplays_Player), H(searchReplays_Up), H(searchReplays_Down), H(searchReplays_All),
        H(searchReplays_Now),
#undef H
    };
    static int32_t done;
    if (!done)
        MenuJson_RegisterSymbols(kHandlers, (int)(sizeof kHandlers / sizeof kHandlers[0]));
    done = 1;
}

void ReplaysMenu_Show(void)
{
    ReplaysMenu_Register();
    ModApi_ShowMenu("openswos/matchReplaysMenu");
    free(s_view);
    free(s_players);
    s_view = NULL;
    s_players = NULL;
    s_num = s_numPlayers = 0;
}
