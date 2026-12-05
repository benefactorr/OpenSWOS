/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 */
/* career_manager_identity.c — UNTANGLE step 3 (overlay retirement, pilot 4).
 *
 * The manager-identity block (mrOrMs toggle + the MR/MS, first-name and surname
 * text buffers + player nationality) lifted out of the careerFileBuffer overlay
 * into a standalone typed `ManagerIdentity` struct. Real labels (not .equ) so
 * every reader (career_init / chairman_memo) + the save FX(...) descriptors keep
 * working unchanged. Overlay run becomes a .skip 30 hole (no cascade). Audited:
 * name/surname are SEPARATE StringCopy targets (no cross-field adjacency), no
 * raw careerFileBuffer+offset. See project_career_overlay_extraction_recipe.
 */
#include "swos_types.h"
#include "swos_platform.h"
#include "manager_career.h"
#include "career_season.h"
#include "comp_identity.h"
#include "conti_season.h"
#include "uefa_coef.h"
#include <string.h>

typedef struct {
    uint16_t mrOrMs;
    uint8_t  managerSexBuffer[4];      /* "MR" / "MS" */
    uint8_t  managerNameBuffer[9];
    uint8_t  managerSurnameBuffer[13];
    uint16_t plNationality;
} ManagerIdentity;

_Static_assert(sizeof(ManagerIdentity) == 30,
               "ManagerIdentity must stay 30 bytes (overlay-exact)");
_Static_assert(offsetof(ManagerIdentity, mrOrMs)               ==  0, "mgr layout");
_Static_assert(offsetof(ManagerIdentity, managerSexBuffer)     ==  2, "mgr layout");
_Static_assert(offsetof(ManagerIdentity, managerNameBuffer)    ==  6, "mgr layout");
_Static_assert(offsetof(ManagerIdentity, managerSurnameBuffer) == 15, "mgr layout");
_Static_assert(offsetof(ManagerIdentity, plNationality)        == 28, "mgr layout");

/* Standalone zero-init BSS storage — pure C (was an __asm__ .skip block;
 * converted for the WASM/Emscripten target, which rejects asm-defined data
 * symbols — see docs/WASM.md §4b). Independent globals matching the old
 * member labels' names/types/sizes; the typed base + overlay pads were unused
 * scaffolding and are dropped. Each member is &symbol-addressed in the save,
 * so the format is unchanged. */
uint16_t _mrOrMs;
uint8_t  _managerSexBuffer[4];      /* "MR" / "MS" */
uint8_t  _managerNameBuffer[9];
uint8_t  _managerSurnameBuffer[13];
uint16_t _plNationality;

/* Independent of the original reputation used by the job-offer engine. */
unsigned ManagerSetupAge = MANAGER_DEFAULT_AGE;
uint16_t ManagerStartingAge, ManagerReputation, ManagerSeasonDone;
uint16_t ManagerAppointmentDate, ManagerAnnualPoints, ManagerAnnualExtras;
uint32_t ManagerAge;

extern uint16_t _currentSeasonShowing, _careerSeasonsCompleted, _seasonFinished;
extern uint16_t _currentDivisionIndex, _expectedLeagueRankIndex, _teamSelectionKeyCacheCount;
extern uint16_t _selTeamNumber, _isNationalSelector, _playPromotedAnimation;
extern SeasonInformations _seasonInformationsArray[];
extern TeamFileEx _careerTeam;
extern uint16_t GetAveragePlayerPrice(TeamFileEx *);
extern uint8_t *_currentCompetitionPtr, *_secondaryCompetitionPtr;
extern uint8_t *_tertiaryCompetitionPtr, *_quaternaryCompetitionPtr;
extern CompetitionSlotBuffer _primaryCompetitionBuf, _competitionContextBuf;
extern CompetitionSlotBuffer _tertiaryCompetitionContextBuf, _euroCupsCompetitionContextBuf;

