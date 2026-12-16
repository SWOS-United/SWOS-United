/*
 * mod_teamimport2020.c -- the teamimport2020 mod (bin/mods/teamimport2020; static in SWOS United):
 * MY CUSTOM TEAMS' IMPORT FROM SWOS 2020 (Playaveli, b2b2920e / f7c39d5c). The logged-in player's
 * custom teams on sensiblesoccer.de, converted by their players into the slots
 * (src/united_teamimport.c, behind the account interface: Account_TeamImport*).
 *
 * The mod adds one button to the game's slots screen (data_json/menus/swos2020/
 * selectMyCustomTeams.add.json: a menu addition, docs/MODS.md) and has a menu of its own for the
 * rest (data_json/menus/teamimport2020/importMenu.json): what it is doing, the question with YES
 * and NO, what came of it. Where the button and the slots stand is the menus' JSON's alone.
 *
 * And tactics, for a player logged in: IMPORT TACTICS' LOAD becomes LOAD OR IMPORT FROM 2020
 * (importTacticsMenu.add.json), and its file list gets IMPORT FROM 2020 (selectFilesMenu.add.json).
 * That puts the player's own tactics on the site (src/united_tacticimport.c) into the save folder,
 * asking before it replaces a file of the same name that differs (tacticsMenu.json), and the list
 * is read again: they are loaded from there as any other.
 */
#ifdef SWOS_SDL_BUILD

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_api.h"
#include "custom_team.h"
#include "online_account.h"
#include "swos2020_menus.h"     /* SelectMyCustomTeams_team1, _numEntries */
#include "game_types.h"
#include "menu_system.h"      /* MenuEntry, CalcMenuEntryAddress */
#include "file_io.h"          /* FileIo_ListingTactics, _RescanList, _ReadTactic, _WriteTactic */

#define SLUG "teamimport2020"
#define IMPORT_MENU SLUG "/importMenu"
#define TACTICS_MENU SLUG "/tacticsMenu"

/* The slots screen's added entry: after the game's own. */
enum { kButton = SelectMyCustomTeams_numEntries };
/* The import menu's entries (importMenu.json). */
enum { kHeader, kLine1, kLine2, kYes, kNo, kExit };

/* IMPORT TACTICS: the game's LOAD (its 21 entries: header, twelve formations, USER A-F, LOAD, EXIT),
 * and the added one in its place. The file list: its ABORT, and the added button after its 54. */
enum { kLoad = 19, kLoadOrImport = 21, kAbort = 50, kFilesButton = 54 };
/* The import's own menu (tacticsMenu.json). */
enum { kTHeader, kTLine1, kTLine2, kTReplace, kTSkip, kTExit };

/* SWOS_TEAMIMPORT_FAKE=busy|asking|done|error: the import menu in that state, for the menu editor
 * (opened from the main menu: TeamImport2020_FakeTick). SWOS_TACTICIMPORT_FAKE=busy|asking|done|error:
 * the tactics' one so (nothing fetched, nothing written); any value (on: no more) shows the tactics'
 * buttons as for a player logged in. */
static const char *fake(void) { return getenv("SWOS_TEAMIMPORT_FAKE"); }
static const char *tactics_fake(void) { return getenv("SWOS_TACTICIMPORT_FAKE"); }

/* ---- the button on the slots screen ---- */

/* Not there while a team is picked for a match, nor without the service. Where it is, its own "nav"
 * in the JSON says between which entries it stands: those two lead to it in turn (the one above
 * down to it, the one below up to it), so the cursor finds it wherever the menu puts it. */
static void link_in(int32_t entry, int32_t on)
{
    MenuEntry *button = CalcMenuEntryAddress((uint16_t)entry);
    MenuEntry *above, *below;
    if (!button)
        return;
    button->isInvisible = !on;
    if (!on)
        return;
    above = button->upEntry >= 0 ? CalcMenuEntryAddress((uint16_t)button->upEntry) : NULL;
    below = button->downEntry >= 0 ? CalcMenuEntryAddress((uint16_t)button->downEntry) : NULL;
    if (above)
        above->downEntry = (int8_t)entry;
    if (below)
        below->upEntry = (int8_t)entry;
}

