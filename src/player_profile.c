#include "player_profile.h"

#ifdef SWOS_SDL_BUILD

#include "menu_dialog.h"
#include "player_face3.h"
#include "portrait_menu.h"
#include "sprites.h"
#include "menu_system.h"
#include "modern_career_runtime.h"
#include "modern_national.h"
#include "world.h"
#include "play_match_menu.h"
#include "string_utils.h"
#include "swos_identity_runtime.h"
#include "teams.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint16_t _currentSeasonShowing, _gameType;
extern uintptr_t _currentMenuPtr;
extern uint8_t *_playerPositionsStringTable[];
extern TeamFileEx _careerTeam;
extern uint16_t _careerUnavailablePlayerLookupTable[];

typedef struct ClubSpell {
    char player[MODERN_ID_LEN], club[MODERN_ID_LEN];
    char clubName[18], retiredName[23];
    unsigned joined, departed, fee, apps, matchGoals, statsKnown;
    size_t previous;
} ClubSpell;

typedef struct SeasonGoals {
    char player[MODERN_ID_LEN], club[MODERN_ID_LEN];
    unsigned season;
    unsigned goals[4];
    unsigned closed, apps, caps, appsByColumn[4];
    unsigned spell, matchGoals;
    size_t previous;
} SeasonGoals;

static ClubSpell *spells;
static SeasonGoals *seasons;
static size_t spellCount, spellCapacity, seasonCount, seasonCapacity;
static size_t *spellBuckets, *seasonBuckets;
static size_t bucketCount;
static int historyError;

static void *reserve(void *records, size_t count, size_t *capacity, size_t size)
{
    if (count < *capacity)
        return records;
    size_t next = *capacity ? *capacity * 2 : 64;
    void *grown = realloc(records, next * size);
    if (grown)
        *capacity = next;
    return grown;
}

void PlayerHistory_Reset(void)
{
    free(spells);
    free(seasons);
    free(spellBuckets);
    free(seasonBuckets);
    spellBuckets = seasonBuckets = NULL;
    bucketCount = 0;
    spells = NULL;
    seasons = NULL;
    spellCount = spellCapacity = seasonCount = seasonCapacity = 0;
    historyError = 0;
}

static size_t spell_bucket(const char *id)
{
    uint32_t hash = UINT32_C(2166136261);
    for (const unsigned char *c = (const unsigned char *)id; *c; ++c)
        hash = (hash ^ *c) * UINT32_C(16777619);
    return hash & (bucketCount - 1);
}

static void link_spell(size_t index)
{
    ClubSpell *spell = &spells[index];
    size_t bucket = spell_bucket(spell->player);
    spell->previous = spellBuckets[bucket];
    spellBuckets[bucket] = index + 1;
}

static void link_season(size_t index)
{
    SeasonGoals *record = &seasons[index];
    size_t bucket = spell_bucket(record->player);
    record->previous = seasonBuckets[bucket];
    seasonBuckets[bucket] = index + 1;
}

static size_t first_season(const char *id)
{
    return bucketCount ? seasonBuckets[spell_bucket(id)] : 0;
}

static int index_spells(void)
{
    if (bucketCount > spellCount)
        return 1;
    size_t count = bucketCount ? bucketCount * 2 : 128;
    while (count <= spellCount)
        count *= 2;
    size_t *buckets = calloc(count, sizeof *buckets);
    size_t *goalBuckets = calloc(count, sizeof *goalBuckets);
    if (!buckets || !goalBuckets) {
        free(buckets);
        free(goalBuckets);
        return 0;
    }
    free(spellBuckets);
    free(seasonBuckets);
    seasonBuckets = goalBuckets;
    spellBuckets = buckets;
    bucketCount = count;
    for (size_t i = 0; i < spellCount; ++i)
        link_spell(i);
    for (size_t i = 0; i < seasonCount; ++i)
        link_season(i);
    return 1;
}

static ClubSpell *last_spell(const char *id)
{
    if (!bucketCount)
        return NULL;
    for (size_t i = spellBuckets[spell_bucket(id)]; i; i = spells[i - 1].previous)
        if (!strcmp(id, spells[i - 1].player))
            return &spells[i - 1];
    return NULL;
}

int PlayerHistory_KnowsPlayer(const char *id)
{
    return last_spell(id) != NULL;
}

static ClubSpell *register_club(const char *id, const char *club, const char *name,
                               unsigned season)
{
    ClubSpell *current = last_spell(id);
    if (current && !current->departed && !strcmp(club, current->club))
        return current;
    if (!index_spells()) {
        historyError = 1;
        return NULL;
    }
    ClubSpell *grown = reserve(spells, spellCount, &spellCapacity, sizeof *spells);
    if (!grown) {
        historyError = 1;
        return NULL;
    }
    spells = grown;
    current = last_spell(id);
    if (current && !current->departed)
        current->departed = season + 1;
    ClubSpell *spell = &spells[spellCount++];
    *spell = (ClubSpell){ .joined = season + 1 };
    snprintf(spell->player, sizeof spell->player, "%s", id);
    snprintf(spell->club, sizeof spell->club, "%s", club);
    snprintf(spell->clubName, sizeof spell->clubName, "%.17s", name);
    link_spell(spellCount - 1);
    return spell;
}

static SeasonGoals *club_season(const ClubSpell *spell, unsigned season);

