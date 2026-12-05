/* Run through scripts/test_tactic_loading.py. The fixture directory is disposable. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "game_types.h"
#include "file_io.h"
#include "save_format_json.h"
#include "swos_io.h"
#include "tactics_data.h"
#include "resload.h"
#include "world.h"

extern TeamTactics _teamTactics442Original;

#ifndef TACTIC_TEST_FULL_GAME
/* The standalone test links selected production translation units. The directory
 * dispatcher and save writer also refer to these unrelated game services. */
uint8_t _aCannotFormatGa[1], _aNoDiskInDrive[1], _aFileNotFound[1],
        _aDiskFull[1], _aDiskWriteProte[1], _aDiskError[1];

int16_t CAssetSys_DispatchWrite(uint16_t op, void *name, void *src, uint32_t size)
{
    (void)op;
    return (int16_t)swos_io_save(name, src, size);
}

void ShowErrorMenu(uint8_t *message)
{
    fprintf(stderr, "Unexpected game error: %s\n", (const char *)message);
    assert(!"tactic writer failed");
}

int32_t Mods_Count(void) { return 0; }
const char *Mods_Dir(int32_t index) { (void)index; return NULL; }
WorldId World_Current(void) { return WORLD_9697; }
int32_t JagGfx_Enabled(void) { return 0; }
#endif
extern uint32_t _rnl_d1_return;

static void write_fixture(const char *name, const void *data, size_t size)
{
    char path[1280];
    snprintf(path, sizeof path, "%s/%s", swos_save_dir(), name);
    FILE *file = fopen(path, "wb");
    assert(file);
    assert(fwrite(data, 1, size, file) == size);
    assert(fclose(file) == 0);
}

static void expect_error(const char *name, int expected, TeamTactics *active)
{
    const TeamTactics before = *active;
    assert(LoadTacticsData((const uint8_t *)name, active) == expected);
    assert(memcmp(active, &before, sizeof before) == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    swos_set_save_dir(argv[1]);
    TeamTactics active;
    assert(LoadTacticsData((const uint8_t *)"442.TAC", &active) == 0);
    assert(strcmp((const char *)active.name, "442") == 0);

    /* Serialize original SWOS formation data in the legacy 370-byte layout. */
    TeamTactics original = _teamTactics442Original;
    memset(original.name, 0, sizeof original.name);
    memcpy(original.name, "ORIGINAL", 8);
    write_fixture("ORIGINAL.TAC", &original, sizeof original);
    assert(LoadTacticsData((const uint8_t *)"ORIGINAL.TAC", &active) == 0);
    assert(memcmp(&original, &active, sizeof active) == 0);
    assert(WriteTacticsFile((uint8_t *)"SAVED.TAC", (uint8_t *)&active) == 0);
    memset(&active, 0, sizeof active);
    assert(LoadTacticsData((const uint8_t *)"SAVED.TAC", &active) == 0);
    assert(memcmp(&original, &active, sizeof active) == 0);

    const TeamTactics alternate = _teamTactics433;
    write_fixture("OTHER.tac", &alternate, sizeof alternate);
    assert(LoadTacticsData((const uint8_t *)"OTHER.tac", &active) == 0);
    assert(memcmp(&alternate, &active, sizeof active) == 0);

    expect_error("MISSING.TAC", 1, &active);
    write_fixture("EMPTY.TAC", "", 0);
    expect_error("EMPTY.TAC", 1, &active);
    write_fixture("SHORT.TAC", &original, sizeof original - 1);
    expect_error("SHORT.TAC", 2, &active);
    TeamTactics invalid = original;
    memset(invalid.name, 'X', sizeof invalid.name);
    write_fixture("INVALID.TAC", &invalid, sizeof invalid);
    expect_error("INVALID.TAC", 2, &active);
    invalid = original;
    invalid.ballOutOfPlayTactics = 255;
    write_fixture("BADINDEX.TAC", &invalid, sizeof invalid);
    expect_error("BADINDEX.TAC", 2, &active);
    static uint8_t large[MAX_TACTIC_FILE_SIZE + 1];
    write_fixture("LARGE.TAC", large, sizeof large);
    expect_error("LARGE.TAC", 1, &active);

    /* The final digit is at the end of the byte buffer with no NUL. */
    const char truncated[] = "{\"schema_version\":999999999999999999999999999999";
    write_fixture("BADJSON.TAC", truncated, sizeof truncated - 1);
    expect_error("BADJSON.TAC", 2, &active);
    assert(!DecodeTacticsFile((const uint8_t *)truncated, sizeof truncated - 1, &active));
    assert(memcmp(&alternate, &active, sizeof active) == 0);

    /* Exercise the directory writer with more files than the legacy buffer. */
    for (unsigned i = 0; i < 80; ++i) {
        char name[13];
        snprintf(name, sizeof name, "F%03u.CAR", i);
        write_fixture(name, "", 0);
    }
    uint8_t records[60 * 32 + 1];
    for (int i = 0; i < 20; ++i) {
        memset(records, 0xAA, sizeof records);
        assert(RobNorthenLoader_C(3, 0, NULL, records) == 0);
        assert(records[sizeof records - 1] == 0xAA);
        assert(RobNorthenLoader_C(3, 0x2E544143u, NULL, records) == 0);
        assert(_rnl_d1_return == 10);
    }
    puts("tactic loading regression tests passed");
    return 0;
}




