#!/usr/bin/env python3
import argparse
import io
import re
import sys
import tempfile
import tokenize
from pathlib import Path

SCAN_DIRECTORIES = ["engine", "baseline", "samples", "app", "tests", "bench", "scripts", "cmake"]
SCAN_FILES = ["CMakeLists.txt", "CMakePresets.json", ".clang-format"]
SKIP_DIRECTORIES = {"build", "_deps", "results", ".git", ".venv", "__pycache__", "out"}
C_SUFFIXES = {".c", ".h", ".hpp", ".hh", ".cc", ".cpp", ".cxx", ".inl", ".m", ".mm"}
RAW_PREFIXES = {"R", "LR", "uR", "UR", "u8R"}
HEREDOC = re.compile(r"<<(-?)[ \t]*(['\"]?)([A-Za-z_][A-Za-z0-9_]*)\2")
BRACKET_OPEN = re.compile(r"\[(=*)\[")
SYSTEM_INCLUDE = re.compile(r"#[ \t]*(?:include|import|include_next)[ \t]*<[^>\n]*>")


def is_identifier_char(char):
    return char.isalnum() or char == "_"


def skip_to_line_end(text, index):
    end = text.find("\n", index)
    return len(text) if end == -1 else end


def scan_c(text):
    hits = []
    index = 0
    length = len(text)
    line = 1
    while index < length:
        char = text[index]
        if char == "\n":
            line += 1
            index += 1
        elif text.startswith("//", index):
            hits.append(line)
            while True:
                end = skip_to_line_end(text, index)
                continued = end > index and text[end - 1] == "\\"
                index = end
                if continued and index < length:
                    line += 1
                    index += 1
                else:
                    break
        elif text.startswith("/*", index):
            hits.append(line)
            end = text.find("*/", index + 2)
            end = length if end == -1 else end + 2
            line += text.count("\n", index, end)
            index = end
        elif char == '"':
            start = index
            while start > 0 and is_identifier_char(text[start - 1]):
                start -= 1
            if text[start:index] in RAW_PREFIXES:
                index, line = skip_raw_string(text, index, line)
            else:
                index, line = skip_quoted(text, index, line, '"')
        elif char == "'":
            index, line = skip_quoted(text, index, line, "'")
        elif char == "#":
            match = SYSTEM_INCLUDE.match(text, index)
            index = match.end() if match else index + 1
        elif char.isdigit() or (char == "." and index + 1 < length and text[index + 1].isdigit()):
            index = skip_number(text, index)
        elif is_identifier_char(char):
            while index < length and is_identifier_char(text[index]):
                index += 1
        else:
            index += 1
    return hits


def skip_number(text, index):
    length = len(text)
    while index < length:
        char = text[index]
        if char.isalnum() or char in "_.":
            index += 1
        elif char == "'" and index + 1 < length and text[index + 1].isalnum():
            index += 1
        elif char in "+-" and text[index - 1] in "eEpP":
            index += 1
        else:
            break
    return index


def skip_quoted(text, index, line, quote):
    length = len(text)
    index += 1
    while index < length:
        char = text[index]
        if char == "\\":
            if index + 1 < length and text[index + 1] == "\n":
                line += 1
            index += 2
        elif char == quote:
            return index + 1, line
        elif char == "\n":
            return index, line
        else:
            index += 1
    return length, line


def skip_raw_string(text, index, line):
    open_paren = text.find("(", index)
    if open_paren == -1 or open_paren - index > 17:
        return index + 1, line
    closing = ")" + text[index + 1 : open_paren] + '"'
    end = text.find(closing, open_paren)
    end = len(text) if end == -1 else end + len(closing)
    line += text.count("\n", index, end)
    return end, line


def scan_cmake(text):
    hits = []
    index = 0
    length = len(text)
    line = 1

    def at_token_start(position):
        return position == 0 or text[position - 1] in " \t\r\n()"

    while index < length:
        char = text[index]
        if char == "\n":
            line += 1
            index += 1
        elif char == "\\":
            if index + 1 < length and text[index + 1] == "\n":
                line += 1
            index += 2
        elif char == '"':
            index, line = skip_quoted(text, index, line, '"')
        elif char == "[" and at_token_start(index) and BRACKET_OPEN.match(text, index):
            index, line = skip_bracket(text, index, line)
        elif char == "#":
            if at_token_start(index):
                hits.append(line)
                if text.startswith("#[", index) and BRACKET_OPEN.match(text, index + 1):
                    index, line = skip_bracket(text, index + 1, line)
                else:
                    index = skip_to_line_end(text, index)
            else:
                index += 1
        else:
            index += 1
    return hits


def skip_bracket(text, index, line):
    match = BRACKET_OPEN.match(text, index)
    closing = "]" + match.group(1) + "]"
    end = text.find(closing, match.end())
    end = len(text) if end == -1 else end + len(closing)
    line += text.count("\n", index, end)
    return end, line


