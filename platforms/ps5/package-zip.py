#!/usr/bin/env python3
"""Zip the built PS5 title folder with 0777 modes.

Unzipping preserves the Unix mode bits stored in the archive on Linux/macOS
(unzip, Keka, Ark), so a user who extracts the archive and copies the folder
keeps the permissions the console requires. Windows tools ignore them, but the
folder is then usually copied to exFAT/SMB where modes do not exist.
"""

from __future__ import annotations

import os
import sys
import time
import zipfile
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: package-zip.py <title-folder> <out.zip>", file=sys.stderr)
        return 2
    source = Path(sys.argv[1]).resolve()
    output = Path(sys.argv[2]).resolve()
    if not (source / "eboot.bin").is_file():
        print(f"missing {source}/eboot.bin", file=sys.stderr)
        return 2

    output.unlink(missing_ok=True)
    stamp = time.localtime()[:6]
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in sorted(source.rglob("*")):
            relative = path.relative_to(source.parent).as_posix()
            info = zipfile.ZipInfo(relative + "/" if path.is_dir() else relative,
                                   date_time=stamp)
            info.create_system = 3  # Unix, so external_attr carries the mode
            if path.is_dir():
                info.external_attr = (0o040777 << 16) | 0x10
                info.compress_type = zipfile.ZIP_STORED
                archive.writestr(info, b"")
            else:
                info.external_attr = 0o100777 << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                with path.open("rb") as handle:
                    archive.writestr(info, handle.read())
    print(f"==> wrote {output} ({output.stat().st_size} bytes)")
    try:
        output.chmod(0o777)
    except OSError:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
