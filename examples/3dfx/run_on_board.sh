#!/bin/bash
# Runs the 3dfx SDK test programs on a real board, one after the other, and
# lists the ones that fail. Needs root rights for the access to the board.
#
#   run_on_board.sh [build directory of the programs] [frames]
#
# The output of each program is written to /tmp/<program>.log. A program that
# runs longer than 30 seconds, e.g. because it waits for a key, is stopped.
set -u

dir=${1:-$(dirname "$0")}
frames=${2:-100}
cd "$dir" || exit 2
if ! ls test[0-9]* > /dev/null 2>&1; then
  echo "No test programs in $(pwd)" >&2
  exit 2
fi

failed=0
for program in test[0-9]*; do
  [ -x "$program" ] || continue
  echo "== $program"
  sudo timeout 30 "./$program" -n "$frames" > "/tmp/$program.log" 2>&1
  status=$?
  if [ "$status" -ne 0 ]; then
    echo "   failed, exit $status, see /tmp/$program.log"
    failed=$((failed + 1))
  fi
done
echo "$failed failed"
