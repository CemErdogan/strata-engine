#!/usr/bin/env bash
set -u
cd "$(dirname "$0")/.." || exit 1

mode="${1:-}"
case "$mode" in
    --quick) presets="debug asan"; test_args="-L quick" ;;
    --full) presets="debug release release-unordered release-pairorder asan ubsan tsan"; test_args="" ;;
    *) echo "usage: scripts/check.sh --quick|--full" >&2; exit 2 ;;
esac

logs="build/logs"
mkdir -p "$logs"
failures=0

step() {
    local name="$1"
    shift
    if "$@" >"$logs/$name.log" 2>&1; then
        printf 'PASS %s\n' "$name"
        return 0
    fi
    printf 'FAIL %s (log: %s/%s.log)\n' "$name" "$logs" "$name"
    failures=$((failures + 1))
    return 1
}

step "venv" scripts/setup_venv.sh

for preset in $presets; do
    step "configure-$preset" cmake --preset "$preset" || continue
    step "build-$preset" cmake --build --preset "$preset" || continue
    preset_test_args="$test_args"
    if [ "$preset" = "release-unordered" ]; then
        preset_test_args="$test_args -LE cross_thread"
    fi
    if [ "$preset" = "release-pairorder" ]; then
        preset_test_args="$test_args -LE default_order"
    fi
    step "test-$preset" ctest --test-dir "build/$preset" $preset_test_args --output-on-failure --parallel 4
done

step "lint" python3 scripts/lint_no_comments.py
step "layering" python3 scripts/check_layering.py

if [ "$failures" -ne 0 ]; then
    printf 'RESULT FAIL (%d failed steps)\n' "$failures"
    exit 1
fi
printf 'RESULT PASS\n'