enum { PROMOTION_COUNTED = 1, QUALIFICATION_COUNTED = 2, LOWER_TITLE_COUNTED = 4, CUP_BITS_SHIFT = 3 };

static unsigned at_most(unsigned value, unsigned limit)
{
    return value < limit ? value : limit;
}

unsigned ManagerCareer_AnnualGain(unsigned points)
{
    return points <= 65 ? points : at_most(85, 65 + (points - 65) / 2);
}

unsigned ManagerCareer_Stars(void)
{
    static const unsigned thresholds[] = {100, 250, 450, 700, 1000};
    unsigned stars = 0;
    while (stars < sizeof thresholds / sizeof thresholds[0] && ManagerReputation >= thresholds[stars])
        ++stars;
    return stars;
}

void ManagerCareer_BeginSeason(void)
{
    ManagerSeasonDone = ManagerAppointmentDate = ManagerAnnualPoints = ManagerAnnualExtras = 0;
}

void ManagerCareer_New(unsigned age)
{
    if (age < MANAGER_MIN_AGE || age > MANAGER_MAX_START_AGE)
        age = MANAGER_DEFAULT_AGE;
    ManagerAge = ManagerStartingAge = (uint16_t)age;
    ManagerReputation = 0;
    ManagerCareer_BeginSeason();
}

static void add_points(unsigned points)
{
    const unsigned before = ManagerCareer_AnnualGain(ManagerAnnualPoints);
    ManagerAnnualPoints += points;
    const unsigned gain = ManagerCareer_AnnualGain(ManagerAnnualPoints) - before;
    ManagerReputation = (uint16_t)at_most(1000, ManagerReputation + gain);
}

static int national_side(uint16_t team)
{
    return (team >> 8) >= 80 && (team >> 8) <= 85;
}

static unsigned league_prestige(uint16_t team)
{
    unsigned coefficient = 0;
    for (unsigned year = 0; year < 5; ++year)
        coefficient += g_uefaCoef.hist[year][team >> 8];
    /* Use the association's five-season coefficient where the world tracks it.
       Keep a neutral scale for leagues without association data. */
    return coefficient ? at_most(10, coefficient / 9000) : 4;
}

static unsigned continental_points(unsigned id, int won, int tier)
{
    if (id == COMPID_worldCup2)
        return won ? 120 : 70;
    if (comp_is_continental_cup((uint8_t)id))
        return won ? 80 : 40;
    if (id == COMPID_euroCup || id == COMPID_copaLibertadores || tier == 0)
        return won ? 80 : 40;
    if (id == COMPID_cupWinnersCup || tier == 1)
        return won ? 50 : 32;
    if (id == COMPID_uefaCup || tier == 2)
        return won ? 40 : 25;
    return 0;
}

typedef struct ManagerAwards {
    unsigned events[256];
    unsigned title, mainCup, superCup, promotion, clubCupTiers;
} ManagerAwards;

static unsigned club_cup_tier(unsigned id, int tier)
{
    if (id == COMPID_euroCup || id == COMPID_copaLibertadores || tier == 0)
        return MANAGER_PREMIER_CUP;
    if (id == COMPID_cupWinnersCup || tier == 1)
        return MANAGER_SECONDARY_CUP;
    if (id == COMPID_uefaCup || tier == 2)
        return MANAGER_THIRD_CUP;
    return 0;
}

static void note_continental(ManagerAwards *awards, unsigned id, unsigned points)
{
    if (points > awards->events[id])
        awards->events[id] = points;
}

static void note_title(ManagerAwards *awards, unsigned division, unsigned prestige)
{
    unsigned points = division ? 20 : 25 + 2 * prestige;
    if (points > awards->title)
        awards->title = points;
    if (division)
        ManagerAnnualExtras |= LOWER_TITLE_COUNTED;
}

