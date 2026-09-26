#!/usr/bin/env bash
# Build development and production firmware with ESP-IDF v5.5.5.
#   tools/build_firmware.sh [dev|prod|all]
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
: "${IDF_PATH:?source esp-idf/export.sh first (ESP-IDF v5.5.5)}"
cd "$ROOT/firmware"
what=${1:-all}
if [[ $what == dev || $what == all ]]; then
  idf.py set-target esp32s3 >/dev/null
  idf.py build
fi
if [[ $what == prod || $what == all ]]; then
  idf.py -B build-prod -D SDKCONFIG=build-prod/sdkconfig \
         -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.production" build
fi
