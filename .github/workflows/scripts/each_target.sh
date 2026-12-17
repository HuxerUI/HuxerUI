#!/usr/bin/env bash
# Runs a command once for each target of CTS_TARGETS, a comma-separated list, with `{target}` in its arguments
# replaced, and fails when any run failed; every target is run either way, so one target's failure does not hide
# another's result.
set -u
status=0
IFS=, read -ra targets <<< "$CTS_TARGETS"
for target in "${targets[@]}"; do
  arguments=("${@//\{target\}/$target}")
  "${arguments[@]}" || status=1
done
exit "$status"
