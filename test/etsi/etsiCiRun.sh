#!/usr/bin/env bash
#
# etsiCiRun.sh <outDir> <TP path> ... - run ETSI test purposes against the broker on localhost:1026, the
#                                       failures rerun once (the nightly ETSI job)
#
# Run from the suite's directory (its .venv and TP/ tree). Writes <outDir>/output.xml, log.html, report.html
# and first-pass-failures.txt (what etsiSummary.py reads). Exits non-zero when a test purpose fails twice.
#
# The rerun: the DistOps tests forward to single-threaded HttpCtrl mocks, and the handler BLOCKS on a
# request it has no stub for. Under CI contention a forward occasionally times out with the mock starved,
# and a spec-correct 207 lands where 204 was expected - a flake, not a regression. It cost a whole nightly
# on 2026-08-30: one test of 1046, D005_01_red, while four other tests took the same forward timeout and
# did not happen to assert on it.
#
# So the failures are rerun ONCE against the still-running broker and the results merged. A flake passes
# and heals away; a real failure fails again and is still caught. The suite is ~all-green, so this reruns
# 0-1 tests and costs seconds. Healed tests are named in the summary - never hidden.
#
# This is etsiRun's step 4b, which has done the same locally for a while.
#
# ETSI_URL (default http://localhost:1026) and ETSI_CONTEXT (default the context server on localhost:7080; empty = the
# suite's own) point a local run elsewhere.
#
# ETSI_QUIET_IO: the suite echoes every request and response to the terminal - about 4400 pairs, 175,000
# lines - which buries the one line per test that says what happened. Everything is still in log.html and
# output.xml, which is where a failure gets read anyway.
#
OUT=$1
shift
ETSI=$(cd "$(dirname "$0")" && pwd)
export ETSI_QUIET_IO=1

URL=${ETSI_URL:-http://localhost:1026}
CONTEXT=${ETSI_CONTEXT-http://localhost:7080/jsonldContexts/ngsi-ld-test-suite-compound.jsonld}
VARS=(--variable url:"$URL" --variable temporal_api_url:"$URL" --variable notification_server_port:8085 --variable context_server_port:8087)
[ -n "$CONTEXT" ] && VARS+=(--variable ngsild_test_suite_context:"$CONTEXT")

#
# The suite tags a test purpose with the spec releases it holds for (since_*, until_*). until_ts104_v1.1.1 marks
# the TPs a later TS 104-175 release changed (019_26: q on a LanguageProperty, superseded by 019_44 since v1.2.1),
# and coraine implements the later behaviour, so they are left out.
#
VARS+=(--exclude until_ts104_v1.1.1)

.venv/bin/robot --outputdir "$OUT" "${VARS[@]}" "$@"

python3 "$ETSI/etsiFailed.py" "$OUT/output.xml" > "$OUT/first-pass-failures.txt"

nFailed=$(grep -c . "$OUT/first-pass-failures.txt" || true)
if [ "$nFailed" -eq 0 ]
then
  echo "All test purposes passed on the first run."
  exit 0
fi

echo "Re-running $nFailed failed test(s) once to separate flakes from regressions ..."
.venv/bin/robot --outputdir "$OUT" --output rerun.xml --log NONE --report NONE "${VARS[@]}" \
  --rerunfailed "$OUT/output.xml" "$@"

#
# Merge: the rerun's verdict supersedes the first pass for the tests it covers. If the rerun produced
# nothing (the broker died, say), keep the first pass rather than reporting a run that never happened.
#
if [ -f "$OUT/rerun.xml" ]
then
  .venv/bin/rebot --merge --outputdir "$OUT" --output merged.xml "$OUT/output.xml" "$OUT/rerun.xml" > /dev/null 2>&1 || true
  [ -f "$OUT/merged.xml" ] && mv "$OUT/merged.xml" "$OUT/output.xml"
fi

nStillFailing=$(python3 "$ETSI/etsiFailed.py" "$OUT/output.xml" | grep -c . || true)
if [ "$nStillFailing" -gt 0 ]
then
  echo "$nStillFailing test(s) failed twice - not a flake."
  exit 1
fi
echo "Every failure healed on the rerun; they are named in the job summary."