static int move(const char *id, const char *from, const char *fromName,
                 const char *to, const char *toName)
{
    /* A repeated delivery of the same move sees the destination already open. */
    const ClubSpell *last = last_spell(id);
    if (last && !last->departed && !strcmp(last->club, to))
        return 0;
    ClubSpell *spell = register_club(id, from, fromName, _currentSeasonShowing);
    if (spell) {
        club_season(spell, _currentSeasonShowing);
        spell->departed = _currentSeasonShowing + 1u;
    }
    ClubSpell *destination = register_club(id, to, toName, _currentSeasonShowing);
    if (destination) {
        destination->statsKnown = 1;
        club_season(destination, _currentSeasonShowing);
    }
    return 1;
}

static SeasonGoals *season_record(const char *id, const char *club, unsigned season, int create,
                                  unsigned spell)
{
    for (size_t i = first_season(id); i; i = seasons[i - 1].previous) {
        SeasonGoals *record = &seasons[i - 1];
        if (record->spell == spell && !record->closed &&
            record->season == season + 1 && !strcmp(record->player, id))
            return record;
    }
    if (!create)
        return NULL;
    SeasonGoals *grown = reserve(seasons, seasonCount, &seasonCapacity, sizeof *seasons);
    if (!grown) {
        historyError = 1;
        return NULL;
    }
    seasons = grown;
    if (!index_spells()) {
        historyError = 1;
        return NULL;
    }
    SeasonGoals *record = &seasons[seasonCount++];
    *record = (SeasonGoals){ .season = season + 1, .spell = spell };
    snprintf(record->player, sizeof record->player, "%s", id);
    snprintf(record->club, sizeof record->club, "%s", club);
    link_season(seasonCount - 1);
    return record;
}

static void archive(const char *id, const char *club, unsigned season,
                    const PlayerFile *player, int closed)
{
    const uint8_t *goals = player->goalStats;
    const unsigned anyGoals = goals[0] | goals[1] | goals[2] | goals[3];
    if (!closed && !anyGoals)
        return;
    SeasonGoals *record = season_record(id, club, season, anyGoals, 0);
    if (!record)
        return;
    if (closed) {
        record->closed = 1;
        snprintf(record->club, sizeof record->club, "%s", club);
    }
    for (unsigned i = 0; i < 4; ++i)
        if (goals[i] > record->goals[i])
            record->goals[i] = goals[i];
}

static SeasonGoals *club_season(const ClubSpell *spell, unsigned season)
{
    if (!spell)
        return NULL;
    return season_record(spell->player, spell->club, season, 1,
                         (unsigned)(spell - spells) + 1);
}

extern int Career_CopyTeamName(uint16_t teamId, char name[18]);

static void classic_keys(unsigned id, unsigned club, char *idText, char *clubText)
{
    snprintf(idText, MODERN_ID_LEN, "%u", id);
    snprintf(clubText, MODERN_ID_LEN, "%04X", club);
}

void PlayerHistory_ClassicMoveNamed(unsigned id, unsigned from, const char *fromName,
                                   unsigned to, const char *toName, const PlayerFile *player,
                                   int resetsGoals)
{
    if (!id || from == to || (from >> 8) >= 80 || (to >> 8) >= 80)
        return;
    char key[MODERN_ID_LEN], oldClub[MODERN_ID_LEN], newClub[MODERN_ID_LEN];
    classic_keys(id, from, key, oldClub);
    classic_keys(id, to, key, newClub);
    if (move(key, oldClub, fromName, newClub, toName))
        archive(key, oldClub, _currentSeasonShowing, player, resetsGoals);
}

void PlayerHistory_ClassicMove(unsigned id, unsigned from, unsigned to, const PlayerFile *player,
                               int resetsGoals)
{
    if (!id || from == to || (from >> 8) >= 80 || (to >> 8) >= 80)
        return;
    char oldName[18] = "", newName[18] = "";
    Career_CopyTeamName(from, oldName);
    Career_CopyTeamName(to, newName);
    PlayerHistory_ClassicMoveNamed(id, from, oldName, to, newName, player, resetsGoals);
}

void PlayerHistory_ModernFee(const char *player, const char *club, unsigned fee)
{
    ClubSpell *spell = last_spell(player);
    if (spell && !spell->departed && !strcmp(spell->club, club))
        spell->fee = fee;
}

void PlayerHistory_ModernMove(const ModernRosterPlayer *player, const ModernRoster *from,
                              const ModernRoster *to)
{
    move(player->id, from->club_id, (const char *)from->header.teamName,
         to->club_id, (const char *)to->header.teamName);
    archive(player->id, from->club_id, _currentSeasonShowing, &player->swos, 0);
}

void PlayerHistory_ArchiveClassic(const TeamFileEx *team, unsigned slot)
{
    unsigned club = (team->team.countryNumber << 8) | team->team.teamOrdinal;
    unsigned age, id;
    if (World_Current() != WORLD_9697 || club >> 8 >= 80 ||
        !SWOS_IdentityAgeForClub(club, slot, &age, &id) || !id)
        return;
    const PlayerFile *player = (const PlayerFile *)((const uint8_t *)team + sizeof(TeamFile)) + slot;
    if (!player->playerName[0] || (uint8_t)player->playerName[0] == 255)
        return;
    char key[MODERN_ID_LEN], clubKey[MODERN_ID_LEN];
    classic_keys(id, club, key, clubKey);
    archive(key, clubKey, _currentSeasonShowing, player, 0);
    ClubSpell *spell = register_club(key, clubKey, (const char *)team->team.teamName,
                                    _currentSeasonShowing);
    club_season(spell, _currentSeasonShowing);
}