static void button_before_draw(void)
{
    link_in(kButton, !CustomTeam_SlotsPicking() &&
                     (getenv("SWOS_MYTEAMS_FAKE") || Account_Has(ACCOUNT_HAS_TEAM_IMPORT)));
}

static void open_import(void)
{
    ModApi_ShowMenu(IMPORT_MENU);
    CustomTeam_SlotsReload();               /* (what the import put in the slots) */
}

/* ---- the import menu ---- */

static int32_t s_wasAsking;     /* (the team question's cursor: on NO when it comes up) */

static void menu_init(void)
{
    s_wasAsking = 0;
    Account_TeamImportReset();
    if (!fake())
        Account_TeamImportStart();
}

static void menu_draw(void)
{
    static char busy[] = "CHECKING SWOS 2020...";
    const char *f = fake();
    const char *line1 = "", *line2 = "";
    int32_t state = TEAM_IMPORT_IDLE, changed = 0;

    if (f) {
        if (!strcmp(f, "busy"))
            state = TEAM_IMPORT_BUSY;
        else if (!strcmp(f, "asking")) {
            state = TEAM_IMPORT_ASKING;
            line1 = "IMPORT 2 TEAMS FROM SWOS 2020?", line2 = "1 EXISTING TEAM WILL BE REPLACED.";
        } else if (!strcmp(f, "done"))
            line1 = "2 TEAMS IMPORTED.", line2 = "THE OTHERS WERE LEFT OUT.";
        else if (!strcmp(f, "error"))
            line1 = "NO CUSTOM TEAMS FOUND IN SWOS 2020.", line2 = "PLEASE CREATE A TEAM MANUALLY.";
    } else
        state = Account_TeamImportPoll(&line1, &line2, &changed);
    if (state == TEAM_IMPORT_BUSY)
        line1 = busy, line2 = "";

    ModApi_MenuText(kLine1, line1);
    ModApi_MenuText(kLine2, line2);
    ModApi_MenuDisabled(kLine1, 1);
    ModApi_MenuDisabled(kLine2, 1);
    ModApi_MenuVisible(kYes, state == TEAM_IMPORT_ASKING);
    ModApi_MenuVisible(kNo, state == TEAM_IMPORT_ASKING);
    if (state == TEAM_IMPORT_ASKING) {
        const int32_t at = ModApi_MenuCurrentEntry();
        if (!s_wasAsking || (at != kYes && at != kNo && at != kExit))
            ModApi_MenuSelect(kNo);         /* (nothing lost by default) */
        s_wasAsking = 1;
        ModApi_MenuNav(kExit, kNo, -1);
    } else {
        s_wasAsking = 0;
        if (ModApi_MenuCurrentEntry() != kExit)
            ModApi_MenuSelect(kExit);
        ModApi_MenuNav(kExit, -1, -1);
    }
}

static void answer_yes(void) { Account_TeamImportAnswer(1); }
static void answer_no(void)  { Account_TeamImportAnswer(0); }

/* ---- tactics ---- */

static int32_t tactics_on(void)
{
    return tactics_fake() || (Account_Has(ACCOUNT_HAS_TEAM_IMPORT) && Account_TacticImportAvailable());
}

/* LOAD OR IMPORT FROM 2020 stands in for LOAD (the same file list) where the import is there: LOAD
 * hidden, and whatever led to LOAD leads to it. Without the import it is hidden, LOAD as it was. */
static void load_before_draw(void)
{
    MenuEntry *self = CalcMenuEntryAddress(kLoadOrImport), *load = CalcMenuEntryAddress(kLoad);
    int32_t i;
    if (!self || !load)
        return;
    self->isInvisible = !tactics_on();
    if (self->isInvisible)
        return;
    load->isInvisible = 1;
    self->upEntry = load->upEntry, self->downEntry = load->downEntry;
    self->leftEntry = load->leftEntry, self->rightEntry = load->rightEntry;
    for (i = 0; i < kLoadOrImport; i++) {
        MenuEntry *e = CalcMenuEntryAddress((uint16_t)i);
        if (!e)
            continue;
        if (e->upEntry == kLoad) e->upEntry = kLoadOrImport;
        if (e->downEntry == kLoad) e->downEntry = kLoadOrImport;
        if (e->leftEntry == kLoad) e->leftEntry = kLoadOrImport;
        if (e->rightEntry == kLoad) e->rightEntry = kLoadOrImport;
    }
}

