#!/bin/bash
set -eu

root="$(cd -- "$(dirname -- "$0")" && pwd)"
export PATH="$HOME/.local/opt/wine/bin:$PATH"
exec "$root/fgoa-wine/scripts/launcher.sh"
