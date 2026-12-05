/* Standalone regression. Link with player_profile.c and mjson.c using -O2 -flto -fwhole-program. */
#include "player_profile.h"
#include "play_match_menu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

uint16_t _currentSeasonShowing, _gameType = GAME_TYPE_CAREER, _trainingGame;
TeamFileEx _careerTeam;
uint16_t _careerUnavailablePlayerLookupTable[40];
static int transferredIdentity;

int ModernRuntime_Enabled(void) { return 0; }
unsigned SWOS_IdentityAgeForClub(unsigned club, unsigned slot, unsigned *age, unsigned *id)
{
    *age = 25;
    *id = transferredIdentity && club == 2 && slot == 1 ? 33 : club * 32 + slot;
    return 1;
}

int ClassicNational_PlayerSource(const PlayerFile *player, unsigned *club, unsigned *slot)
{
    *club = 1;
    *slot = player->shirtNumber;
    return 1;
}

static long field(const char *save, const char *path)
{
    long value = -1;
    mjson_get_long(save, strlen(save), path, &value);
    return value;
}

static void test_appearances(void)
{
    TeamFileEx home = {.team.teamOrdinal = 1};
    TeamFileEx away = {.team.teamOrdinal = 2};
    TeamFileEx national = {.team.countryNumber = 80};
    for (unsigned slot = 0; slot < 16; ++slot) {
        strcpy((char *)home.players[slot].playerName, "HOME");
        strcpy((char *)away.players[slot].playerName, "AWAY");
    }
    strcpy((char *)national.players[0].playerName, "HOME");

    PlayerHistory_FixtureBegin(&home, &away);
    PlayerHistory_FixtureGoalColumn(0);
    for (unsigned i = 0; i < 11; ++i) {
        PlayerHistory_Participant(&home, i, 0);
        PlayerHistory_Participant(&away, i, 0);
    }
    /* A substituted starter keeps the kickoff appearance. The entering
       player's scoring event cannot award a second appearance. */
    home.players[1].cardsInjuries = 0x1f;
    PlayerHistory_PlayedSlot(0, 12, 0);
    PlayerHistory_PlayedSlot(0, 12, 1);
    PlayerHistory_FixtureEnd(1);
    PlayerHistory_FixtureEnd(1);
    PlayerHistory_FixtureBegin(&home, &away);
    PlayerHistory_Participant(&home, 15, 0);
    PlayerHistory_FixtureEnd(0);
    PlayerHistory_FixtureBegin(&national, &away);
    PlayerHistory_Participant(&national, 0, 0);
    PlayerHistory_FixtureEnd(1);

    assert(PlayerHistory_KnowsPlayer("33"));
    assert(PlayerHistory_KnowsPlayer("44"));
    assert(!PlayerHistory_KnowsPlayer("43"));
    assert(!PlayerHistory_KnowsPlayer("47"));
    char json[16384] = "{";
    struct mjson_fixedbuf out = {.ptr = json, .size = sizeof json, .len = 1};
    mjson_print_fixed_buf("\"test\":1", 8, &out);
    PlayerHistory_Write(mjson_print_fixed_buf, &out);
    mjson_print_fixed_buf("}", 1, &out);
    assert(field(json, "$.player_history.goals[0].apps") == 1);
    assert(field(json, "$.player_history.club_seasons[0].spell") == 1);
    assert(field(json, "$.player_history.club_seasons[0].apps") == 1);
    assert(field(json, "$.player_history.club_seasons[11].match_goals") == 1);
    assert(field(json, "$.player_history.goals[0].caps") == 1);
    assert(field(json, "$.player_history.goals[0].apps_by_goal_column[0]") == 1);
    assert(field(json, "$.player_history.clubs[11].apps") == 1);
    assert(field(json, "$.player_history.clubs[11].match_goals") == 1);
    assert(PlayerHistory_Load(json, strlen(json)));
    PlayerHistory_Reset();
}

int Career_CopyTeamName(uint16_t team, char name[18])
{
    snprintf(name, 18, "CLUB %u", team);
    return 1;
}

