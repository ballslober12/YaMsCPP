#!/usr/bin/env python3
"""Upload the PS5 title over FTP and fix its permissions.

The PS5 refuses to start a homebrew folder whose files are not 0777
(CE-107750-0), and some FTP servers/clients upload files as 0644 or 0755.
This tool uploads in binary mode and then sets 0777 on every file and folder
with SITE CHMOD.

Usage:
    deploy.py --host 192.168.1.50              # upload dist/PPSA24021
    deploy.py --host 192.168.1.50 --chmod-only # fix an existing install
    deploy.py --host 192.168.1.50 --image      # upload dist/PPSA24021.exfat
    deploy.py --host 192.168.1.50 --remove     # delete the installed title

Options:
    --host HOST          console IP address (required)
    --port PORT          FTP port (default: 2121, the ftpsrv default)
    --user USER          FTP user (default: anonymous)
    --password PASSWORD  FTP password (default: codex)
    --root PATH          remote homebrew root (default: /data/homebrew)
    --title-id ID        title folder name (default: PPSA24021)
    --source DIR         local title folder (default: platforms/ps5/dist/<ID>)
    --chmod-only         only fix permissions, do not upload
    --image              upload <ID>.exfat instead of the folder
    --remove             delete the installed title folder/image
    --dry-run            print what would happen without touching the console
"""

from __future__ import annotations

import argparse
import sys
from ftplib import FTP, error_perm
from pathlib import Path
from posixpath import dirname, join

HERE = Path(__file__).resolve().parent
DEFAULT_SOURCE = HERE / "dist"


def reply_code(error: error_perm) -> str:
    return str(error).split(maxsplit=1)[0]


def exists(ftp: FTP, path: str) -> bool:
    try:
        ftp.sendcmd(f"MLST {path}")
        return True
    except error_perm:
        return False


def ensure_directory(ftp: FTP, path: str) -> None:
    current = ""
    for part in path.strip("/").split("/"):
        current += f"/{part}"
        try:
            ftp.mkd(current)
        except error_perm as error:
            # 550 normally means it already exists; anything else is real.
            if reply_code(error) != "550":
                raise


def remove_path(ftp: FTP, path: str) -> bool:
    """Recursively delete a remote file or directory."""
    try:
        ftp.sendcmd(f"DELE {path}")
        return True
    except error_perm as error:
        message = str(error)
        if reply_code(error) == "550" and ("No such" in message or "not found" in message.lower()):
            return False
        if reply_code(error) != "550" or "Directory not empty" not in message:
            raise

    for name, facts in list(ftp.mlsd(path)):
        if name in {".", ".."}:
            continue
        remove_path(ftp, join(path, name))
    ftp.rmd(path)
    return True


def chmod(ftp: FTP, path: str) -> bool:
    try:
        ftp.sendcmd(f"SITE CHMOD 0777 {path}")
        return True
    except error_perm as error:
        print(f"  chmod failed: {path}: {error}", file=sys.stderr)
        return False


def walk(ftp: FTP, root: str) -> list[tuple[str, bool]]:
    """Return (path, is_directory) for everything under root, dirs first."""
    entries: list[tuple[str, bool]] = []

    def visit(path: str) -> None:
        for name, facts in ftp.mlsd(path):
            if name in {".", ".."}:
                continue
            child = join(path, name)
            is_dir = facts.get("type") == "dir"
            entries.append((child, is_dir))
            if is_dir:
                visit(child)

    visit(root)
    return entries


def upload(ftp: FTP, local_root: Path, remote_root: str, dry_run: bool) -> None:
    files = sorted(p for p in local_root.rglob("*") if p.is_file())
    # eboot.bin and param.json last: ShadowMountPlus registers the title only
    # once both are in place.
    critical = {local_root / "eboot.bin", local_root / "sce_sys" / "param.json"}
    files = [p for p in files if p not in critical] + [
        p for p in files if p in critical
    ]

    for local in files:
        remote = join(remote_root, local.relative_to(local_root).as_posix())
        if dry_run:
            print(f"  upload {remote}")
            continue
        ensure_directory(ftp, dirname(remote))
        if exists(ftp, remote):
            try:
                ftp.delete(remote)
            except error_perm:
                pass
        with local.open("rb") as source:
            ftp.storbinary(f"STOR {remote}", source, blocksize=256 * 1024)
        chmod(ftp, remote)
        print(f"  uploaded {remote}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", required=True)
    parser.add_argument("--port", type=int, default=2121)
    parser.add_argument("--user", default="anonymous")
    parser.add_argument("--password", default="codex")
    parser.add_argument("--root", default="/data/homebrew")
    parser.add_argument("--title-id", default="PPSA24021")
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--chmod-only", action="store_true")
    parser.add_argument("--image", action="store_true")
    parser.add_argument("--remove", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()

    remote_title = join(args.root, args.title_id)

    if args.image:
        artifact = args.source / f"{args.title_id}.exfat"
        if not artifact.is_file():
            print(f"missing image: {artifact}", file=sys.stderr)
            print("run platforms/ps5/package-image.sh first", file=sys.stderr)
            return 2
    else:
        artifact = args.source / args.title_id
        if not args.chmod_only and not args.remove:
            if not (artifact / "eboot.bin").is_file():
                print(f"missing build: {artifact}/eboot.bin", file=sys.stderr)
                return 2

    ftp = FTP()
    ftp.connect(args.host, args.port, timeout=20)
    ftp.login(args.user, args.password)
    try:
        if args.remove:
            removed = remove_path(ftp, remote_title)
            removed |= remove_path(ftp, f"{remote_title}.exfat")
            print("removed" if removed else "nothing to remove")
            return 0

        if args.chmod_only:
            print(f"fixing permissions under {remote_title}")
            for path, _ in walk(ftp, remote_title):
                if args.dry_run:
                    print(f"  chmod {path}")
                elif chmod(ftp, path):
                    print(f"  chmod {path}")
            # The title directory itself as well.
            if not args.dry_run:
                chmod(ftp, remote_title)
            return 0

        if args.image:
            remote = f"{remote_title}.exfat"
            if args.dry_run:
                print(f"  upload {remote}")
                return 0
            ensure_directory(ftp, args.root)
            if exists(ftp, remote):
                ftp.delete(remote)
            with artifact.open("rb") as source:
                ftp.storbinary(f"STOR {remote}", source, blocksize=256 * 1024)
            chmod(ftp, remote)
            print(f"uploaded {remote} ({artifact.stat().st_size} bytes)")
            # A leftover folder with the same title ID wins over the image.
            if exists(ftp, remote_title):
                print(f"note: {remote_title}/ still exists; --remove it first")
            return 0

        print(f"uploading {artifact} -> {remote_title}")
        upload(ftp, artifact, remote_title, args.dry_run)
        if not args.dry_run:
            chmod(ftp, remote_title)
        print("done; wait a few seconds for ShadowMountPlus to register the title")
        return 0
    finally:
        try:
            ftp.quit()
        except (EOFError, OSError):
            ftp.close()


if __name__ == "__main__":
    raise SystemExit(main())
