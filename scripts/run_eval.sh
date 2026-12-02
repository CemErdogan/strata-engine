#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."

usage() {
    echo "usage: scripts/run_eval.sh --quick|--full [--dry-run] [--resume]" >&2
    exit 2
}

mode=""
dry_run=0
resume=0
for argument in "$@"; do
    case "$argument" in
        --quick) mode="quick" ;;
        --full) mode="full" ;;
        --dry-run) dry_run=1 ;;
        --resume) resume=1 ;;
        *) usage ;;
    esac
done
[ -n "$mode" ] || usage

strata="build/release/app/strata"
strata_unordered="build/release-unordered/app/strata"
strata_pairorder="build/release-pairorder/app/strata"
raw="results/raw/$mode"
raw_unordered="$raw/unordered"
raw_pairorder="$raw/pairorder"
contact_order_workloads="W3"
raw_snapshot="$raw/snapshot"
raw_rollback="$raw/rollback"
workloads="W1 W2 W3 W4"
architectures="strata oop entt"

if [ "$mode" = "quick" ]; then
    entity_counts="1000 10000 50000 100000"
    tier_boundary_entities=50000
    default_window_tier_boundary_entities=50000
    default_timeout_seconds=3600
    warmup=20
    ticks=100
    runs=2
    reduced_warmup=20
    reduced_ticks=60
    reduced_runs=2
    ordering_entity_counts="100000"
    snapshot_entity_counts="1000 10000 50000 100000"
    snapshot_warmup=20
    snapshot_ticks=100
    snapshot_runs=1
    percent_entities="50000"
    window_entity_counts="1000 10000 50000 100000"
    window_warmup=20
    window_ticks=30
    window_runs=1
    reduced_window_warmup=20
    reduced_window_ticks=20
    reduced_window_runs=1
    window_modes="dirty"
    rollback_ticks=600
    rollback_latencies="0 60 120 240"
    rollback_losses="0 0.1"
    rollback_seeds="1"
else
    entity_counts="1000 10000 50000 100000 250000 500000 1000000"
    tier_boundary_entities=100000
    default_window_tier_boundary_entities=50000
    default_timeout_seconds=14400
    warmup=300
    ticks=3000
    runs=10
    reduced_warmup=300
    reduced_ticks=1000
    reduced_runs=3
    ordering_entity_counts="10000 100000 1000000"
    snapshot_entity_counts="1000 10000 50000 100000 250000 500000 1000000"
    snapshot_warmup=300
    snapshot_ticks=1000
    snapshot_runs=3
    percent_entities="100000"
    window_entity_counts="1000 10000 50000 100000 250000"
    window_warmup=300
    window_ticks=600
    window_runs=3
    reduced_window_warmup=300
    reduced_window_ticks=100
    reduced_window_runs=1
    window_modes="dirty full"
    rollback_ticks=3600
    rollback_latencies="0 30 60 90 120 150 180 210 240 270 300"
    rollback_losses="0 0.05 0.1 0.2"
    rollback_seeds="1 2 3 4 5"
fi
rollback_jitter=30
rollback_window_ticks=32
workloads_with_snapshot="W1 W2 W3 W4"
changed_percents="5 10 25 50 75 100"
rollback_windows="1 2 3 4 5 6 7 8 9 10 11 12"

performance_cores="$(sysctl -n hw.perflevel0.physicalcpu)"
logical_cores="$(sysctl -n hw.logicalcpu)"
strata_threads="$(printf '%s\n' 1 2 4 "$performance_cores" "$logical_cores" | sort -un | tr '\n' ' ')"
scaling_entities="100000"
if [ "$mode" = "quick" ]; then
    ordering_threads="$(printf '%s\n' 1 "$performance_cores" | sort -un | tr '\n' ' ')"
else
    ordering_threads="$(printf '%s\n' 1 "$performance_cores" "$logical_cores" | sort -un | tr '\n' ' ')"
fi

bench_protocol_for() {
    if [ "$1" -le "$tier_boundary_entities" ]; then
        echo "$warmup $ticks $runs"
    else
        echo "$reduced_warmup $reduced_ticks $reduced_runs"
    fi
}

