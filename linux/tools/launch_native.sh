#!/bin/sh
set -eu
launch_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec python3 "$launch_dir/launch.py" "$@"
