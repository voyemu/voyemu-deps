#!/bin/bash
set -eu
root=$(cd "$(dirname "$0")/../../.." && pwd)
qnx_runtime=${2:-$root/src/guest/qnx/qnx-runtime.sh}
work=${VOYEMU_SUPERVISOR_TEST_TMPDIR:-$root/.local/build/tmp}
mkdir -p "$work"
tmp=$(mktemp -d "$work/qnx-owner-restart.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
# Original ivcd default TCP mode listens on 80; dummy selects 6456.
# Execute the extracted launch argv against a stub, without starting a guest.
ivcd() { [ "$#" -eq 0 ]; }
ivcd_launch=$(sed -n '/^\/usr\/bin\/ivcd /{s@/usr/bin/ivcd@ivcd@;s@ 2>.*@@;p;}' "$qnx_runtime")
[ -n "$ivcd_launch" ]
eval "$ivcd_launch"
sed -n '/^qm_owner_pid() {/,/^}/p' "${1:-$root/src/guest/qnx/persistent-runtime.sh}" |
 sed "s|/log/run|$tmp|g" > "$tmp/owner.sh"
[ -s "$tmp/owner.sh" ]
. "$tmp/owner.sh"
function /bin/sleep {
 [ "$1" = 0.1 ]
 if [ "$mode" = delayed ]; then printf '%s\n' "$pid" > "$tmp/$owner.pid"; fi
}
function kill {
 [ "$#" -eq 2 ] && [ "$1" = -0 ] && [ "$2" = "$pid" ] && [ "$mode" != dead ]
}
pid=1245224
mode=ready
for owner in point light gauge; do
 pid=$((pid+1))
 printf '%s\n' "$pid" > "$tmp/$owner.pid"
 [ "$(qm_owner_pid "$owner")" = "$pid" ]
done
owner=light
for mode in delayed missing malformed dead; do
 rm -f "$tmp/$owner.pid"
 case "$mode" in
  malformed) printf '%s\n' 01 > "$tmp/$owner.pid";;
  dead) printf '%s\n' "$pid" > "$tmp/$owner.pid";;
 esac
 case "$mode" in
  delayed) [ "$(qm_owner_pid "$owner")" = "$pid" ];;
  *) if qm_owner_pid "$owner" > /dev/null 2>&1; then echo "admitted $mode owner"; exit 1; fi;;
 esac
done
echo 'A9 cold owner start: verified PID and bounded failure PASS'