timeout_seconds="${STRATA_EVAL_TIMEOUT:-$default_timeout_seconds}"
failed_commands=0
window_tier_boundary_entities="${STRATA_EVAL_WINDOW_TIER_BOUNDARY:-$default_window_tier_boundary_entities}"

window_protocol_for() {
    if [ "$1" -le "$window_tier_boundary_entities" ]; then
        echo "$window_warmup $window_ticks $window_runs"
    else
        echo "$reduced_window_warmup $reduced_window_ticks $reduced_window_runs"
    fi
}

execute() {
    if [ "$dry_run" -eq 1 ]; then
        printf '%s\n' "$*"
    else
        "$@"
    fi
}

threads_for() {
    if [ "$1" != "strata" ]; then
        echo "1"
    elif [ "$mode" = "quick" ] && [ "$2" != "$scaling_entities" ]; then
        echo "1"
    else
        echo "$strata_threads"
    fi
}

run_command() {
    local out="$1"
    shift
    if [ "$dry_run" -eq 1 ]; then
        printf '%s\n' "$*"
        return 0
    fi
    if [ "$resume" -eq 1 ] && [ -f "$out" ] && grep -qxF "$out" "$raw/completed.txt"; then
        return 0
    fi
    if perl -e 'alarm shift; exec @ARGV' "$timeout_seconds" "$@" >>"$summary_file" 2>>"$raw/failures.txt"; then
        echo "$out" >>"$raw/completed.txt"
        if [ "$announce" -eq 1 ]; then
            tail -n 1 "$summary_file"
        fi
    else
        rm -f "$out"
        failed_commands=$((failed_commands + 1))
        echo "FAILED $* (see $raw/failures.txt)" | tee -a "$raw/failures.txt" >&2
    fi
}

run_one() {
    local binary="$1" directory="$2" workload="$3" arch="$4" entities="$5" threads="$6"
    local out="$directory/${workload}_${arch}_n${entities}_t${threads}.csv"
    local bench_warmup bench_ticks bench_runs
    read -r bench_warmup bench_ticks bench_runs <<<"$(bench_protocol_for "$entities")"
    summary_file="$raw/summary.txt"
    announce=1
    run_command "$out" "$binary" bench "$workload" --arch "$arch" --entities "$entities" --threads "$threads" \
        --warmup "$bench_warmup" --ticks "$bench_ticks" --runs "$bench_runs" --out "$out"
}

planned_snapshots=""

run_snapshot() {
    local workload="$1" entities="$2" snapshot_mode="$3" percent="$4" window="$5" threads="$6"
    local snapshot_warmup_ticks="$7" measured_ticks="$8" snapshot_run_count="$9"
    local name="${workload}_n${entities}_${snapshot_mode}_c${percent}_w${window}_t${threads}.csv"
    if printf '%s\n' "$planned_snapshots" | grep -qxF "$name"; then
        return 0
    fi
    planned_snapshots="$planned_snapshots
$name"
    summary_file="$raw/snapshot_summary.txt"
    announce=0
    run_command "$raw_snapshot/$name" "$strata" snapshot-bench "$workload" --entities "$entities" \
        --mode "$snapshot_mode" --changed-percent "$percent" --window "$window" --threads "$threads" \
        --warmup "$snapshot_warmup_ticks" --ticks "$measured_ticks" --runs "$snapshot_run_count" \
        --out "$raw_snapshot/$name"
}

snapshot_counts_for() {
    local workload="$1" count
    for count in $snapshot_entity_counts; do
        if [ "$mode" = "full" ] && { [ "$workload" = "W1" ] || [ "$workload" = "W3" ]; } && [ "$count" -gt 250000 ]; then
            continue
        fi
        echo "$count"
    done
}

mkdir -p build/logs
if [ "$dry_run" -eq 1 ]; then
    echo "cmake --preset release"
    echo "cmake --build --preset release"
    echo "cmake --preset release-unordered"
    echo "cmake --build --preset release-unordered"
    echo "cmake --preset release-pairorder"
    echo "cmake --build --preset release-pairorder"
    echo "scripts/setup_venv.sh"
