#include "career_status.h"
#include "comp_identity.h"
#include "modern_career_roster.h"
#include "world.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

extern TeamFileEx _careerTeam;
extern uint16_t _gameType, _trainingGame, _selTeamNumber, _numSelectedTeams, _plgD3Param;
extern uint16_t _careerNumPlayers;
extern uint8_t _currentMatchPlayers[];
extern void ApplyPlayerStatusAfterSim(TeamGame *team, TeamFileEx *players);

static void build_team(TeamFileEx *team, unsigned file, unsigned ordinal, unsigned control)
{
    static const unsigned roles[16] = {0, 1, 3, 3, 2, 4, 6, 6, 5, 7, 7, 0, 3, 6, 7, 2};
    memset(team, 0, sizeof *team);
    team->team.countryNumber = (uint8_t)file;
    team->team.teamOrdinal = (uint8_t)ordinal;
    team->team.teamControls = (uint8_t)control;
    for (unsigned i = 0; i < 16; ++i) {
        snprintf((char *)team->players[i].playerName, sizeof team->players[i].playerName,
                 "PLAYER %u", i);
        team->team.playerNumbers[i] = (uint8_t)i;
        team->players[i].positionAndFace = (uint8_t)(roles[i] << PF_POSITION_SHIFT);
        team->players[i].price = (int8_t)(40 - i);
    }
}

static void red_card(TeamFileEx *team, unsigned player)
{
    TeamGame inGame = {0};
    for (unsigned i = 0; i < 16; ++i)
        inGame.players[i].playerIndex = -1;
    inGame.players[player].playerIndex = (int8_t)player;
    inGame.players[player].numYellowCards = 3;
    ApplyPlayerStatusAfterSim(&inGame, team);
}

static void check_world(const char *world)
{
    assert(World_Set(world) == 0);
    CareerCards_Reset();
    _gameType = 4;
    _trainingGame = 0;
    _plgD3Param = 1;
    _selTeamNumber = 0x0801;
    _careerNumPlayers = 16;
    _numSelectedTeams = 1;
    TeamFileEx *home = &_careerTeam, *away = &_selectedTeams[0];
    build_team(home, 8, 1, 2);
    build_team(away, 8, 2, 1);
    memcpy(_currentMatchPlayers, home->team.playerNumbers, 16);
    PlayerFile *human = &home->players[2], *cpu = &away->players[2];
    const uint16_t humanClub = 0x0801, cpuClub = 0x0802;
    human->cardsInjuries = 2;   /* An older save cannot identify its competition. */

    CareerCards_Begin(COMPID_uefaTieChampionsLeague, home, away);
    red_card(home, 2);
    red_card(away, 2);
    assert(!CareerCards_Ban(humanClub, human));
    CareerCards_End(1);

    CareerCards_Begin(COMPID_englishLeague, home, away);
    assert(!CareerCards_Ban(humanClub, human));
    assert(!(GetNumberOfAvailablePlayers(home, -1, 11) >> 16));
    red_card(home, 2);
    CareerCards_End(1);

    CareerCards_Begin(COMPID_englishCup, home, away);
    assert(!CareerCards_Ban(humanClub, human));
    assert(!CareerCards_Ban(cpuClub, cpu));
    red_card(home, 2);
    CareerCards_End(1);

    CareerCards_Begin(COMPID_euroCup, home, away);
    assert(CareerCards_Ban(humanClub, human) == 2);
    assert(CareerCards_Ban(cpuClub, cpu) == 2);
    assert(GetNumberOfAvailablePlayers(home, 0, 11) >> 16);
    ClassicCareer_SelectAI(away);
    for (unsigned i = 0; i < 11; ++i)
        assert(away->team.playerNumbers[i] != 2);
    CareerCards_End(0);

    TeamFileEx other;
    build_team(&other, 8, 3, 1);
    CareerCards_Begin(COMPID_euroCup, &other, away);
    CareerCards_End(1); /* The AI served its ban. The human club was absent. */

    CareerCards_Begin(COMPID_euroCup, home, away);
    assert(CareerCards_Ban(humanClub, human) == 2);
    assert(CareerCards_Ban(cpuClub, cpu) == 1);
    CareerCards_End(1);
    CareerCards_Begin(COMPID_englishLeague, home, away);
    assert(CareerCards_Ban(humanClub, human) == 2);
    CareerCards_End(1);
    CareerCards_Begin(COMPID_englishCup, home, away);
    assert(CareerCards_Ban(humanClub, human) == 2);
    CareerCards_End(0);

    TeamFileEx nation, rival;
    build_team(&nation, 80, 1, 2);
    build_team(&rival, 80, 2, 1);
    CareerCards_Begin(COMPID_worldCupQualifyingGroup1, &nation, &rival);
    CareerCards_Record(0x5001, &nation.players[2], 2);
    CareerCards_End(1);
    CareerCards_Begin(COMPID_europeanChampionships2, &nation, &rival);
    assert(!CareerCards_Ban(0x5001, &nation.players[2]));
    CareerCards_End(1);
    CareerCards_Begin(COMPID_worldCup2, &nation, &rival);
    assert(CareerCards_Ban(0x5001, &nation.players[2]) == 2);
    CareerCards_End(1);

    CareerCards_Begin(COMPID_friendly, home, away);
    assert(!CareerCards_Ban(humanClub, human));
    CareerCards_End(1);
    CareerCards_Begin(COMPID_euroCup, home, away);
    assert(CareerCards_Ban(humanClub, human) == 1);
    assert(!CareerCards_Ban(cpuClub, cpu));
    CareerCards_End(1);
    CareerCards_Begin(COMPID_euroCup, home, away);
    assert(!CareerCards_Ban(humanClub, human));
    CareerCards_End(0);
    CareerCards_Begin(COMPID_englishCup, home, away);
    assert(CareerCards_Ban(humanClub, human) == 2);
    CareerCards_End(0);
    printf("%s competition suspensions PASS\n", world);
}

int main(void)
{
    check_world("9697");
    check_world("2627");
    return 0;
}
