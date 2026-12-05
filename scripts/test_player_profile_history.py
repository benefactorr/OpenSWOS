"""Verify identity-keyed profile history through real two-season Career+ saves."""

import argparse
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import mkdtemp

from test_career_transfer_list import CLUBS, ROOT, read_save, run_career, write_fixture


def check(exe, work, era):
    work = work / era
    played = work / "played"
    run_career(exe, era, played, 2)
    start, first, second = (
        read_save(played / f"SEASON{season:02d}.CAR")["player_history"]
        for season in range(3)
    )
    assert start["version"] == 1
    assert sum(row.get("apps", 0) for row in first["goals"]) > 0
    assert sum(row.get("apps", 0) for row in second["goals"]) > sum(
        row.get("apps", 0) for row in first["goals"])
    assert first["clubs"] and first["goals"]
    assert len(second["goals"]) > len(first["goals"])
    # A hub save may already include background games in the new season.
    # Its in-progress rows can accrue additional appearances and goals.
    assert [r for r in first["goals"] if r["season"] == 1] == [
        r for r in second["goals"] if r["season"] == 1]
    season_apps = defaultdict(int)
    spell_apps = defaultdict(int)
    for record in second["goals"]:
        season_apps[record["id"]] += record.get("apps", 0)
    for spell in second["clubs"]:
        spell_apps[spell["id"]] += spell.get("apps", 0)
    assert {i: n for i, n in season_apps.items() if n} == {
        i: n for i, n in spell_apps.items() if n}

    by_player = defaultdict(list)
    for spell in second["clubs"]:
        assert spell["id"] and spell["club"]
        assert spell["departed"] == 0 or spell["departed"] >= spell["joined"]
        by_player[spell["id"]].append(spell)
    assert any(spells[-1]["retired"] for spells in by_player.values())
    assert any(len(spells) >= 2 for spells in by_player.values())
    for spells in by_player.values():
        assert all(spell["departed"] for spell in spells[:-1])
        assert all(a["club"] != b["club"] for a, b in zip(spells, spells[1:])
                   if not a["retired"])

    path = played / "SEASON02.CAR"
    reload = work / "reload"
    run_career(exe, era, reload, 0, path)
    assert read_save(reload / "SEASON00.CAR")["player_history"] == second

    # A pre-profile JSON save must still open, including the modern sidecar.
    legacy = read_save(path)
    del legacy["player_history"]
    write_fixture(path, legacy)
    migration = work / "migration"
    run_career(exe, era, migration, 0, path)
    assert read_save(migration / "SEASON00.CAR")["player_history"] == {
        "version": 1, "clubs": [], "goals": []}
    print(f"{era}: club spells, retirement, season goals, exact round trip and legacy migration passed",
          flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=ROOT / "bin/SWOS.exe")
    args = parser.parse_args()
    root = Path(mkdtemp(prefix="player-profile-history-", dir=ROOT / "build"))
    with ThreadPoolExecutor(2) as pool:
        list(pool.map(lambda era: check(args.exe.resolve(), root, era), CLUBS))


if __name__ == "__main__":
    main()