/* The file list's IMPORT FROM 2020: loading tactics only. Left of ABORT, and so in its row. */
static void files_button_before_draw(void)
{
    MenuEntry *self = CalcMenuEntryAddress(kFilesButton), *abort = CalcMenuEntryAddress(kAbort);
    if (!self || !abort)
        return;
    self->isInvisible = !(FileIo_ListingTactics() && tactics_on());
    if (self->isInvisible)
        return;
    if (abort->leftEntry != kFilesButton) {
        self->leftEntry = abort->leftEntry;     /* (the list's last column, as ABORT had it) */
        self->upEntry = abort->upEntry;
        abort->leftEntry = kFilesButton;
    }
    self->rightEntry = kAbort;
    self->downEntry = -1;
}

static void open_tactics(void)
{
    ModApi_ShowMenu(TACTICS_MENU);
    Account_TacticImportReset();
    if (!tactics_fake())
        FileIo_RescanList();                /* (what came is in the save folder now: listed) */
}

/* What the import has done: the next file to look at, whether it is asking about it, the counts. */
static struct { int32_t next, asking, imported, skipped, same, failed, cursorAt; } s_tac;

static void tactics_init(void)
{
    memset(&s_tac, 0, sizeof s_tac);
    s_tac.cursorAt = -1;
    if (!tactics_fake())
        Account_TacticImportStart();
}

static void put(int32_t i)
{
    if (FileIo_WriteTactic(Account_TacticImportFile(i), Account_TacticImportBytes(i)))
        s_tac.imported++;
    else
        s_tac.failed++;
}

/* The files in turn: a new one written, one the same as the save folder's left, a different one
 * asked about (REPLACE / SKIP). */
static void work_through(void)
{
    while (!s_tac.asking && s_tac.next < Account_TacticImportCount()) {
        const int32_t i = s_tac.next;
        uint8_t have[TACTIC_IMPORT_BYTES];
        if (!FileIo_ReadTactic(Account_TacticImportFile(i), have))
            put(i);
        else if (memcmp(have, Account_TacticImportBytes(i), sizeof have) == 0)
            s_tac.same++;
        else {
            s_tac.asking = 1;
            return;
        }
        s_tac.next++;
    }
}