void PlayerHistory_RetireClassic(unsigned id, unsigned club, const PlayerFile *player)
{
    if (!id || club >> 8 >= 80)
        return;
    char key[MODERN_ID_LEN], clubKey[MODERN_ID_LEN], name[18] = "";
    classic_keys(id, club, key, clubKey);
    Career_CopyTeamName(club, name);
    ClubSpell *spell = register_club(key, clubKey, name, _currentSeasonShowing);
    if (spell) {
        spell->departed = _currentSeasonShowing + 1u;
        snprintf(spell->retiredName, sizeof spell->retiredName, "%.22s",
                 (const char *)player->playerName);
    }
}

void PlayerHistory_ArchiveModern(const ModernRoster *club, const ModernRosterPlayer *player,
                                 unsigned season, int retired)
{
    archive(player->id, club->club_id, season, &player->swos, 0);
    ClubSpell *spell = register_club(player->id, club->club_id,
                                    (const char *)club->header.teamName, season);
    club_season(spell, season);
    if (retired) {
        if (spell) {
            spell->departed = season + 1;
            snprintf(spell->retiredName, sizeof spell->retiredName, "%.22s",
                     (const char *)player->swos.playerName);
        }
    }
}

int PlayerHistory_Healthy(void) { return !historyError; }

void PlayerHistory_Write(mjson_print_fn_t emit, void *context)
{
    mjson_printf(emit, context, ",\n%Q:{%Q:1,%Q:[", "player_history", "version", "clubs");
    for (size_t i = 0; i < spellCount; ++i) {
        const ClubSpell *s = &spells[i];
        mjson_printf(emit, context, "%s{%Q:%Q,%Q:%Q,%Q:%Q,%Q:%Q,%Q:%u,%Q:%u,%Q:%u",
                     i ? "," : "", "id", s->player, "club", s->club, "name",
                     s->clubName, "retired", s->retiredName, "joined", s->joined,
                     "departed", s->departed, "fee", s->fee);
        if (s->statsKnown || s->apps)
            mjson_printf(emit, context, ",%Q:%u,%Q:%u", "apps", s->apps, "match_goals", s->matchGoals);
        mjson_printf(emit, context, "}");
    }
    mjson_printf(emit, context, "],%Q:[", "goals");
    const char *comma = "";
    for (size_t i = 0; i < seasonCount; ++i) {
        const SeasonGoals *s = &seasons[i];
        if (s->spell)
            continue;
        mjson_printf(emit, context, "%s{%Q:%Q,%Q:%Q,%Q:%u,%Q:%u,%Q:%u,%Q:%u,%Q:%u,%Q:%u",
                     comma, "id", s->player, "club", s->club, "season", s->season,
                     "league", s->goals[0], "cup", s->goals[1], "league_cup", s->goals[2],
                     "continental", s->goals[3], "closed", s->closed);
        comma = ",";
        if (s->apps || s->caps)
            mjson_printf(emit, context, ",%Q:%u,%Q:%u", "apps", s->apps, "caps", s->caps);
        if (s->appsByColumn[0] || s->appsByColumn[1] || s->appsByColumn[2] || s->appsByColumn[3])
            mjson_printf(emit, context, ",%Q:[%u,%u,%u,%u]", "apps_by_goal_column",
                         s->appsByColumn[0], s->appsByColumn[1], s->appsByColumn[2], s->appsByColumn[3]);
        mjson_printf(emit, context, "}");
    }
    mjson_printf(emit, context, "]");
    comma = "";
    for (size_t i = 0; i < seasonCount; ++i) {
        const SeasonGoals *s = &seasons[i];
        if (!s->spell)
            continue;
        if (!*comma)
            mjson_printf(emit, context, ",%Q:[", "club_seasons");
        mjson_printf(emit, context, "%s{%Q:%u,%Q:%u,%Q:%u,%Q:%u}", comma,
                     "spell", s->spell, "season", s->season, "apps", s->apps,
                     "match_goals", s->matchGoals);
        comma = ",";
    }
    mjson_printf(emit, context, "%s}", *comma ? "]" : "");
}

static int number(const char *json, int len, const char *path, unsigned *value)
{
    long n;
    if (mjson_get_long(json, len, path, &n) <= 0 || n < 0 || (unsigned long)n > UINT32_MAX)
        return 0;
    *value = (unsigned)n;
    return 1;
}

