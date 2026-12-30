#!/usr/bin/env bash
# YaMusic C++ - turn a packaged .deb back into an .ipa.
#
# The .deb produced by build-deb.sh contains a normal Applications/YaMusic.app
# bundle (rootless packages nest it under var/jb). This script extracts that
# bundle and zips it as Payload/YaMusic.app, which is the IPA layout expected
# by Sideloadly, AltStore, TrollStore and Filza.
#
#   platforms/ios/jailbreak/deb2ipa.sh                       # newest .deb
#   platforms/ios/jailbreak/deb2ipa.sh path/to/file.deb
#   platforms/ios/jailbreak/deb2ipa.sh --deb path/to/file.deb --out out.ipa
#
# The executable keeps its existing ad-hoc ldid signature. Installers that
# re-sign (Sideloadly, AltStore) overwrite it; TrollStore and AppSync accept it
# as-is on a jailbroken device. Use --sign to re-sign with LDID before packing.

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
dist="$here/dist"
deb=
out=
sign=0
ldid=${LDID:-}

usage() {
    sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --deb) deb=${2:?--deb needs a path}; shift ;;
        --out) out=${2:?--out needs a path}; shift ;;
        --sign) sign=1 ;;
        --ldid) ldid=${2:?--ldid needs a path}; shift ;;
        -h|--help) usage; exit 0 ;;
        -*) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
        *) deb=$1 ;;
    esac
    shift
done

if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "dpkg-deb not found (apt install dpkg)." >&2
    exit 2
fi

if [[ -z $deb ]]; then
    deb=$(ls -t "$dist"/*.deb 2>/dev/null | head -1 || true)
    if [[ -z $deb ]]; then
        echo "No .deb found in $dist. Build one first:" >&2
        echo "  $here/build-deb.sh" >&2
        exit 2
    fi
    echo "==> using $(basename "$deb")"
fi
if [[ ! -f $deb ]]; then
    echo "not a file: $deb" >&2
    exit 2
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/yamusic-deb2ipa.XXXXXX")
trap 'rm -rf "$work"' EXIT

echo "==> extracting $(basename "$deb")"
dpkg-deb -x "$deb" "$work/root"

shopt -s nullglob
apps=("$work"/root/Applications/*.app "$work"/root/var/jb/Applications/*.app)
if (( ${#apps[@]} == 0 )); then
    echo "No Applications/*.app bundle found inside $deb" >&2
    exit 1
fi
app=${apps[0]}
name=$(basename "$app" .app)
bundle_id=$(dpkg-deb -f "$deb" Package 2>/dev/null || echo "$name")
version=$(dpkg-deb -f "$deb" Version 2>/dev/null || echo "1.0.0")

if (( sign )); then
    if [[ -z $ldid ]]; then
        for candidate in "$here/.deps/ldid" "$here/../.deps/ldid" "$(command -v ldid 2>/dev/null || true)"; do
            if [[ -n $candidate && -x $candidate ]]; then ldid=$candidate; break; fi
        done
    fi
    if [[ -z $ldid || ! -x $ldid ]]; then
        echo "ldid not found for --sign; run build-deb.sh --deps or set LDID." >&2
        exit 2
    fi
    entitlements="$here/entitlements.plist"
    if [[ ! -f $entitlements ]]; then
        ent_app_id=$(python3 - "$app/Info.plist" <<'PY'
import plistlib, sys
print(plistlib.load(open(sys.argv[1], "rb")).get("CFBundleIdentifier", "com.yamusic.cpp"))
PY
)
        cat >"$entitlements" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>application-identifier</key><string>$ent_app_id</string>
    <key>com.apple.developer.team-identifier</key><string>$ent_app_id</string>
    <key>keychain-access-groups</key><array><string>$ent_app_id</string></array>
    <key>get-task-allow</key><true/>
</dict>
</plist>
EOF
    fi
    echo "==> re-signing $name"
    "$ldid" -S"$entitlements" "$app/$name"
fi

payload="$work/Payload"
mkdir -p "$payload"
cp -a "$app" "$payload/"

if [[ -z $out ]]; then
    suffix=adhoc
    (( sign )) && suffix=signed
    out="$dist/${name}-${version}-${suffix}.ipa"
fi
mkdir -p "$(dirname "$out")"
rm -f "$out"

echo "==> packing $(basename "$out")"
if command -v zip >/dev/null 2>&1; then
    (cd "$work" && zip -qry "$out" Payload)
else
    python3 - "$work" "$out" <<'PY'
import os, sys, zipfile
root, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for dirpath, _, files in os.walk(os.path.join(root, "Payload")):
        for f in files:
            full = os.path.join(dirpath, f)
            z.write(full, os.path.relpath(full, root))
PY
fi

echo
echo "Built $out"
echo "  bundle: $bundle_id $version"
echo "  tip: install on a jailbroken device with Filza/TrollStore, or re-sign"
echo "       with Sideloadly/AltStore for a non-jailbroken device."