static void test_season_splits(void)
{
    TeamFileEx old = {.team.teamOrdinal = 1};
    TeamFileEx next = {.team.teamOrdinal = 2};
    TeamFileEx opponent = {.team.teamOrdinal = 3};
    strcpy((char *)old.players[1].playerName, "PLAYER");
    strcpy((char *)next.players[1].playerName, "PLAYER");
    transferredIdentity = 1;
    _currentSeasonShowing = 0;
    PlayerHistory_FixtureBegin(&old, &opponent);
    PlayerHistory_Participant(&old, 1, 2);
    PlayerHistory_FixtureEnd(1);
    PlayerHistory_ClassicMove(33, 1, 2, &old.players[1], 1);
    PlayerHistory_FixtureBegin(&next, &opponent);
    PlayerHistory_Participant(&next, 1, 1);
    PlayerHistory_FixtureEnd(1);
    _currentSeasonShowing = 1;
    PlayerHistory_FixtureBegin(&next, &opponent);
    PlayerHistory_Participant(&next, 1, 0);
    PlayerHistory_FixtureEnd(1);
    char json[4096] = "{\"test\":1";
    struct mjson_fixedbuf out = {.ptr = json, .size = sizeof json, .len = strlen(json)};
    PlayerHistory_Write(mjson_print_fixed_buf, &out);
    mjson_print_fixed_buf("}", 1, &out);
    assert(field(json, "$.player_history.club_seasons[0].match_goals") == 2);
    assert(field(json, "$.player_history.club_seasons[1].match_goals") == 1);
    assert(field(json, "$.player_history.club_seasons[0].spell") !=
           field(json, "$.player_history.club_seasons[1].spell"));
    assert(field(json, "$.player_history.club_seasons[2].season") == 2);
    assert(field(json, "$.player_history.club_seasons[2].apps") == 1);
    assert(PlayerHistory_Load(json, strlen(json)));
    PlayerHistory_Reset();
    const char legacy[] = "{\"player_history\":{\"version\":1,\"goals\":[],\"clubs\":["
        "{\"id\":\"33\",\"club\":\"0001\",\"name\":\"CLUB 1\",\"retired\":\"\",\"joined\":1,\"departed\":2,\"apps\":20,\"match_goals\":8}]}}";
    assert(PlayerHistory_Load(legacy, sizeof legacy - 1));
    assert(PlayerHistory_KnowsPlayer("33"));
    PlayerHistory_Reset();
}

