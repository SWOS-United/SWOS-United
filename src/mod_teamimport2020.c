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

#define SLUG "teamimport2020"
#define IMPORT_MENU SLUG "/importMenu"

/* The slots screen's added entry: after the game's own. */
enum { kButton = SelectMyCustomTeams_numEntries };
/* The import menu's entries (importMenu.json). */
enum { kHeader, kLine1, kLine2, kYes, kNo, kExit };

/* SWOS_TEAMIMPORT_FAKE=busy|asking|done|error: the import menu in that state, for the menu editor
 * (opened from the main menu: TeamImport2020_FakeTick). */
static const char *fake(void) { return getenv("SWOS_TEAMIMPORT_FAKE"); }

/* ---- the button on the slots screen ---- */

/* Not there while a team is picked for a match, nor without the service. Where it is, its own "nav"
 * in the JSON says between which entries it stands: those two lead to it in turn (the one above
 * down to it, the one below up to it), so the cursor finds it wherever the menu puts it. */
static void button_before_draw(void)
{
    const int32_t on = !CustomTeam_SlotsPicking() &&
                       (getenv("SWOS_MYTEAMS_FAKE") || Account_Has(ACCOUNT_HAS_TEAM_IMPORT));
    MenuEntry *button = CalcMenuEntryAddress(kButton);
    MenuEntry *above, *below;
    if (!button)
        return;
    button->isInvisible = !on;
    if (!on)
        return;
    above = button->upEntry >= 0 ? CalcMenuEntryAddress((uint16_t)button->upEntry) : NULL;
    below = button->downEntry >= 0 ? CalcMenuEntryAddress((uint16_t)button->downEntry) : NULL;
    if (above)
        above->downEntry = (int8_t)kButton;
    if (below)
        below->upEntry = (int8_t)kButton;
}

static void open_import(void)
{
    ModApi_ShowMenu(IMPORT_MENU);
    CustomTeam_SlotsReload();               /* (what the import put in the slots) */
}

/* ---- the import menu ---- */

static void menu_init(void)
{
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
        if (at != kYes && at != kExit)
            ModApi_MenuSelect(kNo);         /* (nothing lost by default) */
        ModApi_MenuNav(kExit, kNo, -1);
    } else {
        if (ModApi_MenuCurrentEntry() != kExit)
            ModApi_MenuSelect(kExit);
        ModApi_MenuNav(kExit, -1, -1);
    }
}

static void answer_yes(void) { Account_TeamImportAnswer(1); }
static void answer_no(void)  { Account_TeamImportAnswer(0); }

/* (the menu editor's: the import menu from the main menu, once) */
void TeamImport2020_FakeTick(void)
{
    extern volatile uint16_t _exitMenu;
    static int32_t frames, done;
    uint16_t exitMenu;
    if (done || !fake() || ++frames < 25)
        return;
    done = 1;
    fprintf(stderr, "[menu-shown] " IMPORT_MENU " (SWOS_TEAMIMPORT_FAKE=%s)\n", fake());
    exitMenu = _exitMenu;
    ModApi_ShowMenu(IMPORT_MENU);
    _exitMenu = exitMenu;
}

static void init(void)
{
    static const ModHandler handlers[] = {
        { "buttonBeforeDraw", button_before_draw }, { "open", open_import },
        { "menuInit", menu_init }, { "menuDraw", menu_draw },
        { "yes", answer_yes }, { "no", answer_no },
    };
    ModApi_RegisterHandlers(SLUG, handlers, (int32_t)(sizeof handlers / sizeof handlers[0]));
}

const ModDef ModDef_teamimport2020 = {
    .slug = SLUG,
    .init = init,
};

#endif /* SWOS_SDL_BUILD */
