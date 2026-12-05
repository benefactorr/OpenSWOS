"""Build and run the production tactic parser and save I/O regression tests."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--cc", default=os.environ.get("CC", "gcc"))
parser.add_argument("--cflag", action="append", default=[])
parser.add_argument("--ldflag", action="append", default=[])
parser.add_argument("--output", type=Path, help="build without running (for cross-compilation)")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
sources = ["src/" + name + ".c" for name in (
    "file_io", "save_format_json", "swos_io", "mjson", "tactics_data", "resload")]
sources.append("tests/test_tactic_loading.c")

with tempfile.TemporaryDirectory(prefix="swos-tactics-") as directory:
    directory = Path(directory)
    shutil.copyfile(root / "bin/save/442.TAC", directory / "442.TAC")
    executable = args.output.resolve() if args.output else directory / ("test.exe" if os.name == "nt" else "test")
    subprocess.run([args.cc, "-g", "-O1", "-ffunction-sections", "-fdata-sections",
                    "-DSWOS_SDL_BUILD", "-DSWOS_SAVE_FORMAT_JSON", "-DTACTICS_DATA_C=1", "-DSWOS_ORIGINAL_TACTICS",
                    "-DSWOS_WORLDS=1", "-Iinclude",
                    *args.cflag, *sources, "-Wl,--gc-sections", *args.ldflag,
                    "-o", str(executable)], cwd=root, check=True)
    if not args.output:
        subprocess.run([executable, directory], check=True)