static int load_record(const char *item, int size, int goals)
{
    if (goals == 2) {
        SeasonGoals record = {0};
        if (!number(item, size, "$.spell", &record.spell) || !record.spell ||
            record.spell > spellCount || !number(item, size, "$.season", &record.season) ||
            !number(item, size, "$.apps", &record.apps) ||
            !number(item, size, "$.match_goals", &record.matchGoals))
            return 0;
        const ClubSpell *spell = &spells[record.spell - 1];
        if (record.season < spell->joined || (spell->departed && record.season > spell->departed))
            return 0;
        strcpy(record.player, spell->player);
        strcpy(record.club, spell->club);
        SeasonGoals *grown = reserve(seasons, seasonCount, &seasonCapacity, sizeof *seasons);
        if (!grown)
            return 0;
        seasons = grown;
        seasons[seasonCount++] = record;
        return 1;
    }
    char id[MODERN_ID_LEN], club[MODERN_ID_LEN];
    if (mjson_get_string(item, size, "$.id", id, sizeof id) <= 0 ||
        mjson_get_string(item, size, "$.club", club, sizeof club) <= 0)
        return 0;
    if (goals) {
        SeasonGoals record = {0};
        if (!number(item, size, "$.season", &record.season) || !record.season ||
            !number(item, size, "$.league", &record.goals[0]) ||
            !number(item, size, "$.cup", &record.goals[1]) ||
            !number(item, size, "$.league_cup", &record.goals[2]) ||
            !number(item, size, "$.continental", &record.goals[3]))
            return 0;
        SeasonGoals *grown = reserve(seasons, seasonCount, &seasonCapacity, sizeof *seasons);
        if (!grown)
            return 0;
        seasons = grown;
        const char *closedToken;
        int closedLength;
        if (mjson_find(item, size, "$.closed", &closedToken, &closedLength) != MJSON_TOK_INVALID &&
            (!number(item, size, "$.closed", &record.closed) || record.closed > 1))
            return 0;
        number(item, size, "$.apps", &record.apps);
        number(item, size, "$.caps", &record.caps);
        for (unsigned i = 0; i < 4; ++i) {
            char path[32];
            snprintf(path, sizeof path, "$.apps_by_goal_column[%u]", i);
            number(item, size, path, &record.appsByColumn[i]);
        }
        strcpy(record.player, id);
        strcpy(record.club, club);
        seasons[seasonCount++] = record;
    } else {
        ClubSpell record = {0};
        if (mjson_get_string(item, size, "$.name", record.clubName, sizeof record.clubName) < 0 ||
            mjson_get_string(item, size, "$.retired", record.retiredName, sizeof record.retiredName) < 0 ||
            !number(item, size, "$.joined", &record.joined) || !record.joined ||
            !number(item, size, "$.departed", &record.departed) ||
            (record.departed && record.departed < record.joined))
            return 0;
        const char *feeToken;
        int feeLength;
        if (mjson_find(item, size, "$.fee", &feeToken, &feeLength) != MJSON_TOK_INVALID &&
            !number(item, size, "$.fee", &record.fee))
            return 0;
        ClubSpell *grown = reserve(spells, spellCount, &spellCapacity, sizeof *spells);
        if (!grown)
            return 0;
        spells = grown;
        record.statsKnown = number(item, size, "$.apps", &record.apps);
        number(item, size, "$.match_goals", &record.matchGoals);
        strcpy(record.player, id);
        strcpy(record.club, club);
        spells[spellCount++] = record;
    }
    return 1;
}

typedef struct HistoryReader {
    int depth, start, goals, invalid;
} HistoryReader;

static int read_history(int token, const char *json, int offset, int length, void *context)
{
    HistoryReader *reader = context;
    if (reader->depth == 1) {
        if (token == '{')
            reader->start = offset;
        else if (token != ',' && token != ']')
            return reader->invalid = 1;
    }
    if (token == '{' || token == '[')
        ++reader->depth;
    if (token == '}' || token == ']') {
        --reader->depth;
        if (reader->depth == 1 &&
            !load_record(json + reader->start, offset + length - reader->start, reader->goals))
            return reader->invalid = 1;
    }
    return 0;
}

static int load_records(const char *json, int length, const char *path, int goals)
{
    const char *array;
    int len;
    int token = mjson_find(json, length, path, &array, &len);
    if (token != MJSON_TOK_ARRAY)
        return goals == 2 && token == MJSON_TOK_INVALID;
    HistoryReader reader = { .goals = goals };
    return mjson(array, len, read_history, &reader) == len && !reader.invalid;
}

int PlayerHistory_Load(const char *json, int length)
{
    const char *object;
    int size;
    int token = mjson_find(json, length, "$.player_history", &object, &size);
    if (token == MJSON_TOK_INVALID) {
        PlayerHistory_Reset();
        return 1;
    }
    unsigned version;
    if (token != MJSON_TOK_OBJECT || !number(object, size, "$.version", &version) || version != 1)
        return 0;

    ClubSpell *oldSpells = spells;
    SeasonGoals *oldSeasons = seasons;
    size_t oldSpellCount = spellCount, oldSpellCapacity = spellCapacity;
    size_t oldSeasonCount = seasonCount, oldSeasonCapacity = seasonCapacity;
    int oldError = historyError;
    size_t *oldBuckets = spellBuckets, *oldSeasonBuckets = seasonBuckets;
    size_t oldBucketCount = bucketCount;
    spellBuckets = seasonBuckets = NULL;
    bucketCount = 0;
    spells = NULL;
    seasons = NULL;
    spellCount = spellCapacity = seasonCount = seasonCapacity = 0;
    historyError = 0;
    if (load_records(object, size, "$.clubs", 0) && load_records(object, size, "$.goals", 1) &&
        load_records(object, size, "$.club_seasons", 2) && index_spells()) {
        free(oldBuckets);
        free(oldSeasonBuckets);
        free(oldSpells);
        free(oldSeasons);
        return 1;
    }
    PlayerHistory_Reset();
    spells = oldSpells;
    seasons = oldSeasons;
    spellCount = oldSpellCount;
    spellCapacity = oldSpellCapacity;
    seasonCount = oldSeasonCount;
    seasonCapacity = oldSeasonCapacity;
    historyError = oldError;
    spellBuckets = oldBuckets;
    seasonBuckets = oldSeasonBuckets;
    bucketCount = oldBucketCount;
    return 0;
}

/* Physical line-up slots are stable for the life of a fixture. Store
 * participation by slot until the competition commits the result. */
static struct {
    const TeamFileEx *team;
    uint32_t played;
    unsigned goals[32];
} fixture[2];
static int fixtureActive;
static unsigned fixtureGoalColumn;

void PlayerHistory_FixtureBegin(const TeamFileEx *home, const TeamFileEx *away)
{
    fixtureGoalColumn = 4;
    memset(fixture, 0, sizeof fixture);
    extern uint16_t _trainingGame;
    fixtureActive = _gameType == GAME_TYPE_CAREER && !_trainingGame;
    fixture[0].team = home;
    fixture[1].team = away;
}

void PlayerHistory_FixtureGoalColumn(unsigned column)
{
    fixtureGoalColumn = column;
}

