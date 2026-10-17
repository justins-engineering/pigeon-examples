#!/bin/sh
# Host tests of the samples' FOTA stop lines and the decisions they describe, against the
# library's real attempt-budget module. usage: scripts/test/fota_stop/run.sh (PIGEON_DIR
# overrides the library checkout, by default the topdir's pigeon).
set -u
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../../.." && pwd)
pigeon=${PIGEON_DIR:-$top/pigeon}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
status=0
for t in nidd_init:nidd_init wifi_init:poll_init https_init:poll_init; do
  sample=${t%%:*}
  echo "== $sample"
  cc -std=gnu11 -Wall -Wextra -Werror -I"$here/stub" -I"$pigeon/src" \
    -DCONFIG_PIGEON_FOTA_ATTEMPT_BUDGET=1 -DCONFIG_PIGEON_FOTA_MAX_ATTEMPTS_PER_VERSION=3 \
    -DCONFIG_PIGEON_LOG_LEVEL=3 -DSHADOW_C="\"$top/samples/$sample/src/shadow.c\"" \
    -include stdlib.h "$here/${t#*:}.c" "$pigeon/src/pigeon_fota_attempts.c" -o "$out/$sample" &&
    "$out/$sample" || status=1
done
exit $status
