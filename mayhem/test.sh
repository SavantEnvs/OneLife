#!/usr/bin/env bash
#
# mayhem/test.sh — RUN this repo's OWN functional test suite (already built by mayhem/build.sh).
# exit 0 = pass. EDIT per repo. PATCH-grade oracle: after an agent patches the source, the grader
# rebuilds (build.sh) then runs this. DELETE this file if the repo has no meaningful tests.
#
# IMPORTANT:
#  * Must assert BEHAVIOR/OUTPUT, not just exit status. The oracle has to check asserted values /
#    golden-output diffs / known-answer results — so a PATCH that "fixes" a bug by making the program
#    exit(0) (or any no-op) FAILS here. Running inputs and checking only "exit 0 / didn't crash" is
#    NOT a functional test (it's trivially reward-hackable) — use the project's real assertion suite.
#  * Do NOT build here — mayhem/build.sh already compiled the test suite (with the project's normal
#    flags). This script only RUNS the pre-built tests and reports counts. If the test runner is
#    missing, that's a build.sh bug — fail loudly rather than silently rebuilding.
#  * REQUIRED OUTPUT — a CTRF (https://ctrf.io) summary so Mayhem/the PATCH grader reads the counts:
#      - writes a CTRF JSON report to ${CTRF_REPORT:-$SRC/ctrf-report.json}, and
#      - prints a one-line `CTRF {...}` marker to stdout (same JSON, compact).
#    Only `results.summary` (with tests/passed/failed/pending/skipped/other) is required.
#    Use the emit_ctrf helper below; it computes tests = passed+failed+skipped and sets the exit
#    code (0 iff failed==0). Map your framework's output to passed/failed/skipped.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${MAYHEM_JOBS:=$(nproc)}"   # build parallelism; env-overridable, falls back to nproc (use -j"$MAYHEM_JOBS")
cd "$SRC"

# emit_ctrf <tool> <passed> <failed> [skipped] [pending] [other]
# Writes a CTRF report (file + stdout `CTRF {...}` marker) and returns non-zero iff failed>0.
emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

# OneLife ships no unit-test suite, so the oracle is a known-answer test of the
# code the fuzz targets reach (mayhem/harnesses/oracle.cpp, built by build.sh with
# normal flags): content banks load fixture records and report the parsed values,
# and LINEARDB3/KISSDB/STACKDB write, reopen and read back records. Each check
# prints "PASS <name>" or "FAIL <name>"; a final "DONE failures=N" line must appear.
ORACLE="$SRC/mayhem/build/onelife_oracle"
EXPECTED=22
if [ ! -x "$ORACLE" ]; then
  echo "missing $ORACLE (mayhem/build.sh builds it)" >&2
  emit_ctrf onelife-oracle 0 1 0; exit 1
fi
out="$("$ORACLE" 2>&1)"; rc=$?
echo "$out" | grep -E '^(PASS|FAIL|DONE)'
passed=$(printf '%s\n' "$out" | grep -c '^PASS ' || true)
failed=$(printf '%s\n' "$out" | grep -c '^FAIL ' || true)
# a run that stops early (crash, no-op, missing checks) counts the missing checks as failed
if [ "$failed" -eq 0 ]; then
  if [ "$rc" -ne 0 ] || ! printf '%s\n' "$out" | grep -q '^DONE failures=0$'; then
    failed=1
  fi
fi
missing=$(( EXPECTED - passed - failed ))
[ "$missing" -gt 0 ] && failed=$(( failed + missing ))
emit_ctrf onelife-oracle "$passed" "$failed" 0