void PlayerHistory_Participant(const TeamFileEx *team, unsigned slot, unsigned goals)
{
    if (!fixtureActive || slot >= 32)
        return;
    for (unsigned side = 0; side < 2; ++side)
        if (fixture[side].team == team) {
            fixture[side].played |= UINT32_C(1) << slot;
            fixture[side].goals[slot] += goals;
            return;
        }
}

void PlayerHistory_PlayedSlot(unsigned side, unsigned slot, unsigned goals)
{
    PlayerHistory_Participant(fixture[side].team, slot, goals);
}

static int fixture_identity(const TeamFileEx *team, unsigned slot, int national,
                            char id[MODERN_ID_LEN], char club[MODERN_ID_LEN])
{
    unsigned teamId = (team->team.countryNumber << 8) | team->team.teamOrdinal;
    if (ModernRuntime_Enabled()) {
        ModernWorld *world = ModernWorld_Active();
        if (national)
            return ModernNational_PlayerIdentity(world, team, slot, id) != 0;
        const ModernRoster *roster = ModernRuntime_Roster(world, teamId >> 8, teamId & 255);
        if (!roster || (!ModernRuntime_PlayerUUID(team, slot, id) &&
                        !ModernRuntime_PlayerIdentity(world, team, slot, id)))
            return 0;
        strcpy(club, roster->club_id);
        return 1;
    }
    if (national) {
        extern int ClassicNational_PlayerSource(const PlayerFile *, unsigned *, unsigned *);
        if (team == &_careerTeam && slot < 20) {
            teamId = _careerUnavailablePlayerLookupTable[slot * 2];
            slot = _careerUnavailablePlayerLookupTable[slot * 2 + 1];
        } else if (!ClassicNational_PlayerSource(&team->players[slot], &teamId, &slot)) {
            return 0;
        }
    }
    unsigned age, identity;
    if (teamId >> 8 >= 80 || !SWOS_IdentityAgeForClub(teamId, slot, &age, &identity) || !identity)
        return 0;
    classic_keys(identity, teamId, id, club);
    return 1;
}

void PlayerHistory_FixtureEnd(int played)
{
    if (!fixtureActive)
        return;
    fixtureActive = 0;
    if (!played)
        return;
    char seen[64][MODERN_ID_LEN];
    unsigned count = 0;
    for (unsigned side = 0; side < 2; ++side) {
        const TeamFileEx *team = fixture[side].team;
        const int national = team->team.countryNumber >= 80 && team->team.countryNumber <= 85;
        uint32_t slots = fixture[side].played;
        while (slots) {
            unsigned slot = __builtin_ctz(slots);
            slots &= slots - 1;
            const PlayerFile *player = (const PlayerFile *)((const uint8_t *)team + sizeof(TeamFile)) + slot;
            if (!player->playerName[0] || (uint8_t)player->playerName[0] == 255)
                continue;
            char id[MODERN_ID_LEN], club[MODERN_ID_LEN] = "-";
            if (!fixture_identity(team, slot, national, id, club))
                continue;
            unsigned i = 0;
            while (i < count && strcmp(seen[i], id))
                ++i;
            if (i < count)
                continue;
            strcpy(seen[count++], id);
            if (!national) {
                ClubSpell *spell = register_club(id, club, (const char *)team->team.teamName,
                                                 _currentSeasonShowing);
                if (!spell)
                    continue;
                spell->statsKnown = 1;
                ++spell->apps;
                spell->matchGoals += fixture[side].goals[slot];
                SeasonGoals *detail = club_season(spell, _currentSeasonShowing);
                if (detail) {
                    ++detail->apps;
                    detail->matchGoals += fixture[side].goals[slot];
                }
            }
            SeasonGoals *record = season_record(id, club, _currentSeasonShowing, 1, 0);
            if (record) {
                record->apps += !national;
                record->caps += national;
                if (!national && fixtureGoalColumn < 4)
                    ++record->appsByColumn[fixtureGoalColumn];
            }
        }
    }
}

typedef struct PortraitTarget {
    const TeamFileEx *team;
    unsigned slot, row;
    const ModernRoster *roster;
} PortraitTarget;

static PortraitTarget targets[PLAYER_PROFILE_HEADS];
static unsigned targetCount;
static const TeamFileEx *rowTeam;
static unsigned rowSlot, faceEntry, ownerEntry;
static const ModernRoster *rowRoster;
static unsigned worldSquadDepth;

extern uint8_t _currentMenu[];
extern volatile uint16_t _shortFire, _fire;
extern uint8_t _pl1Fire;
extern int16_t _menuControlsDirection, _menuControlsDirection2;

void PlayerProfile_WorldSquad(int enter)
{
    if (enter)
        ++worldSquadDepth;
    else
        --worldSquadDepth;
}

int PlayerProfile_Menu(const Menu *menu)
{
    extern void SquadInit(void), ViewSquadInit(void), SelectNationalTeamInit(void);
    extern void BuyOtherPlayersInit(void);
    return _gameType == GAME_TYPE_CAREER &&
        (menu->onInit == SquadInit || menu->onInit == SelectNationalTeamInit ||
         menu->onInit == BuyOtherPlayersInit ||
         (worldSquadDepth && menu->onInit == ViewSquadInit));
}

unsigned PlayerProfile_CycleReserve(unsigned current, unsigned count, int direction)
{
    if (!count)
        return 0;
    return (current + (direction < 0 ? count - 1 : 1)) % count;
}

static unsigned head_base(void)
{
    return ((const Menu *)_currentMenu)->numEntries - PLAYER_PROFILE_HEADS;
}

static int show_profile(const PortraitTarget *target);
static void select_head(MenuEntry *entry);