def scan_shell(text):
    hits = []
    index = 0
    length = len(text)
    line = 1
    pending = []
    while index < length:
        char = text[index]
        if char == "\n":
            line += 1
            index += 1
            for strip_tabs, delimiter in pending:
                index, line = skip_heredoc_body(text, index, line, strip_tabs, delimiter)
            pending = []
        elif char == "\\":
            if index + 1 < length and text[index + 1] == "\n":
                line += 1
            index += 2
        elif char == "'":
            end = text.find("'", index + 1)
            end = length if end == -1 else end + 1
            line += text.count("\n", index, end)
            index = end
        elif char == '"':
            index, line = skip_double_quoted(text, index, line)
        elif char == "$" and text.startswith("$'", index):
            index, line = skip_ansi_quoted(text, index + 1, line)
        elif char == "#":
            if index == 0 or text[index - 1] in " \t\n;&|()":
                hits.append(line)
                index = skip_to_line_end(text, index)
            else:
                index += 1
        elif char == "<" and text.startswith("<<", index) and not text.startswith("<<<", index):
            match = HEREDOC.match(text, index)
            if match:
                pending.append((match.group(1) == "-", match.group(3)))
                index = match.end()
            else:
                index += 2
        else:
            index += 1
    return hits


def skip_double_quoted(text, index, line):
    length = len(text)
    index += 1
    while index < length:
        char = text[index]
        if char == "\\":
            if index + 1 < length and text[index + 1] == "\n":
                line += 1
            index += 2
        elif char == '"':
            return index + 1, line
        else:
            if char == "\n":
                line += 1
            index += 1
    return length, line


def skip_ansi_quoted(text, index, line):
    length = len(text)
    index += 1
    while index < length:
        char = text[index]
        if char == "\\":
            index += 2
        elif char == "'":
            return index + 1, line
        else:
            if char == "\n":
                line += 1
            index += 1
    return length, line


def skip_heredoc_body(text, index, line, strip_tabs, delimiter):
    length = len(text)
    while index < length:
        end = skip_to_line_end(text, index)
        current = text[index:end]
        if strip_tabs:
            current = current.lstrip("\t")
        index = min(end + 1, length)
        line += 1
        if current == delimiter:
            break
    return index, line


def scan_json(text):
    hits = []
    index = 0
    length = len(text)
    line = 1
    while index < length:
        char = text[index]
        if char == "\n":
            line += 1
            index += 1
        elif char == '"':
            index, line = skip_quoted(text, index, line, '"')
        elif text.startswith("//", index):
            hits.append(line)
            index = skip_to_line_end(text, index)
        elif text.startswith("/*", index):
            hits.append(line)
            end = text.find("*/", index + 2)
            end = length if end == -1 else end + 2
            line += text.count("\n", index, end)
            index = end
        else:
            index += 1
    return hits


def scan_yaml(text):
    hits = []
    for number, content in enumerate(text.split("\n"), start=1):
        quote = None
        position = 0
        while position < len(content):
            char = content[position]
            if quote is None:
                if char in "'\"":
                    quote = char
                elif char == "#" and (position == 0 or content[position - 1] in " \t"):
                    hits.append(number)
                    break
            elif quote == '"' and char == "\\":
                position += 1
            elif char == quote:
                quote = None
            position += 1
    return hits


def scan_python(text):
    hits = []
    try:
        for token in tokenize.generate_tokens(io.StringIO(text).readline):
            if token.type == tokenize.COMMENT:
                hits.append(token.start[0])
    except (tokenize.TokenError, IndentationError, SyntaxError):
        hits.append(0)
    return hits


def classify(path, first_line):
    name = path.name
    if name.endswith(".in"):
        name = name[:-3]
    suffix = Path(name).suffix
    if name == "CMakeLists.txt" or suffix == ".cmake":
        return "cmake"
    if suffix == ".py":
        return "python"
    if suffix in {".sh", ".bash"}:
        return "shell"
    if suffix == ".json":
        return "json"
    if suffix in {".yml", ".yaml"} or name == ".clang-format":
        return "yaml"
    if suffix in C_SUFFIXES:
        return "c"
    if first_line.startswith("#!"):
        if "python" in first_line:
            return "python"
        if "sh" in first_line:
            return "shell"
    return None


SCANNERS = {
    "c": scan_c,
    "cmake": scan_cmake,
    "shell": scan_shell,
    "json": scan_json,
    "yaml": scan_yaml,
    "python": scan_python,
}


BINARY_SUFFIXES = {".png", ".ttf", ".jpg", ".jpeg", ".ico"}


def scan_file(path):
    if path.suffix.lower() in BINARY_SUFFIXES:
        return None, []
    try:
        text = path.read_text(encoding="utf-8")
    except UnicodeDecodeError:
        return None, [0]
    first_line = text.split("\n", 1)[0]
    kind = classify(path, first_line)
    if kind is None:
        return None, []
    if first_line.startswith("#!"):
        text = text[len(first_line) :]
    return kind, SCANNERS[kind](text)


