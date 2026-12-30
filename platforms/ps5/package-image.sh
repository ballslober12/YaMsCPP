#!/usr/bin/env bash
# Packs the built title folder into a single exFAT image.
#
# PS5 homebrew installed as a folder must have 0777 permissions on every file,
# and most FTP clients drop those bits, which makes the console answer
# CE-107750-0. An image has no permission bits at all, so ShadowMountPlus can
# mount it regardless of how it was copied. Copy the resulting
# dist/PPSA24021.exfat to /data/homebrew/ and ShadowMountPlus picks it up.
#
# This is optional: the folder install with 0777 (see deploy.sh) is the
# primary path. The image is only built when the exFAT tools and loop mounts
# are available.

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
title_id=PPSA24021
src="$here/dist/$title_id"
image="$here/dist/$title_id.exfat"

if [[ ! -f $src/eboot.bin || ! -f $src/sce_sys/param.json ]]; then
    echo "==> no built title at $src; skipping exFAT image" >&2
    exit 0
fi

mkfs_exfat=$(command -v mkfs.exfat || true)
[[ -n $mkfs_exfat ]] || mkfs_exfat=/usr/sbin/mkfs.exfat
if [[ ! -x $mkfs_exfat ]]; then
    echo "==> mkfs.exfat not found (install exfatprogs); skipping exFAT image" >&2
    exit 0
fi
if ((EUID != 0)); then
    echo "==> exFAT image needs root to loop-mount; skipping" >&2
    exit 0
fi

# 15% headroom plus 16 MiB covers directory entries and cluster rounding.
bytes=$(du -sb --apparent-size "$src" | cut -f1)
size=$((bytes * 23 / 20 + 16 * 1024 * 1024))

mountpoint=$(mktemp -d "${TMPDIR:-/tmp}/yamusic-exfat.XXXXXX")
cleanup() {
    mountpoint -q "$mountpoint" 2>/dev/null && umount "$mountpoint"
    [[ -d $mountpoint ]] && rm -rf -- "$mountpoint"
}
trap cleanup EXIT

rm -f -- "$image"
truncate -s "$size" "$image"
"$mkfs_exfat" -c 64K -L "$title_id" "$image" >/dev/null

if ! mount -o loop,rw,umask=000 "$image" "$mountpoint" 2>/dev/null; then
    echo "==> loop mount not permitted here; skipping exFAT image" >&2
    rm -f -- "$image"
    exit 0
fi

# Files must sit at the image root, not inside a PPSA24021 folder.
cp -r --no-preserve=ownership,mode "$src/." "$mountpoint/"
sync
umount "$mountpoint"

# The image file itself is read by the console; keep it world-readable too.
chmod 0777 "$image" 2>/dev/null || true

echo "==> wrote $image ($(du -h --apparent-size "$image" | cut -f1))"
