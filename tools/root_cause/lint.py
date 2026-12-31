"""Flag this fork's changes that hide a problem instead of fixing its cause.

Checks only what the fork adds on top of the newest upstream release it contains:
  - code: swallowed errors, silenced checks, skipped tests, fixed waits, admitted workarounds
  - commits: every fix must have a "Root cause: ..." line in its message
When a flagged line really is the right fix, say why on that line or the one above:
  root-cause: <reason>
"""

import argparse
import os
import re
import subprocess
import sys

RULES = [
    ("swallowed error", re.compile(
        r"\bcatch\s*(?:\([^)]*\)\s*)?\{(?:\s|//[^\n]*|/\*.*?\*/)*\}"
        r"|\bexcept\b[^:\n]*:(?:\s|#[^\n]*)*(?:pass\b|\.\.\.)"
        r"|\|\|\s*(?:true\b|:(?=\s|$))"
        r"|continue-on-error:\s*true\b", re.S | re.M)),
    ("silenced check", re.compile(
        r"\bNOLINT|#\s*pragma\s+warning\s*\(?\s*disable|#\s*pragma\s+GCC\s+diagnostic\s+ignored"
        r"|#\s*noqa\b|#\s*type:\s*ignore|\bSuppressMessage\b|--no-verify\b")),
    ("skipped test", re.compile(
        r"\bunittest\.skip|\bskipTest\(|\bpytest\.mark\.(?:skip|xfail)|\bGTEST_SKIP\b|\bDISABLED_\w")),
    ("fixed wait", re.compile(
        r"\bsleep(?:_for|_until)?\s*\(|\bThread\.Sleep\b|\bTask\.Delay\b|^\s*sleep\s+[\d.$]", re.M)),
    ("admitted workaround", re.compile(
        r"\b(?:hack|fixme|work-?arounds?|work around|band-?aid|(?:temporary|quick) fix)\b", re.I)),
]
REASON = re.compile(r"root-cause:\s*\S.{9,}")
FIX = re.compile(r"(?:fix(?:e[sd])?|bugfix|hotfix|repair)\b|\w+(?:\([^)]*\))?!?:\s*fix", re.I)
CAUSE = re.compile(r"^Root cause:[ \t]*\S.{9,}", re.I | re.M)
CODE = (".h", ".hpp", ".c", ".cpp", ".cs", ".xaml", ".py", ".sh", ".ps1", ".bat", ".cmake",
        ".yml", ".yaml", "CMakeLists.txt")
OWN = "tools/root_cause/"  # these files must spell out the patterns they look for


def scan(text, added):
    """Return (line, rule, source) for each match touching an added line."""
    lines = text.splitlines()
    found = []
    for name, pattern in RULES:
        for match in pattern.finditer(text):
            start = match.start() + len(match.group()) - len(match.group().lstrip())
            first = text.count("\n", 0, start) + 1
            last = text.count("\n", 0, match.end()) + 1
            if added.isdisjoint(range(first, last + 1)):
                continue
            if any(REASON.search(line) for line in lines[max(first - 2, 0):last]):
                continue
            found.append((first, name, lines[first - 1].strip()))
    return sorted(found)


def added_lines(diff):
    """Map each file in a `git diff -U0` to its set of added line numbers."""
    files, current = {}, None
    in_header = False
    for line in diff.splitlines():
        if line.startswith("diff --git "):
            in_header = True
        elif in_header and line.startswith("+++ "):
            name = line[4:].rstrip("\t")
            current = None if name == "/dev/null" else files.setdefault(name[2:], set())
        elif line.startswith("@@ "):
            in_header = False
            start, count = re.match(r"@@ -\S+ \+(\d+)(?:,(\d+))? @@", line).groups()
            if current is not None:
                current.update(range(int(start), int(start) + int(count or 1)))
    return files


def lacks_cause(message):
    return bool(FIX.match(message)) and not CAUSE.search(message)


def git(*args):
    return subprocess.run(["git", "-c", "core.quotePath=false", *args], check=True,
                          stdout=subprocess.PIPE).stdout.decode("utf-8", errors="replace")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--base", help="compare with this commit (default: newest upstream tag)")
    args = parser.parse_args(argv)
    os.chdir(git("rev-parse", "--show-toplevel").strip())
    base = args.base or git("describe", "--tags", "--abbrev=0", "--match", "v*").strip()

    problems = []
    diff = git("diff", "-U0", "--no-ext-diff", "--no-color", "--src-prefix=a/", "--dst-prefix=b/",
               base, "--")
    for path, added in added_lines(diff).items():
        if path.endswith(CODE) and not path.startswith(OWN):
            with open(path, encoding="utf-8", errors="replace") as f:
                problems += [f"{path}:{line}: {name}: {source}"
                             for line, name, source in scan(f.read(), added)]
    for entry in git("log", "--no-merges", "--format=%h%x00%B%x01", f"{base}..HEAD").split("\x01"):
        sha, _, message = entry.strip().partition("\0")
        if lacks_cause(message):
            problems.append(f"commit {sha}: fix without a 'Root cause:' line: {message.splitlines()[0]}")

    print("\n".join(problems + [f"{len(problems)} problem(s) since {base}"]))
    if problems:
        print("Fix the cause. If a flagged line is the right fix, explain it with "
              "'root-cause: <reason>' on that line or the one above.")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
