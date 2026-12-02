#!/usr/bin/env python3
import os
import subprocess
import sys
import tempfile

MARKER = "STRATA_GL_CONTEXT_CREATED"


def run_guarded(strata, guard, arguments):
    environment = dict(os.environ)
    environment["DYLD_INSERT_LIBRARIES"] = guard
    return subprocess.run([strata] + arguments, env=environment, capture_output=True, text=True)


def main():
    strata, guard = sys.argv[1], sys.argv[2]
    failures = []
    with tempfile.TemporaryDirectory() as directory:
        frame = os.path.join(directory, "frame.png")
        lazy_cases = {
            "info": ["info"],
            "run without frame": ["run", "blank", "--headless", "--ticks", "1"],
        }
        for architecture in ("oop", "entt", "strata"):
            lazy_cases["bench " + architecture] = [
                "bench", "W2", "--arch", architecture, "--entities", "200", "--warmup", "1", "--ticks", "2",
                "--runs", "1", "--out", os.path.join(directory, "bench_" + architecture + ".csv"),
            ]
        for mode in ("full", "dirty"):
            lazy_cases["snapshot-bench " + mode] = [
                "snapshot-bench", "W1", "--entities", "300", "--mode", mode, "--warmup", "3", "--ticks", "2",
                "--window", "2", "--out", os.path.join(directory, "snapshot_" + mode + ".csv"),
            ]
        recording = os.path.join(directory, "swarm.rec")
        lazy_cases["verify-determinism swarm"] = [
            "verify-determinism", "swarm", "--ticks", "3", "--seeds", "2", "--threads", "1,2", "--entities", "500",
        ]
        lazy_cases["verify-determinism particles"] = [
            "verify-determinism", "particles", "--ticks", "3", "--seeds", "1", "--threads", "1,4", "--entities", "500",
        ]
        lazy_cases["record swarm"] = [
            "run", "swarm", "--headless", "--ticks", "4", "--entities", "500", "--record", recording,
        ]
        lazy_cases["replay swarm"] = ["run", "--replay", recording, "--threads", "1"]
        lazy_cases["rollback-test"] = [
            "rollback-test", "--latency-ms", "50", "--jitter-ms", "10", "--loss", "0.05", "--ticks", "120",
            "--seed", "3", "--threads", "2", "--out", os.path.join(directory, "rollback.csv"),
        ]
        lazy_cases["verify-determinism arena"] = [
            "verify-determinism", "arena", "--ticks", "30", "--seeds", "1", "--threads", "1,2",
        ]
        for name, arguments in lazy_cases.items():
            result = run_guarded(strata, guard, arguments)
            allowed = (0, 4) if name.startswith("verify-determinism") else (0,)
            if result.returncode not in allowed:
                failures.append("%s exited with %d" % (name, result.returncode))
            if MARKER in result.stderr:
                failures.append("%s created an OpenGL context" % name)
        control = run_guarded(strata, guard, ["run", "blank", "--headless", "--ticks", "1", "--dump-frame", frame])
        if control.returncode != 0:
            failures.append("frame run exited with %d" % control.returncode)
        if MARKER not in control.stderr:
            failures.append("guard did not observe the context created for a requested frame")
        if not os.path.exists(frame):
            failures.append("frame run did not write the frame")
    for failure in failures:
        print(failure)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
