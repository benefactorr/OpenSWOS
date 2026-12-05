"""Exercise transfer listings through real career saves and season rollovers."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import mkdtemp


ROOT = Path(__file__).resolve().parents[1]
CLUBS = {
    "9697": "EUROPE/ENGLAND/PREMIER LEAGUE/ARSENAL",
    "2627": "EUROPE/ITALY/SERIE A/NAPOLI",
}


def run_career(exe, era, output, seasons, source=None):
    output.mkdir(parents=True)
    career = f"new:CLUB TEAMS/{CLUBS[era]}"
    if source:
        career = "INPUT.CAR"
        for suffix in ("", ".r04", ".r04.link"):
            path = source.with_name(source.name + suffix)
            if path.is_file():
                shutil.copyfile(path, output / (career + suffix))
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               SWOS_ASSETS=str(ROOT / "bin"), SWOS_NO_LOG="1")
    with (output / "run.log").open("w") as log:
        result = subprocess.run(
            [exe, f"--world={era}", f"--career-golden={career}",
             f"--golden-seasons={seasons}", f"--golden-out={output}"],
            cwd=output, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=480,
        )
    if result.returncode:
        raise RuntimeError(f"Career failed ({result.returncode}): {output / 'run.log'}")


def read_save(path):
    return json.loads(path.read_text(encoding="utf-8"))


def fingerprint(path):
    checksum = 0xCBF29CE484222325
    for byte in path.read_bytes():
        checksum = ((checksum ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return checksum


def write_fixture(path, save):
    """Keep the modern fixture paired with its unmodified roster sidecar."""
    path.write_text(json.dumps(save), encoding="utf-8")
    link = path.with_name(path.name + ".r04.link")
    if link.exists():
        roster = path.with_name(path.name + ".r04")
        link.write_text(f"SWOS2027-R04 {fingerprint(path):016x} {fingerprint(roster):016x}\n",
                        encoding="ascii")


def listed(path):
    save = read_save(path)
    fields = save["career_scalars"]
    count = fields["num_players_on_transfer_market"]
    ids = [value.decode("ascii") for value in
           bytes(fields["transfer_list_player_identities"]).split(b"\x00") if value]
    assert len(set(ids)) == count == len(ids), path
    if "modern_career_player_slots" in save:
        roster = save["modern_career_player_slots"]
        slots = fields["players_on_transfer_market_ids"][:count]
        assert [roster[slot] for slot in slots] == ids, path
    return ids


def check(exe, root, era):
    initial = root / era / "initial"
    run_career(exe, era, initial, 0)
    seed = initial / "SEASON00.CAR"
    fixture = read_save(seed)
    fields = fixture["career_scalars"]
    fields.pop("transfer_list_player_identities")
    fields["players_on_transfer_market_ids"] = [0, 1, 2, 3, 4, 0, 0, 0, 0, 0]
    fields["num_players_on_transfer_market"] = 5
    if era == "2627":
        retired_candidates = fixture["modern_career_player_slots"][3:5]
        sidecar = seed.with_name(seed.name + ".r04")
        data = bytearray(sidecar.read_bytes())
        assert data.startswith(b"SW27R08\x00")
        for player in retired_candidates:
            # R08 stores UUID (37 bytes), PlayerFile (38 bytes), then age.
            offset = data.index(player.encode("ascii") + b"\x00") + 37 + 38
            assert 14 <= data[offset] <= 60
            data[offset] = 59
        sidecar.write_bytes(data)
    write_fixture(seed, fixture)

    played = root / era / "played"
    run_career(exe, era, played, 2, seed)
    final = played / "SEASON00.CAR"
    previous = listed(final)
    assert len(previous) == 5
    club = read_save(final)["career_scalars"]["sel_team_number"]
    for season in (1, 2):
        path = played / f"SEASON{season:02d}.CAR"
        remaining = listed(path)
        save = read_save(path)
        if save["career_scalars"]["sel_team_number"] != club:
            assert not remaining, ("Listings followed the manager to another club", path)
            continue
        roster = save.get("modern_career_player_slots")
        retired = {str(row[0]) for row in save.get("retired_identities_v4", [])}
        expected = ([player for player in previous if player in roster] if roster is not None
                    else [player for player in previous if player not in retired])
        assert remaining == expected and remaining, (era, season, expected, remaining)
        previous = remaining
        final = path

    if era == "2627":
        assert set(retired_candidates) - set(previous), "Expected a listed player to retire"
        # Shuffle physical UUID slots while keeping the old positional listing.
        # The loader must rebuild the listing from the authoritative identities.
        shuffled = read_save(final)
        roster = shuffled["modern_career_player_slots"]
        slots = shuffled["career_scalars"]["players_on_transfer_market_ids"]
        listed_slot = slots[0]
        other_slot = next(slot for slot, player in enumerate(roster) if player not in previous)
        roster[listed_slot], roster[other_slot] = roster[other_slot], roster[listed_slot]
        write_fixture(final, shuffled)

    reload = root / era / "reload"
    run_career(exe, era, reload, 0, final)
    assert listed(reload / "SEASON00.CAR") == previous
    print(f"{era}: legacy migration, two seasons, and save/reload passed", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=ROOT / "bin/SWOS.exe")
    args = parser.parse_args()
    root = Path(mkdtemp(prefix="career-transfer-list-", dir=ROOT / "build"))
    with ThreadPoolExecutor(2) as pool:
        list(pool.map(lambda era: check(args.exe.resolve(), root, era), CLUBS))


if __name__ == "__main__":
    main()
