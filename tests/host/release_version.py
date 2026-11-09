#!/usr/bin/env python3
"""Check that the channel and retail WAD use the same release SemVer.

  release_version.py               config.h and channel/title/Makefile agree
  release_version.py --tag vX.Y.Z  and the tag names that version (release.yml)

Exit status 0 when every check passes, 1 with the reason otherwise. The checks
are plain ifs, not asserts, so `python -O` can not skip them.
"""

import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]


def fail(why):
    print("release_version: " + why, file=sys.stderr)
    sys.exit(1)


def main(argv):
    config = (root / "channel/channelapp/config.h").read_text()
    title_makefile = (root / "channel/title/Makefile").read_text()

    channel = re.search(r'^#define CHANNEL_VERSION_STR "([^"]+)"$', config, re.M)
    wad = re.search(r"^CHANNEL_VERSION\s*=\s*(\S+)$", title_makefile, re.M)
    if not (channel and wad):
        fail("channel or WAD release version is missing")
    m = re.fullmatch(r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)", channel[1])
    if not m:
        fail(f"channel version {channel[1]} is not major.minor.patch")
    if channel[1] != wad[1]:
        fail(f"channel {channel[1]} != WAD {wad[1]}")
    # The WAD's title version packs major << 11 | minor << 5 | patch.
    major, minor, patch = (int(x) for x in m.groups())
    if major > 31 or minor > 63 or patch > 31:
        fail(f"{channel[1]} does not fit the TMD's 16-bit version (patch stops at 31)")

    date = re.search(r"^#define CHANNEL_VERSION_DATE (\d+)llu$", config, re.M)
    if not (date and re.fullmatch(r"\d{12}", date[1])):
        fail("channel update date must be YYYYMMDDHHMM")
    print(f"release version {channel[1]}, update timestamp {date[1]}")

    if len(argv) == 3 and argv[1] == "--tag":
        if argv[2] != "v" + channel[1]:
            fail(f"tag {argv[2]} != config.h and Makefile v{channel[1]}")
        print(f"tag {argv[2]} matches")
    elif len(argv) != 1:
        fail("usage: release_version.py [--tag vX.Y.Z]")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