int PlayerProfile_IsHead(const MenuEntry *entry)
{
    return entry->onSelect == select_head;
}

int PlayerProfile_HeadForRow(unsigned row)
{
    if (PlayerProfile_Menu((const Menu *)_currentMenu))
        for (unsigned i = 0; i < targetCount; ++i)
            if (targets[i].row == row)
                return head_base() + i;
    return -1;
}

static void select_head(MenuEntry *entry)
{
    unsigned index = entry->ordinal - head_base();
    if (index >= targetCount)
        return;
    PortraitTarget target = targets[index];
    show_profile(&target);
    _shortFire = _fire = _pl1Fire = 0;
    _menuControlsDirection = _menuControlsDirection2 = -1;
}

void PlayerProfile_BeginDraw(void)
{
    targetCount = 0;
    rowTeam = NULL;
    rowRoster = NULL;
    if (!PlayerProfile_Menu((const Menu *)_currentMenu))
        return;
    for (unsigned i = 0; i < PLAYER_PROFILE_HEADS; ++i)
        CalcMenuEntryAddress(head_base() + i)->isInvisible = 1;
}

void PlayerProfile_Row(const TeamFileEx *team, unsigned slot, const MenuEntry *sprite,
                       const MenuEntry *row)
{
    rowRoster = NULL;
    rowTeam = team;
    rowSlot = slot;
    faceEntry = sprite ? sprite->ordinal : 0;
    ownerEntry = row ? row->ordinal : 0;
}

void PlayerProfile_RosterRow(const ModernRoster *roster, unsigned slot, const MenuEntry *sprite,
                             const MenuEntry *row)
{
    PlayerProfile_Row(NULL, slot, sprite, row);
    rowRoster = roster;
}

void PlayerProfile_Face(unsigned entry, unsigned icon, int x, int y, int width, int height)
{
    if ((!rowTeam && !rowRoster) || entry != faceEntry ||
        !PlayerProfile_Menu((const Menu *)_currentMenu))
        return;
    const PlayerFile *player = rowRoster ? &rowRoster->players[rowSlot].swos : (const PlayerFile *)
        ((const uint8_t *)rowTeam + sizeof(TeamFile) + rowSlot * sizeof(PlayerFile));
    if (!player->playerName[0] || (uint8_t)player->playerName[0] == 255)
        return;
    unsigned face = (player->positionAndFace & PF_FACE_MASK) >> 3;
    const unsigned normal = Face_MenuIcon(face);
    if (icon != normal && icon != 0x99 + face) {
        /* Keep the card, injury or form icon and put the head beside it. */
        x -= 9;
        width = height = 8;
        DrawSprite16Pixels(normal, x, y);
    }
    unsigned index = 0;
    while (index < targetCount && targets[index].row != ownerEntry)
        ++index;
    if (index == PLAYER_PROFILE_HEADS)
        return;
    if (index == targetCount)
        ++targetCount;
    targets[index] = (PortraitTarget){rowTeam, rowSlot, ownerEntry, rowRoster};
    MenuEntry *head = CalcMenuEntryAddress(head_base() + index);
    MenuEntry *row = CalcMenuEntryAddress(ownerEntry);
    const int left = row->leftEntry == (int)(head_base() + index) ? head->leftEntry : row->leftEntry;
#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget) {
        /* Use the row's height for touch without extending toward the shirt number. */
        y = row->y + 1;
        height = row->dwHeight > 2 ? row->dwHeight - 2 : row->dwHeight;
        --x;
        width += 2;
    }
#endif
    /* A partial row redraw also rebuilds the hitbox. Keep its graph
     * edges until the next whole-menu pass can link all visible heads. */
    const int up = head->upEntry, down = head->downEntry;
    *head = (MenuEntry){
        .ordinal = head_base() + index, .x = x, .y = y, .dwWidth = width, .dwHeight = height,
        .onSelect = select_head, .controlMask = 0x20,
        .leftEntry = left,
        .rightEntry = ownerEntry, .upEntry = up, .downEntry = down,
        .directionLeft = -1, .directionRight = -1, .directionUp = -1, .directionDown = -1
    };
    row->leftEntry = head->ordinal;
#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget)
        PortraitOverrides_RecordHitbox(head);
#endif
}

void PlayerProfile_FinishDraw(void)
{
    const unsigned base = head_base();
    for (unsigned i = 0; i < targetCount; ++i) {
        MenuEntry *head = CalcMenuEntryAddress(base + i);
        int above = -1, below = -1;
        for (unsigned j = 0; j < targetCount; ++j) {
            const MenuEntry *other = CalcMenuEntryAddress(base + j);
            if (other->y < head->y &&
                (above < 0 || other->y > CalcMenuEntryAddress(above)->y))
                above = base + j;
            if (other->y > head->y &&
                (below < 0 || other->y < CalcMenuEntryAddress(below)->y))
                below = base + j;
        }
        head->upEntry = above;
        head->downEntry = below;
    }
}

/* Legacy goal rows can be assigned to a spell only when the season is
 * unambiguous, or when the old transfer explicitly closed that goal row. */
static unsigned legacy_spell_goals(const ClubSpell *spell, unsigned *total)
{
    unsigned found = 0;
    for (size_t i = first_season(spell->player); i; i = seasons[i - 1].previous) {
        const SeasonGoals *record = &seasons[i - 1];
        if (record->spell || record->apps || strcmp(record->player, spell->player) ||
            strcmp(record->club, spell->club) || record->season < spell->joined ||
            (spell->departed && record->season > spell->departed))
            continue;
        unsigned sameClub = 0, overlap = 0;
        for (size_t j = spellBuckets[spell_bucket(spell->player)]; j; j = spells[j - 1].previous) {
            const ClubSpell *other = &spells[j - 1];
            if (strcmp(other->player, spell->player) || other->joined > record->season ||
                (other->departed && other->departed < record->season))
                continue;
            ++overlap;
            sameClub += !strcmp(other->club, spell->club);
        }
        if (sameClub != 1 || (!record->closed && overlap != 1))
            continue;
        unsigned goals = record->goals[0] + record->goals[1] + record->goals[2] + record->goals[3];
        *total += goals;
        found |= goals;
    }
    return found;
}

