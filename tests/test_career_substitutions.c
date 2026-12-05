#include "career_params.h"
#include "play_match_menu.h"
#include "world.h"
#include <assert.h>
#include <stdio.h>

static void check_world(const char *world, int16_t expected)
{
    assert(World_Set(world) == 0);
    for (int16_t storedLimit = 0; storedLimit <= 6; ++storedLimit)
        for (int16_t storedBench = 0; storedBench <= 6; ++storedBench) {
            int16_t limit = storedLimit, bench = storedBench;
            CareerParams_MatchSubstitutions(GAME_TYPE_CAREER, 0, &limit, &bench);
            assert(limit == expected && bench == 5);

            bench = storedBench;
            CareerParams_MatchSubstitutions(GAME_TYPE_CAREER, 0, NULL, &bench);
            assert(bench == 5);

            limit = storedLimit;
            bench = storedBench;
            CareerParams_MatchSubstitutions(GAME_TYPE_CAREER, 1, &limit, &bench);
            assert(limit == storedLimit && bench == storedBench);
            CareerParams_MatchSubstitutions(GAME_TYPE_SEASON, 0, &limit, &bench);
            assert(limit == storedLimit && bench == storedBench);
        }
    printf("%s match rules: %d changes from 5 bench players PASS\n", world, expected);
}

int main(void)
{
    check_world("9697", 3);
    check_world("2627", 5);
    return 0;
}