def project_files(root):
    for name in SCAN_FILES:
        candidate = root / name
        if candidate.is_file():
            yield candidate
    for directory in SCAN_DIRECTORIES:
        base = root / directory
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            relative_parts = path.relative_to(root).parts
            if any(part in SKIP_DIRECTORIES for part in relative_parts):
                continue
            if path.is_file():
                yield path


def lint(paths, root):
    total = 0
    for path in paths:
        kind, hits = scan_file(path)
        for line in hits:
            print("%s:%d: comment found" % (path.relative_to(root), line))
            total += 1
    return total


POSITIVE_FIXTURES = {
    "line.cpp": ("int x;\n// note\n", [2]),
    "block.cpp": ("int x; /* note */\n", [1]),
    "multi.cpp": ("/*\nline\n*/\nint x; // tail\n", [1, 4]),
    "after_char.cpp": ("char c = '\"'; // tail\n", [1]),
    "continued.cpp": ("int x; // a \\\ncontinued\nint y; // b\n", [1, 3]),
    "py.py": ("x = 1  # note\n", [1]),
    "py_full.py": ("# leading\nx = 1\n", [1]),
    "py_shebang_line2.py": ("x = 1\n#!/usr/bin/env python3\n", [2]),
    "cm.cmake": ("set(a b) # note\n", [1]),
    "CMakeLists.txt": ("# top\nproject(x)\n", [1]),
    "bracket.cmake": ("#[[ note\nmore ]]\nset(a b)\n", [1]),
    "sh.sh": ("echo hi # note\n", [1]),
    "sh_full.sh": ("echo hi\n# note\n", [2]),
    "sh_shebang_line2.sh": ("echo hi\n#!/bin/sh\n", [2]),
    "after_heredoc.sh": ("cat <<EOF\n# data\nEOF\n# real\n", [4]),
    "j.json": ('{"a": 1 // note\n}\n', [1]),
    "jb.json": ('{"a": 1 /* note */}\n', [1]),
    "y.yaml": ("a: 1 # note\n", [1]),
    ".clang-format": ("# note\nBasedOnStyle: LLVM\n", [1]),
}

NEGATIVE_FIXTURES = {
    "string.cpp": 'const char* a = "// not a comment";\nconst char* b = "/* nor this */";\n',
    "raw.cpp": 'auto r = R"x(// text /* more\n# stuff )x";\nint y;\n',
    "raw_prefixed.cpp": 'auto r = u8R"(// text)";\n',
    "char.cpp": "char a = '/';\nchar b = '\\'';\nchar c = '\"';\n",
    "separator.cpp": "int n = 1'000'000;\nunsigned m = 0xFF'FF;\nint z = 1; int q = 2;\n",
    "include.cpp": "#include <a//b>\nint x;\n",
    "division.cpp": "int a = 4 / 2;\nint b = a / 1;\n",
    "continued_string.cpp": 'const char* a = "x \\\n// y";\n',
    "py_ok.py": "#!/usr/bin/env python3\ns = '# not'\nt = \"# not\"\nu = '''#\n#'''\n",
    "cm_ok.cmake": 'set(a "x # y")\nset(b [[ # z ]])\nset(c a#b)\nset(d "$<IF:1,#,x>")\n',
    "CMakeLists.txt": 'add_executable(x main.cpp)\nmessage("# not")\n',
    "sh_ok.sh": "#!/usr/bin/env bash\necho \"a # b\"\necho $#\necho ${#x}\necho 'it # is'\n"
    "cat <<EOF\n# heredoc\nEOF\necho ${x#pat}\necho $'a#b'\n",
    "sh_heredoc_dash.sh": "cat <<-'END'\n\t# data\n\tEND\necho done\n",
    "j_ok.json": '{"url": "http://example.com", "glob": "/* x */"}\n',
    "y_ok.yaml": 'a: "x # y"\nb: \'p # q\'\nc: a#b\n',
}


def self_test():
    failures = 0
    with tempfile.TemporaryDirectory() as directory:
        base = Path(directory)
        for index, (name, (content, expected)) in enumerate(POSITIVE_FIXTURES.items()):
            folder = base / ("positive%d" % index)
            folder.mkdir()
            path = folder / name
            path.write_text(content, encoding="utf-8")
            _, hits = scan_file(path)
            if hits != expected:
                print("FAIL positive %s: expected %s got %s" % (name, expected, hits))
                failures += 1
        for index, (name, content) in enumerate(NEGATIVE_FIXTURES.items()):
            folder = base / ("negative%d" % index)
            folder.mkdir()
            path = folder / name
            path.write_text(content, encoding="utf-8")
            _, hits = scan_file(path)
            if hits:
                print("FAIL negative %s: unexpected hits %s" % (name, hits))
                failures += 1
    if failures:
        return 1
    print("self-test ok: %d positive, %d negative" % (len(POSITIVE_FIXTURES), len(NEGATIVE_FIXTURES)))
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    root = Path(args.root).resolve()
    total = lint(project_files(root), root)
    if total:
        print("%d comment(s) found" % total)
        return 1
    print("no comments found")
    return 0


if __name__ == "__main__":
    sys.exit(main())
