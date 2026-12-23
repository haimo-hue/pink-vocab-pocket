#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd "$(dirname "$0")/.." && pwd)"
cd "$project_dir"
locale_build_dir="$project_dir/build/en"
idf.py -B "$locale_build_dir" -D "SDKCONFIG=$locale_build_dir/sdkconfig" \
  -D "SDKCONFIG_DEFAULTS=$project_dir/sdkconfig.defaults;$project_dir/sdkconfig.defaults.en" build
idf.py -B "$locale_build_dir" merge-bin -o "$locale_build_dir/FoloToy-AI-Passport-full.bin"
python3 tools/verify_firmware.py "$locale_build_dir"
python3 tools/archive_firmware.py create "$locale_build_dir" --archive-root build/firmware-en
