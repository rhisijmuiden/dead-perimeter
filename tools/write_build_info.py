#!/usr/bin/env python3
"""Writes game/build_info.json (version, channel, build number, commit, date) just before an export.

The game reads it through game/scripts/build_info.gd. A game run from source has no such file and
calls itself a development build. The C++ library keeps the plain VERSION, so stamping a build
number does not recompile anything. With --presets it also stamps the Windows file version
(0.5.0.123) into export_presets.cfg; that edit is for the build machine, do not commit it.

  main  -> 0.5.0           production
  test  -> 0.5.0-test.123  test
  other -> 0.5.0-dev.123   development (pull requests, branches)
"""
import argparse
import datetime
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CHANNELS = {"main": "production", "test": "test"}


def build_info(base: str, branch: str, build: int, commit: str, date: str) -> dict:
    if not re.fullmatch(r"\d+\.\d+\.\d+", base):
        raise ValueError(f"VERSION must be MAJOR.MINOR.PATCH, got {base!r}")
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError(f"commit must be a full SHA, got {commit!r}")
    channel = CHANNELS.get(branch, "development")
    suffix = {"production": "", "test": f"-test.{build}", "development": f"-dev.{build}"}[channel]
    return {"version": base + suffix, "channel": channel, "build": build, "commit": commit, "date": date}


def stamp_presets(path: pathlib.Path, file_version: str) -> None:
    text, n = re.subn(r'(?m)^(application/(?:file|product)_version)=.*$', rf'\1="{file_version}"', path.read_text())
    if n != 2:
        raise ValueError(f"{path}: expected 2 version lines, found {n}")
    path.write_text(text)


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--branch", required=True, help="branch that is built; anything but main/test is a dev build")
    p.add_argument("--build", required=True, type=int, help="CI run number")
    p.add_argument("--commit", required=True)
    p.add_argument("--out", type=pathlib.Path, default=ROOT / "game" / "build_info.json")
    p.add_argument("--presets", type=pathlib.Path, help="export_presets.cfg to stamp with the file version")
    a = p.parse_args()
    today = datetime.datetime.now(datetime.timezone.utc).date().isoformat()
    base = (ROOT / "VERSION").read_text().strip()
    try:
        info = build_info(base, a.branch, a.build, a.commit, today)
        if a.presets:
            stamp_presets(a.presets, f"{base}.{a.build}")
    except ValueError as e:
        print(e, file=sys.stderr)
        return 1
    a.out.write_text(json.dumps(info, indent=2) + "\n")
    print(json.dumps(info))
    return 0


if __name__ == "__main__":
    sys.exit(main())