typedef struct CareerProfileRow {
    size_t spell;
    unsigned start, end, apps, goals;
} CareerProfileRow;

static int add_profile_row(CareerProfileRow **rows, size_t *count, size_t *capacity,
                           size_t spell, unsigned start, unsigned end, unsigned apps, unsigned goals)
{
    CareerProfileRow *grown = reserve(*rows, *count, capacity, sizeof **rows);
    if (!grown)
        return 0;
    *rows = grown;
    grown[(*count)++] = (CareerProfileRow){spell, start, end, apps, goals};
    return 1;
}

static unsigned current_recorded_goals(const char *id, unsigned now, const PlayerFile *player)
{
    unsigned goals = 0, live[4];
    for (unsigned i = 0; i < 4; ++i)
        live[i] = player->goalStats[i];
    for (size_t link = first_season(id); link; link = seasons[link - 1].previous) {
        const SeasonGoals *record = &seasons[link - 1];
        if (record->spell || record->season != now || strcmp(record->player, id))
            continue;
        for (unsigned i = 0; i < 4; ++i) {
            if (record->closed)
                goals += record->goals[i];
            else if (record->goals[i] > live[i])
                live[i] = record->goals[i];
        }
    }
    for (unsigned i = 0; i < 4; ++i)
        goals += live[i];
    return goals;
}

static int compare_profile_rows(const void *left, const void *right)
{
    const CareerProfileRow *a = left, *b = right;
    if (a->end != b->end)
        return a->end > b->end ? -1 : 1;
    if (a->spell != b->spell)
        return a->spell > b->spell ? -1 : 1;
    return (b->start > a->start) - (b->start < a->start);
}

