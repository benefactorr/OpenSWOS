/* career_params.c — runtime-tunable career-mode balance knobs.
 *
 * These defaults are the original hard-coded SWOS values; the game behaves exactly as
 * before unless bin/data_json/career_params.json overrides a field at startup
 * (DataJson_LoadCareerParams in save_format_json.c, SDL build). Compiled on both ports. */
#include "career_params.h"
#include "world.h"
#include "play_match_menu.h"

unsigned CareerParams_TrialPosition(unsigned roll)
{
    static const uint8_t positions[] = {3, 3, 6, 6, 7, 7, 0, 1, 2, 4, 5};
    return positions[((roll & 255u) * sizeof positions) >> 8];
}

void CareerParams_MatchSubstitutions(uint16_t gameType, uint16_t training,
                                    int16_t *allowed, int16_t *bench)
{
#ifdef SWOS_SDL_BUILD
    if (gameType == GAME_TYPE_CAREER && !training) {
        if (allowed) *allowed = World_Current() == WORLD_2627 ? 5 : 3;
        *bench = 5;
    }
#else
    (void)gameType;
    (void)training;
    (void)allowed;
    (void)bench;
#endif
}

CareerParams _careerParams = {
    /* finances: starting balance */
    .start_balance_value_mult = 3,
    .start_balance_pct_min    = 80,
    .start_balance_pct_range  = 40,
    .start_balance_scale      = 1000,

    /* finances: gate receipts */
    .gate_value_divisor    = 4000,
    .gate_league_mult_home = 10000,
    .gate_league_mult_away = 2000,
    .gate_cup_mult         = 6000,

    /* finances: wages */
    .wage_trialist_pct = 33,
    .wage_reserve_pct  = 66,
    .wage_scale        = 96,

    /* board / chairman expectations */
    .board_ratio_ok       = 30,
    .board_ratio_good     = 10,
    .board_ratio_poor     = -10,
    .board_ratio_terrible = -30,
    .board_percentile_low  = 25,
    .board_percentile_high = 75,
    .board_secondary_top2_bonus = 2,
    .board_tertiary_top2_bonus  = 2,
    .board_euro_top2_bonus      = 3,

    /* the rest of Career+'s finances: the original's */
    .wage_pct = 100,
    .team_value_wage_pct = 100,
    .running_cost_mode = 0,
    .running_cost_pct = 100,
    .league_gate_mult = 1,
    .sponsorship_mode = 0,
    .sponsorship_weeks = { 0, 0, 0, 0 },
    .league_distribution_weeks = { 0, 0, 0, 0 },
    .profit_loss_sponsorship = 0,

    /* transfers: the original's */
    .transfer_quota_mode = 0,
    .transfer_quota = 256,
    .foreign_refill_mult = 1,
    .listed_bid_chance = 11,
    .foreign_bid_chance = 8,
    .domestic_buyer_mode = 0,

    /* job offers: the original's */
    .job_offer_expiry = 1,
    .job_offer_first_week = 0,
    .job_offer_waves = 0,
    .job_offer_stop_season7 = 1,
    .job_offer_phase_gate = 1,
    .job_offer_own_national = 1,
    .job_offer_pass = 42,
    .job_offer_rep_high_pct = 100,
    .job_offer_rep_low_pct = 75,
    .job_offer_selector_clubs = 0,
    .job_offer_national_chance = 0,
    .job_offer_abroad_chance = 0,

    /* career length */
    .num_seasons = 20,

    /* list capacities: the original's (include/career_capacity.h) */
    .foreign_pool_capacity    = CAREER_ORIG_FOREIGN_POOL,
    .foreign_listing_capacity = CAREER_ORIG_FOREIGN_LISTING,
    .transfer_list_capacity   = CAREER_ORIG_TRANSFER_LIST,
    .job_offers_capacity      = CAREER_ORIG_JOB_OFFERS,

    /* trialists: the caller's availability flag, as the original */
    .trialist_count_mode = 0,
};


#ifdef SWOS_SDL_BUILD
#include "world.h"
#include <stdlib.h>

static uint16_t financeOverride(const char *name, uint16_t fallback, unsigned min, unsigned max)
{
    const char *value = getenv(name);
    if (!value || !*value)
        return fallback;
    char *end;
    unsigned long parsed = strtoul(value, &end, 10);
    return end != value && !*end && parsed >= min && parsed <= max ? (uint16_t)parsed : fallback;
}

void CareerParams_ApplyModernFinances(void)
{
    _careerParams.wage_pct = 40;
    _careerParams.team_value_wage_pct = 250;
    _careerParams.running_cost_mode = 1;
    _careerParams.running_cost_pct = financeOverride("SWOS_RUNNING_COST_PERCENT", 45, 10, 200);
    /* The 2026/27 attendance formula uses the expanded economy's scale. */
    uint16_t gateDefault = World_Current() == WORLD_9697 ? 1 : 100;
    _careerParams.league_gate_mult = financeOverride("SWOS_LEAGUE_GATE_MULTIPLIER", gateDefault, 1, 1000);
    _careerParams.sponsorship_mode = 1;
    _careerParams.profit_loss_sponsorship = 1;
    for (unsigned tier = 0; tier < 4; ++tier) {
        _careerParams.sponsorship_weeks[tier] = 18 - 4 * tier;
        _careerParams.league_distribution_weeks[tier] = 9 - 2 * tier;
    }
}
#endif
