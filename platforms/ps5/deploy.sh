#!/usr/bin/env bash
# Upload the built PS5 title and set the 0777 permissions the console needs.
#
#   platforms/ps5/deploy.sh --host 192.168.1.50
#   platforms/ps5/deploy.sh --host 192.168.1.50 --chmod-only
#   platforms/ps5/deploy.sh --host 192.168.1.50 --remove
#
# Defaults match ftpsrv: port 2121, user anonymous, password codex.

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
exec python3 "$here/deploy.py" "$@"
