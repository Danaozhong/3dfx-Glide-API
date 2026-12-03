#!/bin/bash
# Runs the 3dfx SDK test programs on a real board, one after the other, and
# lists the ones that fail. Needs root rights for the access to the board.
#
#   run_on_board.sh [build directory of the programs] [frames] [seconds]
#
# The output of each program is written to /tmp/<program>.log. Some programs
# wait a second per frame, so the default is 5 frames. A program that runs
# longer than the seconds, default 60, is stopped; it can not close its window then, and the
# board shows its last frame until the next program starts. Ctrl+C stops all.
set -u

dir=${1:-$(dirname "$0")}
frames=${2:-5}
seconds=${3:-60}
cd "$dir" || exit 2
if ! ls test[0-9]* > /dev/null 2>&1; then
  echo "No test programs in $(pwd)" >&2
  exit 2
fi
trap 'echo "Interrupted"; exit 130' INT

failed=0
for program in test[0-9]*; do
  [ -x "$program" ] || continue
  echo "== $program"
  sudo timeout "$seconds" "./$program" -n "$frames" > "/tmp/$program.log" 2>&1
  status=$?
  if [ "$status" -eq 130 ]; then
    echo "Interrupted"
    exit 130
  fi
  if [ "$status" -ne 0 ]; then
    echo "   failed, exit $status, see /tmp/$program.log"
    failed=$((failed + 1))
  fi
done
echo "$failed failed"
