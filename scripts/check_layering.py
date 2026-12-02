#!/usr/bin/env python3
import argparse
import re
import sys
from pathlib import Path

MODULE_ORDER = ["core", "jobs", "ecs", "sim", "net", "render", "studio", "baseline", "samples"]
MODULE_DIRS = {
    "core": "engine/core",
    "jobs": "engine/jobs",
    "ecs": "engine/ecs",
    "sim": "engine/sim",
    "net": "engine/net",
    "render": "engine/render",
    "studio": "engine/studio",
    "baseline": "baseline",
    "samples": "samples",
}
ALLOWED_BASELINE = {"core", "jobs", "ecs", "sim"}
SFML_MODULES = {"render", "studio"}
IMGUI_MODULES = {"studio"}
SOURCE_SUFFIXES = {".h", ".hpp", ".cpp", ".cc", ".c"}
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.MULTILINE)
BUILTIN_MATH_NAMES = "sin|cos|tan|asin|acos|atan|atan2|sqrt|pow|exp|log|log2|log10|hypot|cbrt|sinh|cosh|tanh"
MATH_NAMES = (
    "sin|cos|tan|asin|acos|atan2|atan|sqrt|cbrt|pow|exp2|expm1|exp|log10|log2|log1p|log|fmod|remainder"
    "|hypot|lgamma|tgamma|erfc|erf|fma"
)
FORBIDDEN_MATH = re.compile(
    r"(?<![\w.>:])(?:::)?(?:std::)?(?:%s)[fl]?\s*\(|\b__builtin_(?:%s)f?l?\b" % (MATH_NAMES, BUILTIN_MATH_NAMES)
)
NON_TYPE_KEYWORDS = {"return", "case", "else", "throw", "co_return", "co_yield", "do", "not", "and", "or", "sizeof", "typeof", "decltype"}
FLOATING_POINT_CONTROL = re.compile(r"#\s*pragma\s+clang\s+fp\b|#\s*pragma\s+STDC\s+FP_CONTRACT\b|\b__builtin_fma")
RANDOM_INCLUDES = {"random"}
RANDOM_CALLS = re.compile(
    r"\bstd::(?:random_device|mt19937(?:_64)?|minstd_rand0?|ranlux\w*|knuth_b|default_random_engine"
    r"|\w+_distribution|seed_seq|rand|srand)\b"
    r"|(?<![\w.>:])(?:::)?s?rand\s*\("
)
MATH_WRAPPER_FILES = {
    "engine/core/src/math_functions.cpp",
    "engine/core/include/strata/core/math_functions.h",
}
FUSED_REFERENCE_FILES = {
    "tests/test_determinism_rules.cpp",
}
MATH_SCAN_DIRECTORIES = ["engine", "baseline", "samples", "app", "tests", "bench"]
SIMULATION_DIRECTORIES = ["engine/ecs", "engine/sim", "engine/net", "samples", "baseline"]
RANDOM_DIRECTORIES = SIMULATION_DIRECTORIES + ["engine/core"]
FLOATING_POINT_DIRECTORIES = ["engine", "baseline", "samples", "app", "tests", "bench"]
CLOCK_INCLUDES = {"chrono", "ctime", "time.h", "sys/time.h", "mach/mach_time.h", "strata/core/stopwatch.h"}
CLOCK_CALLS = re.compile(
    r"\bstd::chrono\b|\b(?:steady_clock|system_clock|high_resolution_clock|mach_absolute_time|clock_gettime"
    r"|gettimeofday|timestamp_ns|Stopwatch)\b|\bstd::time\s*\("
)
CLOCK_ALLOWED_FILES = {
    "engine/sim/src/bench_runner.cpp",
    "engine/ecs/src/scheduler.cpp",
}
UNORDERED_CONTAINER = re.compile(r"\bstd::unordered_(?:multi)?(?:map|set)\b")
POINTER_KEYED_CONTAINER = re.compile(
    r"\bstd::(?:multi)?(?:map|set)\s*<\s*(?:const\s+)?[\w:]+(?:\s*<[^<>]*>)?\s*(?:const\s*)?\*"
    r"|\bstd::less\s*<[^<>]*\*\s*>"
)


def allowed_internal(module):
    if module == "baseline":
        return ALLOWED_BASELINE | {"baseline"}
    if module == "samples":
        return set(MODULE_ORDER)
    index = MODULE_ORDER.index(module)
    return set(MODULE_ORDER[: index + 1])