static void note_winners(ManagerAwards *awards, unsigned season, uint16_t team,
                         unsigned prestige, int historical)
{
    const unsigned count = at_most(_careerWinnerCounts[season], CAREER_WINNERS_PER_SEASON);
    for (unsigned i = 0; i < count; ++i) {
        const CareerWinnerRecord *winner = &_careerWinners[season][i];
        if (winner->teamId != team)
            continue;
        const unsigned id = winner->competitionId;
        if (!winner->kind && !national_side(team)) {
            note_title(awards, winner->division, prestige);
        } else {
            const unsigned points = continental_points(id, 1, -1);
            if (points) {
                note_continental(awards, id, points);
                awards->clubCupTiers |= club_cup_tier(id, -1);
            } else if (historical && (id == COMPID_englishCup || id == 120))
                awards->mainCup = 15 + prestige * 3 / 2;
        }
    }
}

static void note_live_competitions(ManagerAwards *awards, const SeasonInformations *record,
                                   unsigned prestige)
{
    const uint8_t *defs[] = {_currentCompetitionPtr, _secondaryCompetitionPtr,
                             _tertiaryCompetitionPtr, _quaternaryCompetitionPtr};
    const CompetitionSlotBuffer *slots[] = {&_primaryCompetitionBuf, &_competitionContextBuf,
                                            &_tertiaryCompetitionContextBuf, &_euroCupsCompetitionContextBuf};
    const int results[] = {record->comp1Result, record->comp2Result, record->comp3Result, record->comp4Result};
    for (unsigned i = 0; i < 4; ++i) {
        if (!defs[i])
            continue;
        const DIYCompetition *competition = &slots[i]->tourn.header;
        const unsigned id = comp_id(defs[i]);
        const int won = competition->winnerTeam == record->clubNo &&
            (competition->competitionFinished || results[i] == 1);
        const int tier = i == 3 && (id == COMPID_contiMain || id == COMPID_contiTie)
            ? Conti_TrophyTier() : -1;
        const unsigned trophy = continental_points(id, won, tier);
        if (trophy && (won || results[i] == -100)) {
            note_continental(awards, id, trophy);
            awards->clubCupTiers |= club_cup_tier(id, tier);
        } else if (won && !_isNationalSelector && !trophy) {
            char name[sizeof competition->competitionName + 1];
            memcpy(name, competition->competitionName, sizeof competition->competitionName);
            name[sizeof name - 1] = 0;
            if (i < 3 && (strstr(name, "SUPER CUP") || strstr(name, "SUPERCUP") ||
                strstr(name, "SUPER COPPA") || strstr(name, "SUPERCOPPA") || strstr(name, "COMMUNITY SHIELD")))
                awards->superCup = 5;
            else if (i == 0 && competition->competitionType == 0 && !comp_is_type0_cup((uint8_t)id))
                note_title(awards, _currentDivisionIndex, prestige);
            else if ((i == 1 || i == 2) && competition->competitionType != 0 &&
                     id >= 112 && id != COMPID_englishLeagueCup && id != 121 &&
                     !strstr(name, "LEAGUE CUP") && !strstr(name, "LIGA CUP"))
                awards->mainCup = 15 + prestige * 3 / 2;
        }
    }
}

static unsigned achievement_points(const ManagerAwards *awards)
{
    unsigned points = awards->title + awards->mainCup + awards->superCup;
    if (awards->promotion && !(ManagerAnnualExtras & LOWER_TITLE_COUNTED)) {
        points += 15;
        ManagerAnnualExtras |= PROMOTION_COUNTED;
    }
    for (unsigned i = 0; i < 256; ++i)
        points += awards->events[i];
    ManagerAnnualExtras |= awards->clubCupTiers << CUP_BITS_SHIFT;
    return points;
}

