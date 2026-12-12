/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifndef TEAMS_H
#define TEAMS_H

#include "menu_system.h"
#include "game_types.h"

/* ---- Team file loading functions ---- */
int16_t LoadTeamFile(uint16_t extNumber);
/* The team-file buffer and which file it holds, put aside (NULL: no memory) and put back (and
 * freed): a look at another file that leaves a screen's teams as they were (Career_PeekTeam). */
void *TeamFile_PutAside(void);
void TeamFile_PutBack(void *aside);
/* A club outside its country's league (was league == 4; teams.c). */
int32_t Team_IsOutsideLeague(const TeamFile *t);
void SetTeamGlobalNumbers(uint16_t numTeams, uint8_t *firstTeam);
/* ---- Names: a team's, its coach's, a player's ----
 * A name never starts or ends with spaces: they are cut where names come in -- the team files and
 * the database as they are read, a save, a custom team, the editor's input -- and where they go
 * out (a save, what is shown or sent), and ignored where two names are compared. What comes from
 * the other game or a recording is left as it is: both games play the same bytes, and the
 * match's state (names too) is hashed.
 * Name_Trim: in place, within the name's own bytes -- what follows its NUL is kept (a player's
 * look, playerName[22]). Name_Same / Name_Is: the same name, spaces at either end aside.
 * TeamName_Copy: a name NUL-terminated without them, at most cap - 1 bytes. */
void Name_Trim(int8_t *name, size_t len);
int32_t Name_Same(const int8_t *a, const int8_t *b, size_t len);
int32_t Name_Is(const int8_t *name, size_t len, const char *text);
void TeamName_Copy(char *out, size_t cap, const int8_t *name, size_t len);
/* The names of the records just read (count records from firstTeam): team, coach, players. */
void TeamFile_TrimNames(uint16_t numTeams, uint8_t *firstTeam);

/* ---- Team identification ---- */
void CheckIsTeamNational(void);
uint16_t IsTeamNational(TeamFileEx *team);

/* ---- Team value / price utilities ---- */
uint16_t GetTeamValueBase(uint16_t avgPrice);
uint16_t CalcGateReceiptsBaseFromTeamValue(uint16_t avgPrice);
uint16_t GetAveragePlayerPriceInSelectedTeams(void);

/* ---- Player display value utilities ---- */
uint16_t GetPlayerRandomNum(PlayerFile *playerFile);
uint16_t GetDisplayedPlayerValue(uint8_t *ptr);
uint16_t GetDisplayedPlayerValueAtPrice(uint8_t *ptr, uint8_t price);
void InitPlayerValueDisplayStruct(uint8_t *playerEntry, uint8_t *dst);

/* ---- Value snapping utilities ---- */
uint16_t SnapToNearestAvgTeamValueBase(uint16_t value);
uint16_t SnapUpToAvgTeamValueBase(uint16_t value);

/* ---- Player rotation ---- */
void RotatePlayersLeft(TeamFileEx *team, uint16_t maxSubs);

/* ---- Team buffer management ---- */
TeamFileEx *AddTeamToBuffer(TeamFileEx *team);
TeamFileEx *FindTeam(TeamFileEx *teamToFind, uint16_t *outRemainingCount);
void DeselectTeam(TeamFileEx *teamToRemove);

/* ---- Player value/status text formatting (Chunk 151) ---- */
void FormatPlayerValueOrStatusText(uint8_t *base, uint8_t *dst);

/* ---- Player record lookup (Chunk 91) ---- */
uint8_t *GetPlayer(uint16_t teamNumber, uint16_t playerFileIndex);
uint8_t *GetPlayerAtIndex(uint16_t teamNumber, uint16_t ordinal);
uint16_t GetPlayerSlotIndexByPlayerNumber(uint16_t teamNumber, uint16_t playerNumber);

/* ---- SetBenchPlayersNumbers, Career_RemovePlayerFromSelectedTeamRoster (Chunk 95) ---- */
void SetBenchPlayersNumbers(TeamFileEx *team);
/* Real squad numbers (a world's squad_numbers, in a career): on; a new player of the managed club
 * (its slot) keeps his number or takes the lowest free. */
int32_t SquadNumbers_On(void);
int32_t SquadNumbers_Kept(const TeamFileEx *team);   /* (or a team whose numbers were edited) */
void SquadNumbers_Free(uint16_t slot);
/* A national coach's squad (squad-number world): numbered 1..20 by its call-up rows, 96/97's way. */
int32_t NatSquad_Numbered(const TeamFileEx *team);
void NatSquad_Number(void);
void NatSquad_KeeperRows(void);
int32_t CareerTeam_Is(const TeamFileEx *team);   /* (_careerTeam, or the copy a competition plays with) */    /* (rows 1 and 12: the keepers', a save's mix-up undone) */
void Career_RemovePlayerFromSelectedTeamRoster(uint16_t index);
void RemovePlayerFromTeam(uint16_t playerOrd);

/* ---- ChooseTeams layout & selection (Chunks 219-221) ---- */
void ChooseTeamsFriendly_UpdateMenuEntryYLayout(void);
void ViewSelTeamsSetColumns(void);
void SetTeamEntriesStringsAndColors(void);
void SetChooseChangeTeamsEntries(void);
void ChooseTeamsFriendly_DrawChangeTeamsPrompt(MenuEntry *savedA5);
void ChooseTeamsFriendlyCommon(MenuEntry *entry);
void ChooseTeamsFriendlyCommon2(MenuEntry *entry);
void ChooseTeamsFriendlyInit(void);
void ChooseTeamsFriendlyInitFinish(void);
void SetTeamsCoordinates(void);
void SelectTeamsReinit(void);
void SelectTeamsInit(void);
void SelTeamForTacticsInit(void);
void ChooseTeamsInit(void);

/* ---- Team selection menu callbacks (Chunks 107-108) ---- */
void DeselectAllTeams(void);
void ChangeTeams(void);
void AbortChooseTeamsFriendly(void);
void ChooseTeamsFriendlyOnSelect76(void);
void ViewSelected(void);
void ExitChooseTeams2(void);
void ChooseTeamsPlayMatchSelected(void);

/* ---- Team navigation stack & contest checking (Chunk 109) ---- */
uint8_t *GetCountryName(uint16_t countryId);
void PushContinent(uint16_t countryId);
uint16_t PopContinent(void);
void SetSelectedTeamsStackTop(void);
void PushLastSelectedTeam(void);
void GetSelectedTeamsStackTop(void);
void MarkSelectedTeamsStackLocation(void);
void IsContestContinentalCup(void);
uint16_t IsClubTeamsContest(uintptr_t contest);
void SetTeamsTypeForSelectedContest(void);

/* ---- SelectTeamsFinalMenu ---- */
void SelectTeamsFinalMenu(uint16_t mode);

/* ---- National team selector utilities (Chunk 91) ---- */
uint8_t *GetNationalityRecordPtr(uint16_t teamFileAndOrdinal);
int16_t GetNationalTeamNumber(uint16_t nationality);
int16_t GetNationalTeamNumberFromTeamFileId(uint16_t teamFileId);
uint32_t GetNationalityAndTeamFile(uint16_t teamFileAndOrdinal);
int16_t IsTeamCodeOkForNationalSelector(uint16_t code);
int16_t IsPlayerOkForNationalSelector(void);

#endif