def is_graphics_header(header):
    return (
        header.startswith("SFML/")
        or header.startswith("OpenGL/")
        or header.startswith("GL/")
        or header.startswith("GLES")
        or header.startswith("imgui-SFML")
    )


def is_ui_header(header):
    return header.startswith("imgui") or header.startswith("implot")


def violations_for(module, directory):
    found = []
    allowed = allowed_internal(module)
    for path in sorted(directory.rglob("*")):
        if path.suffix not in SOURCE_SUFFIXES or not path.is_file():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in INCLUDE.finditer(text):
            header = match.group(1)
            line = text.count("\n", 0, match.start()) + 1
            where = "%s:%d" % (path, line)
            if is_graphics_header(header) and module not in SFML_MODULES:
                found.append("%s: %s includes graphics header %s" % (where, module, header))
            if is_ui_header(header) and module not in IMGUI_MODULES:
                found.append("%s: %s includes UI header %s" % (where, module, header))
            parts = header.split("/")
            if len(parts) >= 3 and parts[0] == "strata" and parts[1] in MODULE_ORDER:
                if parts[1] not in allowed:
                    found.append("%s: %s includes higher module header %s" % (where, module, header))
    return found


def blank_literals(text):
    out = []
    index = 0
    length = len(text)
    while index < length:
        char = text[index]
        if text.startswith("//", index):
            end = text.find("\n", index)
            end = length if end == -1 else end
            out.append(" " * (end - index))
            index = end
        elif text.startswith("/*", index):
            end = text.find("*/", index + 2)
            end = length if end == -1 else end + 2
            out.append("".join(c if c == "\n" else " " for c in text[index:end]))
            index = end
        elif char == '"' or (char == "'" and not (index > 0 and text[index - 1].isalnum())):
            end = index + 1
            while end < length and text[end] != char and text[end] != "\n":
                end += 2 if text[end] == "\\" else 1
            end = min(end + 1, length)
            out.append(char + " " * (end - index - 2) + char if end - index >= 2 else char)
            index = end
        else:
            out.append(char)
            index += 1
    return "".join(out)


def is_declaration(cleaned, match):
    if "::" in match.group(0) or match.group(0).startswith("__builtin_"):
        return False
    before = cleaned[: match.start()].rstrip()
    word = re.search(r"[A-Za-z_]\w*$", before)
    return word is not None and word.group(0) not in NON_TYPE_KEYWORDS


def math_hits(text):
    cleaned = blank_literals(text)
    return [
        (cleaned.count("\n", 0, match.start()) + 1, match.group(0))
        for match in FORBIDDEN_MATH.finditer(cleaned)
        if not is_declaration(cleaned, match)
    ]


def math_violations(root):
    found = []
    for relative in MATH_SCAN_DIRECTORIES:
        directory = root / relative
        if not directory.is_dir():
            continue
        for path in sorted(directory.rglob("*")):
            if path.suffix not in SOURCE_SUFFIXES or not path.is_file():
                continue
            key = path.relative_to(root).as_posix()
            if key in MATH_WRAPPER_FILES:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for line, name in math_hits(text):
                if key in FUSED_REFERENCE_FILES and "fma" in name:
                    continue
                found.append("%s:%d: %s calls the math library directly; use strata/core/math_functions.h" % (path, line, name.strip()))
    return found


def source_files(root, relatives):
    for relative in relatives:
        directory = root / relative
        if not directory.is_dir():
            continue
        for path in sorted(directory.rglob("*")):
            if path.suffix in SOURCE_SUFFIXES and path.is_file():
                yield path


def clock_violations(root):
    found = []
    for path in source_files(root, SIMULATION_DIRECTORIES):
        key = path.relative_to(root).as_posix()
        if key in CLOCK_ALLOWED_FILES:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in INCLUDE.finditer(text):
            if match.group(1) in CLOCK_INCLUDES:
                line = text.count("\n", 0, match.start()) + 1
                found.append("%s:%d: simulation code includes clock header %s (determinism rule 1)" % (path, line, match.group(1)))
        for match in CLOCK_CALLS.finditer(text):
            line = text.count("\n", 0, match.start()) + 1
            found.append("%s:%d: simulation code reads a clock through %s (determinism rule 1)" % (path, line, match.group(0)))
    return found


