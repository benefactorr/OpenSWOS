#include "career_params.h"
#include "career_season.h"
#include "endian_helpers.h"
#include "job_offers.h"
#include "manager_career.h"
#include "modern_national.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

enum { TEAMS = 100, CAREERS = 160, SEASONS = 20, FIRST_NATION = 0x5100 };

CareerParams _careerParams = {.num_seasons = 35, .job_offer_waves = 1,
                             .job_offers_capacity = CAREER_MAX_JOB_OFFERS};
JobOffer _jobOffers[CAREER_JOB_OFFER_STORAGE], _newJobOffers[CAREER_JOB_OFFER_STORAGE];
uint16_t _numJobOffers, _numNewJobOffers;
uint16_t _gameType = 4, _teamNoOfferAccepted = UINT16_MAX;
uint16_t _teamSelectionKeyCacheIndex, _teamSelectionKeyCacheCount = 81;
uint16_t _currentSeasonShowing, _seasonFinished, _careerJobOfferMode;
uint16_t _selTeamNumber, _lastNationalityCall = FIRST_NATION + 20;
uint16_t _teamNoOfferingJob;
int16_t _jobOfferOrdinal;
uint16_t _numNationalTeams = TEAMS;
uint8_t _seed2, _randXorIndex2;
NationalTeamRecord _nationalTeams[TEAMS];
SeasonInformations _seasonInformationsArray[CAREER_WINNER_SEASONS];
uint16_t ManagerStartingAge = 35, ManagerReputation, ManagerSeasonDone;
uint32_t ManagerAge;
static int modern;

uint8_t World_FileCountry(uint8_t file) { return file; }
void SetExitMenuFlag(void) {}
int ModernRuntime_Enabled(void) { return modern; }
const NationalTeamRecord *ModernNational_Record(uint16_t team)
{
    return team >= FIRST_NATION && team < FIRST_NATION + TEAMS
         ? &_nationalTeams[team - FIRST_NATION] : NULL;
}
int ModernNational_CanManage(uint16_t team) { return ModernNational_Record(team) != NULL; }
int ClassicNational_CanManage(uint16_t team) { return ModernNational_CanManage(team); }
unsigned ModernNational_SeedingStrength(const NationalTeamRecord *record)
{
    return 6 + 40 * record->teamOrdinal / TEAMS;
}

static void check_career(unsigned career, unsigned *letters, unsigned *strength,
                         unsigned *earlier, unsigned *foreign, unsigned *small, unsigned *elite)
{
    Career_ResetNationalOffers();
    _nationalOfferRandom = 0x7a0019ddu + career * 0x13a5d99u;
    unsigned seen[TEAMS] = {0};
    for (unsigned season = 0; season < SEASONS; ++season) {
        _currentSeasonShowing = season;
        _selTeamNumber = season >= 8 ? FIRST_NATION + 32 : 0x0803;
        _numJobOffers = CAREER_MAX_JOB_OFFERS;
        _numNewJobOffers = 0;
        _seasonFinished = ManagerSeasonDone = 0;
        ManagerAge = ManagerStartingAge + season;
        unsigned found = 0;
        for (unsigned date = 1; date <= _teamSelectionKeyCacheCount; ++date) {
            _teamSelectionKeyCacheIndex = date;
            if (date == _teamSelectionKeyCacheCount) {
                _seasonFinished = ManagerSeasonDone = 1;
                ++ManagerAge;
            }
            Career_MaybeGenerateNationalOffer();
            const uint32_t random = _nationalOfferRandom;
            const unsigned count = _numNewJobOffers;
            Career_MaybeGenerateNationalOffer();
            assert(count == _numNewJobOffers && random == _nationalOfferRandom);
            for (unsigned i = 0; i < count - found; ++i) {
                const unsigned team = _newJobOffers[i].teamNo;
                assert(team != _selTeamNumber && team >= FIRST_NATION && team < FIRST_NATION + TEAMS);
                assert(_newJobOffers[i].amountOffered == UINT32_MAX);
                const unsigned rank = team - FIRST_NATION;
                assert(!seen[rank] || season + 1 > seen[rank] + 1);
                seen[rank] = season + 1;
                *strength += rank;
                *earlier += !_seasonFinished;
                *foreign += team != _lastNationalityCall;
                *small += rank < 25;
                *elite += rank >= 90;
            }
            found = count;
        }
        assert(Career_ClubOfferCount() == CAREER_MAX_JOB_OFFERS);
        assert(season >= NATIONAL_OFFER_MIN_SEASONS || found == 0);
        *letters += found;
    }
}

int main(void)
{
    assert(Career_NationalOfferChance(0) == 625 && Career_NationalOfferChance(1000) == 4000);
    for (unsigned i = 0; i < TEAMS; ++i) {
        _nationalTeams[i].countryNumber = FIRST_NATION >> 8;
        _nationalTeams[i].teamOrdinal = i;
        BE_WRITE_U16(&_nationalTeams[i].skillOrPrice, 12 + 23 * i / TEAMS);
    }
    for (unsigned i = 0; i < CAREER_MAX_JOB_OFFERS; ++i)
        _jobOffers[i] = (JobOffer){.teamNo = 0x0800 + i, .amountOffered = 50000};
    ManagerReputation = 400;
    _currentSeasonShowing = 4;
    _teamNoOfferingJob = FIRST_NATION;
    AddJobOffer(_teamNoOfferingJob, UINT32_MAX);
    assert(_numNewJobOffers == 1);
    RejectJobOffer();
    assert(_numNewJobOffers == 0 && ManagerReputation == 400);
    ++_currentSeasonShowing;
    AddJobOffer(_teamNoOfferingJob, UINT32_MAX);
    assert(_numNewJobOffers == 0);
    ++_currentSeasonShowing;
    AddJobOffer(_teamNoOfferingJob, UINT32_MAX);
    assert(_numNewJobOffers == 1);
    static const unsigned reputation[] = {50, 175, 350, 575, 850, 1000};
    static const unsigned minimum[] = {1, 2, 3, 4, 5, 6};
    static const unsigned maximum[] = {2, 3, 5, 6, 8, 10};
    for (modern = 0; modern <= 1; ++modern) {
        unsigned previous = 0;
        for (unsigned i = 0; i < 6; ++i) {
            unsigned letters = 0, strength = 0, earlier = 0, foreign = 0, small = 0, elite = 0;
            ManagerReputation = reputation[i];
            for (unsigned career = 0; career < CAREERS; ++career)
                check_career(career, &letters, &strength, &earlier, &foreign, &small, &elite);
            const unsigned eligible = CAREERS * (SEASONS - NATIONAL_OFFER_MIN_SEASONS);
            const unsigned average = strength / letters;
            assert(letters >= minimum[i] * eligible && letters <= maximum[i] * eligible);
            assert(average > previous);
            if (i == 5)
                assert(average >= 82 && average >= previous + 3);
            assert(earlier * 10 > letters * 9 && foreign * 10 > letters * 9);
            assert(small && elite); /* Both outside the usual range still have a chance. */
            previous = average;
            printf("%s %u points: %.2f offers, mean percentile %u, %.1f%% during season\n",
                   modern ? "2026/27" : "1996/97", reputation[i], (double)letters / eligible,
                   average, 100.0 * earlier / letters);
        }
    }
    puts("Eligibility, offer timing, strength, cooldown, and full club inbox passed");
}
