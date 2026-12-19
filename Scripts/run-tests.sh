#!/usr/bin/env bash
# Key Compass's sync checks on Linux: both clouds run on this machine (the Grabber Audio Cloud, and the old Key Compass
# cloud the songs move from), then two pretend devices sync through them. Needs Node 22+ and a built
#   cmake -B build -G Ninja -DKC_LINUX_TEST=ON -DKC_FORMATS=Standalone -DCMAKE_BUILD_TYPE=Release
#   ninja -C build KeyCompassMobileShots
# Usage: Scripts/run-tests.sh [build folder] [output folder]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
out=${2:-$build/test-out}
app="$build/KeyCompassMobileShots_artefacts/Release/KeyCompassMobileShots"
[ -x "$app" ] || app="$build/KeyCompassMobileShots_artefacts/KeyCompassMobileShots"
newPort=8791; oldPort=8792

node --no-warnings "$root/ThirdParty/grabber_cloud_server/test/local-server.mjs" $newPort > "$build/new-cloud.log" 2>&1 &
newPid=$!
node --no-warnings "$root/cloud/test/local-server.mjs" $oldPort > "$build/old-cloud.log" 2>&1 &
oldPid=$!
trap 'kill $newPid $oldPid 2>/dev/null' EXIT
for i in $(seq 1 50); do
    curl -sf "http://127.0.0.1:$newPort/v1/health" > /dev/null && break
    sleep 0.2
done

mkdir -p "$out"
"$app" "$out" sync $newPort $oldPort
