#!/bin/sh
# Builds the gateway as a Linux program and tries it against a simulated controller and a real
# Home Assistant. Linux only. ESPHOME_PYTHON and HA_PYTHON may name the Pythons to use, 3.13 or
# newer for ESPHome and 3.14 for Home Assistant. More arguments go to pytest.
set -e
cd "$(dirname "$0")/../.."
work=$PWD/build/ha
mkdir -p "$work/logs"
if [ ! -x "$work/esphome/bin/esphome" ]; then
  "${ESPHOME_PYTHON:-python3}" -m venv "$work/esphome"
  "$work/esphome/bin/pip" install --quiet -r tests/ha/requirements-esphome.txt
fi
if [ ! -x "$work/ha/bin/hass" ]; then
  "${HA_PYTHON:-python3}" -m venv "$work/ha"
  "$work/ha/bin/pip" install --quiet -r tests/ha/requirements-ha.txt
fi
ESPHOME_DATA_DIR="$work/esphome-data" "$work/esphome/bin/esphome" compile tests/ha/gateway.yaml
ECOMAX_TEST_DIR="$work" "$work/ha/bin/python" -m pytest tests/ha -v "$@"
