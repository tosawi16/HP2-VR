#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
zig c++ -target x86_64-windows-gnu -O2 -s src/main.cpp src/openvr_api.lib -lws2_32 -luser32 -lgdi32 -ld3d11 -ldxgi -o HP2VR.exe
