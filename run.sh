#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
exec ./build/gnss-lab serve "$PWD/var/lev" "$PWD/web" "${GNSS_PORT:-8791}"
