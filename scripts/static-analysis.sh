#!/usr/bin/env bash
# Static analysis of OUR C code (app/, lib/, drivers/) with cppcheck and
# clang-tidy, using the exact flags of the native_sim build:
#
#   scripts/dev.sh scripts/static-analysis.sh
#
# 1. Build the app into build/sca to get compile_commands.json.
# 2. Keep only our translation units (Zephyr's own code is not analysed)
#    and drop two gcc-only flags clang does not know (-fno-freestanding,
#    -fno-reorder-functions; they only affect code generation).
# 3. cppcheck: warning, style, performance, portability checks.
# 4. clang-tidy: checks and documented exceptions in .clang-tidy.
#
# Reports go to build/sca-report/. Exit code is non-zero if either tool
# reports anything in our code.
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
REPO="$(pwd)"
BUILD=build/sca
OUT=build/sca-report
mkdir -p "$OUT"

section() { printf '\n=== %s ===\n' "$*"; }

section "Build (for compile_commands.json)"
if ! west build -b native_sim app/sensor_node -d "$BUILD" > "$OUT/build.log" 2>&1; then
    tail -20 "$OUT/build.log"
    exit 2
fi

python3 - "$BUILD/compile_commands.json" "$OUT/compile_commands.json" "$REPO/" <<'PY'
import json, sys
src, dst, repo = sys.argv[1], sys.argv[2], sys.argv[3]
db = json.load(open(src))
ours = [e for e in db if e["file"].startswith(repo) and "/build/" not in e["file"]]
for e in ours:
    for flag in ("-fno-freestanding", "-fno-reorder-functions"):
        e["command"] = e["command"].replace(" " + flag, "")
json.dump(ours, open(dst, "w"), indent=1)
print(f"{len(ours)} of {len(db)} translation units are ours:")
for e in ours:
    print("  " + e["file"][len(repo):])
PY

section "cppcheck $(cppcheck --version | awk '{print $2}')"
cppcheck --project="$OUT/compile_commands.json" \
    --enable=warning,style,performance,portability \
    --inline-suppr \
    --suppress="*:/work/zephyr/*" --suppress="*:$REPO/build/*" \
    --suppress=missingIncludeSystem \
    --template="{file}:{line}: {severity} [{id}] {message}" \
    --error-exitcode=1 -q -j4 2> "$OUT/cppcheck.txt"
CPPCHECK_RC=$?
sed "s|$REPO/||" "$OUT/cppcheck.txt"
echo "cppcheck: $(grep -c . "$OUT/cppcheck.txt") findings (exit $CPPCHECK_RC)"

section "clang-tidy $(clang-tidy --version | grep -oE 'version [0-9.]+' | head -1)"
run-clang-tidy -quiet -p "$OUT" -j4 "$REPO/(app|lib|drivers)/" > "$OUT/clang-tidy.log" 2>&1
TIDY_RC=$?
grep -E "(warning|error): " "$OUT/clang-tidy.log" | sed "s|$REPO/||" | sort -u > "$OUT/clang-tidy.txt"
cat "$OUT/clang-tidy.txt"
echo "clang-tidy: $(grep -c . "$OUT/clang-tidy.txt") findings (exit $TIDY_RC)"

section "Result"
if [ "$CPPCHECK_RC" -eq 0 ] && [ "$TIDY_RC" -eq 0 ]; then
    echo "PASS: no findings in our code"
    exit 0
fi
echo "FAIL: see $OUT/"
exit 1