def random_violations(root):
    found = []
    for path in source_files(root, RANDOM_DIRECTORIES):
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in INCLUDE.finditer(text):
            if match.group(1) in RANDOM_INCLUDES:
                line = text.count("\n", 0, match.start()) + 1
                found.append("%s:%d: includes <random> (determinism rule 6)" % (path, line))
        cleaned = blank_literals(text)
        for match in RANDOM_CALLS.finditer(cleaned):
            line = cleaned.count("\n", 0, match.start()) + 1
            found.append("%s:%d: %s is not allowed, use Pcg32 (determinism rule 6)" % (path, line, match.group(0).strip()))
    return found


def floating_point_violations(root):
    found = []
    for path in source_files(root, FLOATING_POINT_DIRECTORIES):
        cleaned = blank_literals(path.read_text(encoding="utf-8", errors="replace"))
        for match in FLOATING_POINT_CONTROL.finditer(cleaned):
            line = cleaned.count("\n", 0, match.start()) + 1
            found.append("%s:%d: %s changes floating-point contraction (determinism rule 9)" % (path, line, match.group(0).strip()))
    return found


def ordering_violations(root):
    found = []
    for path in source_files(root, SIMULATION_DIRECTORIES):
        text = path.read_text(encoding="utf-8", errors="replace")
        for pattern, reason in (
            (UNORDERED_CONTAINER, "iterates in hash order"),
            (POINTER_KEYED_CONTAINER, "orders by pointer value"),
        ):
            for match in pattern.finditer(text):
                line = text.count("\n", 0, match.start()) + 1
                found.append("%s:%d: %s %s (determinism rule 2)" % (path, line, match.group(0).strip(), reason))
    return found


def determinism_self_test():
    import tempfile

    with tempfile.TemporaryDirectory() as name:
        root = Path(name)
        for relative in ("engine/sim/src", "engine/ecs/src", "engine/render/src"):
            (root / relative).mkdir(parents=True)
        (root / "engine" / "sim" / "src" / "clock.cpp").write_text(
            "#include <chrono>\nauto t = std::chrono::steady_clock::now();\n"
        )
        (root / "engine" / "sim" / "src" / "bench_runner.cpp").write_text("#include <chrono>\n")
        (root / "engine" / "render" / "src" / "frame.cpp").write_text("#include <chrono>\n")
        (root / "engine" / "ecs" / "src" / "maps.cpp").write_text(
            "std::unordered_map<int, int> a;\nstd::map<const Node*, int> b;\nstd::set<Node *> c;\n"
            "std::map<std::uint32_t, int> fine;\nstd::vector<Node*> fine_too;\n"
        )
        clocks = clock_violations(root)
        orders = ordering_violations(root)
        if len(clocks) != 3 or any("clock.cpp" not in entry for entry in clocks):
            print("determinism self-test failed on clocks: %r" % clocks)
            return 1
        if len(orders) != 3 or any("maps.cpp" not in entry for entry in orders):
            print("determinism self-test failed on containers: %r" % orders)
            return 1
    return 0


MATH_MATCHES = [
    "float a = sqrt(x);",
    "float a = sin(x);",
    "float a = cos (x);",
    "float a = ::sinf(x);",
    "float a = std::fmod(x, y);",
    "float a = std::exp2(x);",
    "float a = std::lgamma(x);",
    "float a = ::std::sin(x);",
    "float a = powf(x, x);",
    "float a = tgammal(x) + erfc(x) + remainderf(x, y) + hypot(x, y) + cbrt(x) + expm1(x) + log1p(x) + fma(x, x, x);",
    "return atan2f(y, x);",
    "if (x) return sqrt(y);",
    "float a = 2.0F * sqrt(x);",
]
MATH_NON_MATCHES = [
    "float a = math::sin(x);",
    "float a = ::strata::core::math::sin(x);",
    "float a = body.sin(x);",
    "float a = body->sqrt(x);",
    "float a = other::cos(x);",
    "float a = sinus(x);",
    "float a = my_sin(x);",
    'const char* a = "sqrt(x)";',
    "float a = x; // sin(x)",
    "float a = sin;",
    "float sin(float x);",
    "LogBuffer log(2);",
]
RANDOM_MATCHES = [
    "std::random_device device;",
    "int a = rand();",
    "int a = ::rand ();",
    "srand(1);",
    "std::mt19937 engine;",
    "std::mt19937_64 engine;",
    "std::uniform_real_distribution<float> d;",
    "std::normal_distribution<float> d;",
    "std::default_random_engine e;",
]
RANDOM_NON_MATCHES = [
    "Pcg32 rng(1, 2);",
    "int a = brand();",
    "int a = rng.rand();",
    "int a = operand(1);",
    'const char* a = "std::mt19937";',
]
FLOATING_POINT_MATCHES = [
    "#pragma clang fp contract(fast)",
    "#  pragma STDC FP_CONTRACT ON",
    "float a = __builtin_fmaf(x, y, z);",
]
FLOATING_POINT_NON_MATCHES = [
    "#pragma once",
    "#pragma clang diagnostic push",
    'const char* a = "#pragma clang fp";',
]