static int show_profile(const PortraitTarget *target)
{
    const TeamFileEx *team = target->team;
    unsigned slot = target->slot;
    const ModernRoster *direct = target->roster;
    const TeamFile *header = direct ? &direct->header : &team->team;
    const PlayerFile *live = direct ? &direct->players[slot].swos :
        (const PlayerFile *)((const uint8_t *)team + sizeof(TeamFile)) + slot;
    PlayerFile player = *live;
    char id[MODERN_ID_LEN], club[MODERN_ID_LEN], clubName[18];
    unsigned age = 0;
    unsigned teamId = (header->countryNumber << 8) | header->teamOrdinal;
    snprintf(clubName, sizeof clubName, "%.17s", (const char *)header->teamName);
    if (direct) {
        strcpy(id, direct->players[slot].id);
        strcpy(club, direct->club_id);
        age = direct->players[slot].age;
    } else if (ModernRuntime_Enabled()) {
        ModernWorld *world = ModernWorld_Active();
        const int national = team->team.countryNumber >= 80 && team->team.countryNumber <= 85;
        const ModernRoster *roster = NULL;
        if (national)
            age = ModernNational_PlayerSource(world, team, slot, id, &roster);
        else {
            roster = ModernRuntime_Roster(world, team->team.countryNumber, team->team.teamOrdinal);
            age = ModernRuntime_PlayerIdentity(world, team, slot, id);
        }
        if (!age || !roster)
            return 0;
        if (national)
            for (size_t i = 0; i < roster->count; ++i)
                if (!strcmp(id, roster->players[i].id)) {
                    player = roster->players[i].swos;
                    break;
                }
        strcpy(club, roster->club_id);
        snprintf(clubName, sizeof clubName, "%.17s", (const char *)roster->header.teamName);
    } else {
        unsigned identity;
        if (teamId >> 8 >= 80 && teamId >> 8 <= 85) {
            extern int ClassicNational_PlayerSource(const PlayerFile *, unsigned *, unsigned *);
            if (team == &_careerTeam && slot < 20) {
                teamId = _careerUnavailablePlayerLookupTable[slot * 2];
                slot = _careerUnavailablePlayerLookupTable[slot * 2 + 1];
            } else if (!ClassicNational_PlayerSource(&player, &teamId, &slot)) {
                return 0;
            }
            Career_CopyTeamName(teamId, clubName);
        }
        if (teamId >> 8 >= 80 || !SWOS_IdentityAgeForClub(teamId, slot, &age, &identity) || !identity)
            return 0;
        classic_keys(identity, teamId, id, club);
    }
    if (!player.playerName[0] || (uint8_t)player.playerName[0] == 255)
        return 0;
    ClubSpell *active = register_club(id, club, clubName, _currentSeasonShowing);
    club_season(active, _currentSeasonShowing);
    const unsigned ratings[] = {
        player.passing & 7, ((uint8_t)player.velocityHeading >> 4) & 7,
        player.velocityHeading & 7, ((uint8_t)player.tacklingControl >> 4) & 7,
        player.tacklingControl & 7, ((uint8_t)player.speedFinishing >> 4) & 7,
        player.speedFinishing & 7
    };
    unsigned total = 0, current = 0;
    for (unsigned i = 0; i < 7; ++i)
        total += ratings[i];
    char ageText[12] = "-", totalText[12] = "-";
    if (age)
        snprintf(ageText, sizeof ageText, "%u", age);
    if (player.positionAndFace & PF_POSITION_MASK)
        snprintf(totalText, sizeof totalText, "%u", total);
    uint8_t value[32] = {0x9c}; /* SWOS menu font's pound glyph */
    if (CareerMoneyScale() != 1)
        FormatCompactMoney(ModernPlayerValueThousands((uint8_t)player.price), value + 1);
    else {
        extern uint16_t _avgTeamValueBases[];
        FormatCompactMoney(_avgTeamValueBases[GetDisplayedPlayerValue((uint8_t *)live - sizeof(TeamFile))], value + 1);
    }
    /* Player nationalities use a separate index from TEAM file countries. */
    char nationality[18] = "-";
    const int16_t nationalTeam = GetNationalTeamNumber((uint8_t)player.nationality);
    if (nationalTeam >= 0)
        Career_CopyTeamName((uint16_t)nationalTeam, nationality);
    char name[23];
    snprintf(name, sizeof name, "%.22s", (const char *)player.playerName);
    const MenuDialog_PlayerDetails details = {
        name, ageText, nationality, (const char *)_playerPositionsStringTable[player.positionAndFace >> 5],
        clubName, (const char *)value, (player.positionAndFace & PF_FACE_MASK) >> 3,
        ratings, totalText
    };
    const unsigned baseYear = World_Current() == WORLD_9697 ? 1995 : 2025;
    const unsigned now = _currentSeasonShowing + 1u;
    CareerProfileRow *rows = NULL;
    size_t count = 0, capacity = 0;
    unsigned totalApps = 0, totalGoals = 0;
    const size_t first = bucketCount ? spellBuckets[spell_bucket(id)] : 0;
    for (size_t link = first; link; link = spells[link - 1].previous) {
        const ClubSpell *spell = &spells[link - 1];
        if (strcmp(spell->player, id))
            continue;
        unsigned apps = 0, goals = 0;
        size_t sameSeason = SIZE_MAX;
        const size_t firstDetail = count;
        for (size_t k = first_season(id); k; k = seasons[k - 1].previous) {
            const SeasonGoals *detail = &seasons[k - 1];
            if (detail->spell != link)
                continue;
            if (!add_profile_row(&rows, &count, &capacity, link, detail->season,
                                 detail->season, detail->apps, detail->matchGoals))
                goto done;
            if (detail->season == spell->joined)
                sameSeason = count - 1;
            apps += detail->apps;
            goals += detail->matchGoals;
        }
        unsigned legacyApps = spell->apps > apps ? spell->apps - apps : 0;
        unsigned legacyGoals = spell->matchGoals > goals ? spell->matchGoals - goals : 0;
        legacy_spell_goals(spell, &legacyGoals);
        unsigned end = spell->departed ? spell->departed : now;
        if (legacyApps || legacyGoals || firstDetail == count) {
            if (end == spell->joined && sameSeason != SIZE_MAX) {
                rows[sameSeason].apps += legacyApps;
                rows[sameSeason].goals += legacyGoals;
            } else if (!add_profile_row(&rows, &count, &capacity, link, spell->joined,
                                        end, legacyApps, legacyGoals)) {
                goto done;
            }
        }
        totalApps += apps + legacyApps;
        totalGoals += goals + legacyGoals;
    }
    if (count)
        qsort(rows, count, sizeof *rows, compare_profile_rows);
    MenuDialog_ClubRow totals = {0};
    snprintf(totals.apps, sizeof totals.apps, "%u", totalApps);
    snprintf(totals.goals, sizeof totals.goals, "%u", totalGoals);
    for (size_t i = 0; i < count && rows[i].end == now; ++i)
        if (rows[i].start == now)
            current += rows[i].goals;
    const unsigned liveGoals = current_recorded_goals(id, now, &player);
    if (liveGoals > current)
        current = liveGoals;
    const unsigned firstSize = MenuDialog_ProfileRowsPerPage(1);
    const unsigned laterSize = MenuDialog_ProfileRowsPerPage(0);
    const unsigned pages = 1 + (count > firstSize ? (count - firstSize + laterSize - 1) / laterSize : 0);
    for (unsigned pageNumber = 1;;) {
        const unsigned pageSize = pageNumber == 1 ? firstSize : laterSize;
        const size_t firstRow = pageNumber == 1 ? 0 : firstSize + (size_t)(pageNumber - 2) * laterSize;
        MenuDialog_ClubRow page[MENU_DIALOG_MAX_CLUB_ROWS];
        unsigned used = 0;
        while (used < pageSize && firstRow + used < count) {
            const CareerProfileRow *source = &rows[firstRow + used];
            MenuDialog_ClubRow *row = &page[used++];
            const ClubSpell *spell = &spells[source->spell - 1];
            unsigned start = baseYear + source->start, end = baseYear + source->end;
            if (start == end)
                snprintf(row->season, sizeof row->season, "%u/%02u", start, (start + 1) % 100);
            else
                snprintf(row->season, sizeof row->season, "%u/%02u-%u/%02u",
                         start, (start + 1) % 100, end, (end + 1) % 100);
            snprintf(row->club, sizeof row->club, "%.17s", spell->clubName[0] ? spell->clubName : spell->club);
            snprintf(row->apps, sizeof row->apps, "%u", source->apps);
            snprintf(row->goals, sizeof row->goals, "%u", source->goals);
        }
        int selection = MenuDialog_ShowPlayerProfile(&details, current, page, used,
                                                      &totals, pageNumber, pages);
        if (selection == 0 && pageNumber > 1)
            --pageNumber;
        else if (selection == 1 && pageNumber < pages)
            ++pageNumber;
        else
            break;
    }
done:
    free(rows);
    return 1;
}

#endif