else
    for preset in release release-unordered release-pairorder; do
        cmake --preset "$preset" >"build/logs/eval-configure-$preset.log" 2>&1 || { tail -n 20 "build/logs/eval-configure-$preset.log" >&2; exit 1; }
        cmake --build --preset "$preset" >"build/logs/eval-build-$preset.log" 2>&1 || { tail -n 20 "build/logs/eval-build-$preset.log" >&2; exit 1; }
    done
    scripts/setup_venv.sh
    if [ "$resume" -eq 0 ]; then
        rm -rf "$raw"
    fi
    mkdir -p "$raw" "$raw_unordered" "$raw_pairorder" "$raw_snapshot" "$raw_rollback"
    touch "$raw/completed.txt"
    if [ "$resume" -eq 0 ]; then
        : >"$raw/summary.txt"
        : >"$raw/snapshot_summary.txt"
        : >"$raw/rollback_summary.txt"
        : >"$raw/failures.txt"
    fi
fi

contains_word() {
    printf '%s\n' $1 | grep -qxF "$2"
}

has_ordering_variants() {
    local arch="$1" entities="$2" threads="$3"
    [ "$arch" = "strata" ] && contains_word "$ordering_entity_counts" "$entities" && contains_word "$ordering_threads" "$threads"
}

for entities in $entity_counts; do
    for workload in $workloads; do
        for arch in $architectures; do
            for threads in $(threads_for "$arch" "$entities"); do
                run_one "$strata" "$raw" "$workload" "$arch" "$entities" "$threads"
                if has_ordering_variants "$arch" "$entities" "$threads"; then
                    run_one "$strata_unordered" "$raw_unordered" "$workload" strata "$entities" "$threads"
                    if contains_word "$contact_order_workloads" "$workload"; then
                        run_one "$strata_pairorder" "$raw_pairorder" "$workload" strata "$entities" "$threads"
                    fi
                fi
            done
        done
    done
done

for workload in $workloads_with_snapshot; do
    for entities in $(snapshot_counts_for "$workload"); do
        run_snapshot "$workload" "$entities" full 100 0 1 "$snapshot_warmup" "$snapshot_ticks" "$snapshot_runs"
        run_snapshot "$workload" "$entities" dirty 100 0 1 "$snapshot_warmup" "$snapshot_ticks" "$snapshot_runs"
        run_snapshot "$workload" "$entities" dirty 25 0 1 "$snapshot_warmup" "$snapshot_ticks" "$snapshot_runs"
    done
    for percent in $changed_percents; do
        for snapshot_mode in full dirty; do
            run_snapshot "$workload" "$percent_entities" "$snapshot_mode" "$percent" 0 1 \
                "$snapshot_warmup" "$snapshot_ticks" "$snapshot_runs"
        done
    done
done

for workload in $workloads_with_snapshot; do
    for entities in $window_entity_counts; do
        read -r tier_warmup tier_ticks tier_runs <<<"$(window_protocol_for "$entities")"
        for snapshot_mode in $window_modes; do
            for window in $rollback_windows; do
                run_snapshot "$workload" "$entities" "$snapshot_mode" 100 "$window" "$performance_cores" \
                    "$tier_warmup" "$tier_ticks" "$tier_runs"
            done
        done
    done
done

for latency in $rollback_latencies; do
    for loss in $rollback_losses; do
        for seed in $rollback_seeds; do
            name="rollback_l${latency}_j${rollback_jitter}_p${loss}_s${seed}.csv"
            summary_file="$raw/rollback_summary.txt"
            announce=0
            run_command "$raw_rollback/$name" "$strata" rollback-test --latency-ms "$latency" \
                --jitter-ms "$rollback_jitter" --loss "$loss" --ticks "$rollback_ticks" --seed "$seed" \
                --window "$rollback_window_ticks" --out "$raw_rollback/$name"
        done
    done
done

execute .venv/bin/python scripts/plot.py --raw "$raw" --out results --mode "$mode"
if [ "$dry_run" -eq 0 ]; then
    echo "results: results/aggregate.csv results/figures"
fi
if [ "$failed_commands" -gt 0 ]; then
    echo "run_eval.sh: $failed_commands command(s) failed or timed out in this run and are missing from the results; see $raw/failures.txt" >&2
    exit 1
fi