static void tactics_draw(void)
{
    static char line1[64], line2[64];
    const char *f = tactics_fake(), *line = "";
    int32_t state, asking;

    if (f) {
        state = !strcmp(f, "busy") ? TACTIC_IMPORT_BUSY : !strcmp(f, "error") ? TACTIC_IMPORT_ERROR
                                                                               : TACTIC_IMPORT_DONE;
        asking = !strcmp(f, "asking");
        if (state == TACTIC_IMPORT_ERROR)
            line = "NO TACTICS FOUND IN SWOS 2020.";
        else if (!asking && state == TACTIC_IMPORT_DONE)
            s_tac.imported = 4, s_tac.skipped = 1, s_tac.same = 1, s_tac.next = 1;
    } else {
        state = Account_TacticImportPoll(&line);
        if (state == TACTIC_IMPORT_DONE)
            work_through();
        asking = s_tac.asking;
    }

    line1[0] = line2[0] = 0;
    if (state == TACTIC_IMPORT_BUSY)
        snprintf(line1, sizeof line1, "CHECKING SWOS 2020...");
    else if (state == TACTIC_IMPORT_ERROR)
        snprintf(line1, sizeof line1, "%s", line);
    else if (asking) {
        snprintf(line1, sizeof line1, "%s ALREADY EXISTS.", f ? "PHOENIX.TAC" : Account_TacticImportFile(s_tac.next));
        snprintf(line2, sizeof line2, "REPLACE IT WITH THE ONE FROM SWOS 2020?");
    } else if (state == TACTIC_IMPORT_DONE) {
        if (s_tac.imported)
            snprintf(line1, sizeof line1, "%d TACTIC%s IMPORTED.", (int)s_tac.imported, s_tac.imported == 1 ? "" : "S");
        else
            snprintf(line1, sizeof line1, "NO NEW TACTICS.");
        if (s_tac.skipped && s_tac.same)
            snprintf(line2, sizeof line2, "%d SKIPPED, %d ALREADY THERE.", (int)s_tac.skipped, (int)s_tac.same);
        else if (s_tac.skipped)
            snprintf(line2, sizeof line2, "%d SKIPPED.", (int)s_tac.skipped);
        else if (s_tac.same)
            snprintf(line2, sizeof line2, "%d ALREADY THERE.", (int)s_tac.same);
        if (s_tac.failed)
            snprintf(line2, sizeof line2, "%d COULD NOT BE SAVED.", (int)s_tac.failed);
    }

    ModApi_MenuText(kTLine1, line1);
    ModApi_MenuText(kTLine2, line2);
    ModApi_MenuDisabled(kTLine1, 1);
    ModApi_MenuDisabled(kTLine2, 1);
    ModApi_MenuVisible(kTReplace, asking);
    ModApi_MenuVisible(kTSkip, asking);
    if (asking) {
        const int32_t at = ModApi_MenuCurrentEntry();
        if (s_tac.cursorAt != s_tac.next || (at != kTReplace && at != kTSkip && at != kTExit)) {
            ModApi_MenuSelect(kTSkip);      /* (each question: nothing lost by default) */
            s_tac.cursorAt = s_tac.next;
        }
        ModApi_MenuNav(kTExit, kTSkip, -1);
    } else {
        if (ModApi_MenuCurrentEntry() != kTExit)
            ModApi_MenuSelect(kTExit);
        ModApi_MenuNav(kTExit, -1, -1);
    }
}

static void tactics_replace(void)
{
    if (tactics_fake() || !s_tac.asking)
        return;
    put(s_tac.next++);
    s_tac.asking = 0;
}

static void tactics_skip(void)
{
    if (tactics_fake() || !s_tac.asking)
        return;
    s_tac.next++;
    s_tac.skipped++;
    s_tac.asking = 0;
}

/* (the menu editor's: the import menu from the main menu, once) */
void TeamImport2020_FakeTick(void)
{
    extern volatile uint16_t _exitMenu;
    static int32_t frames, done;
    uint16_t exitMenu;
    if (done || (!fake() && (!tactics_fake() || !strcmp(tactics_fake(), "on"))) || ++frames < 25)
        return;
    done = 1;
    exitMenu = _exitMenu;
    if (fake()) {
        fprintf(stderr, "[menu-shown] " IMPORT_MENU " (SWOS_TEAMIMPORT_FAKE=%s)\n", fake());
        ModApi_ShowMenu(IMPORT_MENU);
    } else {
        fprintf(stderr, "[menu-shown] " TACTICS_MENU " (SWOS_TACTICIMPORT_FAKE=%s)\n", tactics_fake());
        ModApi_ShowMenu(TACTICS_MENU);
    }
    _exitMenu = exitMenu;
}

static void init(void)
{
    static const ModHandler handlers[] = {
        { "buttonBeforeDraw", button_before_draw }, { "open", open_import },
        { "menuInit", menu_init }, { "menuDraw", menu_draw },
        { "yes", answer_yes }, { "no", answer_no },
        { "loadBeforeDraw", load_before_draw }, { "filesButtonBeforeDraw", files_button_before_draw },
        { "openTactics", open_tactics }, { "tacticsInit", tactics_init }, { "tacticsDraw", tactics_draw },
        { "replace", tactics_replace }, { "skip", tactics_skip },
    };
    ModApi_RegisterHandlers(SLUG, handlers, (int32_t)(sizeof handlers / sizeof handlers[0]));
}

const ModDef ModDef_teamimport2020 = {
    .slug = SLUG,
    .init = init,
};

#endif /* SWOS_SDL_BUILD */
