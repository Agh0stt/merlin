#!/usr/bin/env bash
set -eu

cd "$(dirname "$0")/.."
make clean
make
make iso
python3 tools/smoke.py