def pattern_self_test():
    for line in MATH_MATCHES:
        if not math_hits(line + "\n"):
            print("self-test failed: math pattern missed %r" % line)
            return 1
    for line in MATH_NON_MATCHES:
        if math_hits(line + "\n"):
            print("self-test failed: math pattern flagged %r" % line)
            return 1
    for line in RANDOM_MATCHES:
        if not RANDOM_CALLS.search(blank_literals(line)):
            print("self-test failed: random pattern missed %r" % line)
            return 1
    for line in RANDOM_NON_MATCHES:
        if RANDOM_CALLS.search(blank_literals(line)):
            print("self-test failed: random pattern flagged %r" % line)
            return 1
    for line in FLOATING_POINT_MATCHES:
        if not FLOATING_POINT_CONTROL.search(blank_literals(line)):
            print("self-test failed: floating-point pattern missed %r" % line)
            return 1
    for line in FLOATING_POINT_NON_MATCHES:
        if FLOATING_POINT_CONTROL.search(blank_literals(line)):
            print("self-test failed: floating-point pattern flagged %r" % line)
            return 1
    return 0


def directory_self_test():
    import tempfile

    with tempfile.TemporaryDirectory() as name:
        root = Path(name)
        for relative in ("samples/src", "baseline", "engine/core/src", "engine/render/src"):
            (root / relative).mkdir(parents=True)
        (root / "samples" / "src" / "a.cpp").write_text(
            "#include <chrono>\n#include <random>\nstd::unordered_set<int> s;\n#pragma clang fp contract(fast)\n"
        )
        (root / "baseline" / "b.cpp").write_text("auto t = std::chrono::steady_clock::now();\nstd::unordered_map<int, int> m;\n")
        (root / "engine" / "core" / "src" / "c.cpp").write_text("std::mt19937 e;\n")
        (root / "engine" / "render" / "src" / "d.cpp").write_text("#include <chrono>\n#include <random>\nstd::unordered_map<int, int> m;\n")
        counts = (
            len(clock_violations(root)),
            len(ordering_violations(root)),
            len(random_violations(root)),
            len(floating_point_violations(root)),
        )
        if counts != (3, 2, 2, 1):
            print("self-test failed on directory coverage: %r" % (counts,))
            return 1
    return 0


def self_test():
    import tempfile

    if pattern_self_test() != 0 or directory_self_test() != 0:
        return 1

    with tempfile.TemporaryDirectory() as name:
        root = Path(name)
        (root / "engine" / "sim").mkdir(parents=True)
        (root / "engine" / "core" / "src").mkdir(parents=True)
        (root / "engine" / "sim" / "bad.cpp").write_text("float f(float x) { return std::sqrt(x) + sinf(x); }\n")
        (root / "engine" / "sim" / "good.cpp").write_text("float g(float x) { return math::sqrt(x) + ::strata::core::math::sin(x); }\n")
        (root / "engine" / "core" / "src" / "math_functions.cpp").write_text("float h(float x) { return std::sin(x); }\n")
        found = math_violations(root)
        if len(found) != 2 or any("bad.cpp" not in entry for entry in found):
            print("self-test failed: %r" % found)
            return 1
    if determinism_self_test() != 0:
        return 1
    print("layering self-test ok")
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    root = Path(args.root)
    problems = []
    for module, relative in MODULE_DIRS.items():
        directory = root / relative
        if directory.is_dir():
            problems.extend(violations_for(module, directory))
    problems.extend(math_violations(root))
    problems.extend(clock_violations(root))
    problems.extend(ordering_violations(root))
    problems.extend(random_violations(root))
    problems.extend(floating_point_violations(root))
    for problem in problems:
        print(problem)
    if problems:
        return 1
    print("layering ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
