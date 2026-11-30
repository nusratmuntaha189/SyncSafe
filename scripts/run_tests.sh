#!/usr/bin/env bash
# run_tests.sh - run every scenario many times (race bugs are non-deterministic!)
#
#   scripts/run_tests.sh                 # 20 runs of each scenario
#   scripts/run_tests.sh --runs 50       # more runs
#   scripts/run_tests.sh --tsan          # use the ThreadSanitizer build (make tsan)
#   scripts/run_tests.sh --only phil-naive --runs 10
#
# For every run the program prints one line like
#   RESULT scenario=race-mutex status=CORRECT expected=... actual=...
# This script counts the statuses and compares them with what we EXPECT:
#   buggy demos  (race-unsafe, phil-naive, bank-naive) -> the bug must show up
#   fixed demos  (everything else)                      -> must be CORRECT every time
set -u
cd "$(dirname "$0")/.."

RUNS=20
USE_TSAN=0
ONLY=""
while [ $# -gt 0 ]; do
    case "$1" in
        --runs|-n) RUNS="$2"; shift 2 ;;
        --tsan)    USE_TSAN=1; shift ;;
        --only)    ONLY="$2"; shift 2 ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "unknown option: $1"; exit 2 ;;
    esac
done

if [ "$USE_TSAN" = 1 ]; then BIN=build-tsan/syncsafe; else BIN=build/syncsafe; fi
if [ ! -x "$BIN" ]; then
    echo "$BIN not found - build it first (make / make tsan)"; exit 2
fi

# scenario | status that proves the demo works | tsan warnings: yes = must appear, no = must NOT appear, any = not checked
SCENARIOS=(
 "race-unsafe|INCORRECT|yes"
 "race-mutex|CORRECT|no"
 "race-sem|CORRECT|no"
 "prodcons|CORRECT|no"
 "phil-naive|DEADLOCK|any"
 "phil-ordered|CORRECT|no"
 "phil-limit|CORRECT|no"
 "rw-reader-priority|CORRECT|no"
 "rw-fair|CORRECT|no"
 "bank-naive|DEADLOCK|any"
 "bank-ordered|CORRECT|no"
 "bank-recover|CORRECT|any"
 "bench|CORRECT|no"
)

mkdir -p test_logs
fail_total=0
printf '\n%-20s %7s %9s %8s %9s %6s  %s\n' scenario CORRECT INCORRECT DEADLOCK VIOLATION TSAN verdict
printf '%s\n' "---------------------------------------------------------------------------------------"

for entry in "${SCENARIOS[@]}"; do
    IFS='|' read -r name want tsan_expected <<< "$entry"
    [ -n "$ONLY" ] && [ "$ONLY" != "$name" ] && continue
    c=0; i=0; d=0; v=0; tw=0; starv_ok=0
    : > "test_logs/$name.log"
    for ((r = 1; r <= RUNS; r++)); do
        out=$("$BIN" --scenario "$name" --no-color 2>&1)
        echo "$out" >> "test_logs/$name.log"
        status=$(grep -o 'status=[A-Z]*' <<< "$out" | tail -1 | cut -d= -f2)
        case "$status" in
            CORRECT) c=$((c+1)) ;; INCORRECT) i=$((i+1)) ;;
            DEADLOCK) d=$((d+1)) ;; *) v=$((v+1)) ;;
        esac
        grep -q "WARNING: ThreadSanitizer" <<< "$out" && tw=$((tw+1))
        # readers-writers: starvation must show in reader-priority and not in fair
        if [ "$name" = rw-reader-priority ] && grep -q 'starvation=yes' <<< "$out"; then starv_ok=$((starv_ok+1)); fi
        if [ "$name" = rw-fair ] && grep -q 'starvation=no' <<< "$out"; then starv_ok=$((starv_ok+1)); fi
    done

    verdict=PASS
    case "$want" in
        CORRECT)   [ "$c" -eq "$RUNS" ] || verdict=FAIL ;;
        INCORRECT) [ "$i" -ge 1 ] && [ "$v" -eq 0 ] || verdict=FAIL ;;
        DEADLOCK)  [ "$d" -ge 1 ] && [ "$v" -eq 0 ] || verdict=FAIL ;;
    esac
    # timing based, so require it in at least 80% of the runs
    case "$name" in rw-*) [ $((starv_ok * 100)) -ge $((RUNS * 80)) ] || verdict="FAIL(starvation check)" ;; esac
    if [ "$USE_TSAN" = 1 ]; then
        if [ "$tsan_expected" = no ] && [ "$tw" -gt 0 ]; then verdict="FAIL(tsan warnings)"; fi
        if [ "$tsan_expected" = yes ] && [ "$tw" -eq 0 ]; then verdict="FAIL(tsan silent)"; fi
        tcol="$tw"
    else
        tcol="-"
    fi
    [ "${verdict%%(*}" = FAIL ] && fail_total=$((fail_total+1))
    printf '%-20s %7d %9d %8d %9d %6s  %s\n' "$name" "$c" "$i" "$d" "$v" "$tcol" "$verdict"
done

echo
echo "($RUNS runs per scenario; full logs in test_logs/)"
if [ "$fail_total" -eq 0 ]; then echo "ALL CHECKS PASSED"; else echo "$fail_total scenario(s) FAILED"; fi
exit "$fail_total"