void ManagerCareer_Complete(const SeasonInformations *record)
{
    if (!ManagerStartingAge || ManagerSeasonDone || !_seasonFinished ||
        _currentSeasonShowing >= CAREER_WINNER_SEASONS)
        return;
    ManagerSeasonDone = 1;
    ++ManagerAge;

    ManagerAwards awards = {0};
    unsigned annual = 5;
    if (record->clubNo == _selTeamNumber && record->clubName[0]) {
        const unsigned prestige = league_prestige(record->clubNo);
        const unsigned strength = at_most(GetAveragePlayerPrice(&_careerTeam), 49);
        unsigned role = _isNationalSelector ? 5 + strength * 10 / 49 :
            _currentDivisionIndex ? 2 + prestige * 3 / 10 : 5 + prestige;
        if (!_isNationalSelector && !_currentDivisionIndex &&
            (strength >= 28 || UefaCoef_Club(record->clubNo) >= 320))
            role += 5 + at_most(10, (strength > 28 ? strength - 28 : 0) / 2 +
                                   (_expectedLeagueRankIndex < 4 ? 3 : 0));
        const unsigned dates = _teamSelectionKeyCacheCount;
        annual += dates ? role * (dates - at_most(dates, ManagerAppointmentDate)) / dates : 0;
        CareerWinners_RecordFinishedNationalSlots();
        note_winners(&awards, _currentSeasonShowing, record->clubNo, prestige, 0);
        note_live_competitions(&awards, record, prestige);
        awards.promotion = !_isNationalSelector && _playPromotedAnimation;
        annual += achievement_points(&awards);
    }
    add_points(annual);
}

void ManagerCareer_Rollover(const SeasonInformations *record, int qualified)
{
    if (!ManagerSeasonDone || national_side(record->clubNo) || !record->clubName[0])
        return;
    if (record->tournamentStatus == 3 &&
        !(ManagerAnnualExtras & (LOWER_TITLE_COUNTED | PROMOTION_COUNTED))) {
        ManagerAnnualExtras |= PROMOTION_COUNTED;
        add_points(15);
    }
    const unsigned awardedCups = ManagerAnnualExtras >> CUP_BITS_SHIFT;
    if ((qualified & ~awardedCups) && !(ManagerAnnualExtras & QUALIFICATION_COUNTED)) {
        ManagerAnnualExtras |= QUALIFICATION_COUNTED;
        add_points(10);
    }
}

void ManagerCareer_Migrate(void)
{
    ManagerCareer_New(MANAGER_DEFAULT_AGE);
    const unsigned end = at_most(_currentSeasonShowing, CAREER_WINNER_SEASONS);
    unsigned recorded = 0;
    for (unsigned season = 0; season < end; ++season) {
        const SeasonInformations *record = &_seasonInformationsArray[season];
        if (!record->clubName[0] || record->clubNo == UINT16_MAX)
            continue;
        unsigned national = national_side(record->clubNo);
        ManagerAwards awards = {0};
        ManagerCareer_BeginSeason();
        note_winners(&awards, season, record->clubNo, 4, 1);
        if (national) {
            if (record->trophyFlags & 1)
                note_continental(&awards, COMPID_worldCup2, 120);
            if (record->trophyFlags & 2) {
                unsigned continental = 0;
                for (unsigned id = 0; id < 256; ++id)
                    if (comp_is_continental_cup((uint8_t)id))
                        continental += awards.events[id];
                if (!continental)
                    note_continental(&awards, COMPID_europeanChampionships2, 80);
            }
        } else {
            if ((record->trophyFlags & (1u << 2)) && !awards.events[COMPID_copaLibertadores])
                note_continental(&awards, COMPID_euroCup, 80);
            if (record->trophyFlags & (1u << 3))
                note_continental(&awards, COMPID_uefaCup, 40);
            if (record->trophyFlags & (1u << 4))
                note_continental(&awards, COMPID_cupWinnersCup, 50);
            awards.promotion = record->tournamentStatus == 3;
        }
        add_points(5 + (national ? 5 : 2) + achievement_points(&awards));
        ++recorded;
    }
    const unsigned completed = recorded > _careerSeasonsCompleted ? recorded : _careerSeasonsCompleted;
    ManagerAge += completed;
    ManagerReputation = (uint16_t)at_most(1000, ManagerReputation + 5 * (completed - recorded));
    ManagerCareer_BeginSeason();
}
