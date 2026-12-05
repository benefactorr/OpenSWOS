#include "manager_career.h"
#include "career_season.h"
#include "comp_identity.h"
#include "uefa_coef.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

uint16_t _currentSeasonShowing, _careerSeasonsCompleted, _seasonFinished;
uint16_t _currentDivisionIndex, _expectedLeagueRankIndex, _teamSelectionKeyCacheCount;
uint16_t _selTeamNumber, _isNationalSelector, _playPromotedAnimation, _euroCupSlotIndex;
TeamFileEx _careerTeam;
SeasonInformations _seasonInformationsArray[CAREER_WINNER_SEASONS];
uint8_t *_currentCompetitionPtr, *_secondaryCompetitionPtr;
uint8_t *_tertiaryCompetitionPtr, *_quaternaryCompetitionPtr;
CompetitionSlotBuffer _primaryCompetitionBuf, _competitionContextBuf;
CompetitionSlotBuffer _tertiaryCompetitionContextBuf, _euroCupsCompetitionContextBuf;
CareerWinnerRecord _careerWinners[CAREER_WINNER_SEASONS][CAREER_WINNERS_PER_SEASON];
uint16_t _careerWinnerCounts[CAREER_WINNER_SEASONS];
UefaCoefState g_uefaCoef;

static uint16_t strength;
uint16_t GetAveragePlayerPrice(TeamFileEx *team) { (void)team; return strength; }
uint32_t UefaCoef_Club(uint16_t team) { (void)team; return 0; }
int32_t Conti_TrophyTier(void) { return -1; }
void CareerWinners_RecordFinishedNationalSlots(void) {}

static void play_season(unsigned season, uint16_t team, int division, unsigned date,
                        int leagueTitle, int continentalId, int promoted, int qualified)
{
    ManagerCareer_BeginSeason();
    ManagerAppointmentDate = date;
    _currentSeasonShowing = season;
    _selTeamNumber = team;
    _isNationalSelector = team >> 8 >= 80;
    _currentDivisionIndex = division;
    _seasonFinished = 1;
    _playPromotedAnimation = promoted;
    _teamSelectionKeyCacheCount = 100;
    SeasonInformations *record = &_seasonInformationsArray[season];
    *record = (SeasonInformations){.clubNo = team, .clubName = "TEST TEAM"};
    unsigned n = 0;
    if (leagueTitle)
        _careerWinners[season][n++] = (CareerWinnerRecord){team, COMPID_englishLeague, division, 0};
    if (continentalId >= 0)
        _careerWinners[season][n++] = (CareerWinnerRecord){team, continentalId, 0, 1};
    _careerWinnerCounts[season] = n;
    ManagerCareer_Complete(record);
    const unsigned age = ManagerAge, points = ManagerReputation;
    ManagerCareer_Complete(record);
    assert(ManagerAge == age && ManagerReputation == points);
    record->tournamentStatus = promoted ? 3 : 0;
    ManagerCareer_Rollover(record, qualified);
    const unsigned after = ManagerReputation;
    ManagerCareer_Rollover(record, qualified);
    assert(ManagerReputation == after);
}

int main(void)
{
    ManagerCareer_New(80);
    assert(ManagerAge == 80 && ManagerCareer_Stars() == 0);
    strength = 20;
    play_season(0, 1, 1, 0, 1, -1, 1, 0);
    assert(ManagerAge == 81 && ManagerReputation == 28); /* Title includes promotion. */
    play_season(1, 2, 0, 90, 0, -1, 0, 0);
    assert(ManagerAge == 82 && ManagerReputation == 33); /* Late appointment. */
    play_season(2, 0x5001, 0, 0, 0, COMPID_worldCup2, 0, 0);
    assert(ManagerAge == 83 && ManagerReputation == 118 && ManagerCareer_Stars() == 1);
    assert(ManagerCareer_AnnualGain(65) == 65 && ManagerCareer_AnnualGain(75) == 70);
    assert(ManagerCareer_AnnualGain(120) == 85);

    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        ManagerCareer_New(35);
        strength = scenario == 0 ? 20 : 33;
        g_uefaCoef.hist[0][0] = scenario ? 63000 : 0;
        unsigned reached[6] = {0};
        for (unsigned season = 0; season < 35; ++season) {
            unsigned year = season + 1;
            int international = scenario == 2 && year % 3 == 0 ? COMPID_euroCup :
                                scenario == 1 && year % 7 == 0 ? COMPID_uefaCup : -1;
            play_season(season, 1, scenario == 0, 0, scenario && year % 4 == 0,
                        international, 0, scenario && year % 3 != 1);
            unsigned stars = ManagerCareer_Stars();
            if (stars && !reached[stars])
                reached[stars] = year;
            assert(ManagerAge == 35 + year && ManagerReputation <= 1000);
            if (year == 5 || year == 10 || year == 15 || year == 20 || year == 35)
                printf("%u season %u: %u points, %u stars\n", scenario, year,
                       ManagerReputation, ManagerCareer_Stars());
        }
        assert(scenario ? ManagerReputation == 1000 : ManagerReputation < 450);
        if (scenario == 1) {
            printf("Successful thresholds: %u/%u/%u/%u/%u seasons\n",
                   reached[1], reached[2], reached[3], reached[4], reached[5]);
            assert(reached[1] >= 3 && reached[1] <= 5);
            assert(reached[2] >= 5 && reached[2] <= 8);
            assert(reached[3] >= 8 && reached[3] <= 12);
            assert(reached[4] >= 12 && reached[4] <= 16);
            assert(reached[5] >= 15 && reached[5] <= 25);
        }
    }
    _currentSeasonShowing = 10;
    _careerSeasonsCompleted = 1; /* Legacy counter counts accepted jobs. */
    ManagerCareer_Migrate();
    assert(ManagerAge == 45 && ManagerStartingAge == 35 && !ManagerSeasonDone);
    assert(ManagerReputation > 50 && ManagerReputation < 1000);
    puts("Manager lifecycle, achievements, annual cap and legacy reconstruction passed");
    return 0;
}