int main(void)
{
    ModernRoster a = { .club_id = "club-a", .header.teamName = "ALPHA" };
    ModernRoster b = { .club_id = "club-b", .header.teamName = "BRAVO" };
    ModernRoster c = { .club_id = "club-c", .header.teamName = "CHARLIE" };
    ModernRosterPlayer player = { .id = "permanent-id", .swos.playerName = "A PLAYER" };
    player.swos.leagueGoals = 3;
    PlayerHistory_ModernMove(&player, &a, &b);
    PlayerHistory_ModernFee(player.id, b.club_id, 55000);
    PlayerHistory_ModernMove(&player, &a, &b);
    player.swos.leagueGoals = 5;
    PlayerHistory_ArchiveModern(&b, &player, 0, 0);
    _currentSeasonShowing = 1;
    player.swos.leagueGoals = 1;
    PlayerHistory_ModernMove(&player, &b, &c);
    PlayerHistory_ModernMove(&player, &c, &a);
    player.swos.leagueGoals = 7;
    PlayerHistory_ArchiveModern(&a, &player, 1, 1);

    char save[16384] = "{\"fixture\":0";
    struct mjson_fixedbuf buffer = { .ptr = save, .size = sizeof save, .len = strlen(save) };
    PlayerHistory_Write(mjson_print_fixed_buf, &buffer);
    mjson_print_fixed_buf("}", 1, &buffer);
    assert(PlayerHistory_Load(save, (int)strlen(save)));
    const char invalid[] = "{\"player_history\":{\"version\":2}}";
    assert(!PlayerHistory_Load(invalid, sizeof invalid - 1));

    char restored[sizeof save] = "{\"fixture\":0";
    buffer = (struct mjson_fixedbuf){ .ptr = restored, .size = sizeof restored, .len = strlen(restored) };
    PlayerHistory_Write(mjson_print_fixed_buf, &buffer);
    mjson_print_fixed_buf("}", 1, &buffer);
    assert(!strcmp(save, restored));
    assert(PlayerHistory_KnowsPlayer(player.id));
    assert(!PlayerHistory_KnowsPlayer("new-generated-id"));

    const char *clubs, *goals;
    int clubsLength, goalsLength;
    assert(mjson_find(save, strlen(save), "$.player_history.clubs", &clubs, &clubsLength) == MJSON_TOK_ARRAY);
    assert(mjson_find(save, strlen(save), "$.player_history.goals", &goals, &goalsLength) == MJSON_TOK_ARRAY);
    const char *expected[] = {"club-a", "club-b", "club-c", "club-a"};
    int at = 0, key, keyLength, offset, length, token;
    for (size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i) {
        at = mjson_next(clubs, clubsLength, at, &key, &keyLength, &offset, &length, &token);
        assert(at && token == MJSON_TOK_OBJECT);
        char club[37], id[37], name[23];
        assert(mjson_get_string(clubs + offset, length, "$.club", club, sizeof club) > 0);
        assert(mjson_get_string(clubs + offset, length, "$.id", id, sizeof id) > 0);
        assert(mjson_get_string(clubs + offset, length, "$.retired", name, sizeof name) >= 0);
        assert(!strcmp(club, expected[i]) && !strcmp(id, player.id));
        assert(!strcmp(name, i == 3 ? "A PLAYER" : ""));
    }
    assert(!mjson_next(clubs, clubsLength, at, &key, &keyLength, &offset, &length, &token));
    at = 0;
    long expectedGoals = 5;
    while ((at = mjson_next(goals, goalsLength, at, &key, &keyLength, &offset, &length, &token))) {
        long value;
        assert(mjson_get_long(goals + offset, length, "$.league", &value) > 0);
        assert(value == expectedGoals);
        expectedGoals += 2;
    }
    assert(expectedGoals == 9);
    assert(field(save, "$.player_history.club_seasons[0].spell") == 1);
    assert(field(save, "$.player_history.club_seasons[1].spell") == 2);
    assert(field(save, "$.player_history.club_seasons[2].season") == 2);
    assert(field(save, "$.player_history.club_seasons[3].spell") == 3);
    assert(field(save, "$.player_history.club_seasons[4].spell") == 4);
    PlayerHistory_Reset();
    /* Both classic transfer directions reset the original goal counters. */
    const unsigned classicId = 1234;
    _currentSeasonShowing = 0;
    player.swos.leagueGoals = 9;
    PlayerHistory_ClassicMove(classicId, 1, 2, &player.swos, 1);
    PlayerHistory_ClassicMove(classicId, 1, 2, &player.swos, 1);
    player.swos.leagueGoals = 4;
    PlayerHistory_ClassicMove(classicId, 2, 3, &player.swos, 1);
    strcpy(save, "{\"fixture\":0");
    buffer = (struct mjson_fixedbuf){ .ptr = save, .size = sizeof save, .len = strlen(save) };
    PlayerHistory_Write(mjson_print_fixed_buf, &buffer);
    mjson_print_fixed_buf("}", 1, &buffer);
    assert(mjson_find(save, strlen(save), "$.player_history.goals", &goals, &goalsLength) == MJSON_TOK_ARRAY);
    at = 0;
    long expectedResetGoals[] = {9, 4};
    size_t archived = 0;
    while ((at = mjson_next(goals, goalsLength, at, &key, &keyLength, &offset, &length, &token))) {
        long value, closed;
        assert(archived < 2);
        assert(mjson_get_long(goals + offset, length, "$.league", &value) > 0);
        assert(mjson_get_long(goals + offset, length, "$.closed", &closed) > 0);
        assert(value == expectedResetGoals[archived++] && closed == 1);
    }
    assert(archived == 2);
    assert(field(save, "$.player_history.club_seasons[2].spell") == 3);
    PlayerHistory_Reset();
    test_appearances();
    test_season_splits();
    puts("Fixture participation, caps, return transfers, goal resets, retirement and reload passed");
    return 0;
}
