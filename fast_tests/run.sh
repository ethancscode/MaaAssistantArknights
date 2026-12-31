#!/usr/bin/env bash
# Builds each fast_tests/test_*.cpp with the FastBattle sources and runs it.
# Set CXX to use a compiler other than g++, TEST_TIMEOUT to change the seconds
# each test may run.
set -u
shopt -s nullglob

cd "$(dirname "${BASH_SOURCE[0]}")/.." || exit 1
CXX=${CXX:-g++}
limit=${TEST_TIMEOUT:-60}

# Windows has an unrelated timeout.exe, so take only the GNU one. Look before PATH
# changes below.
timeout_cmd=
while IFS= read -r candidate; do
    if "$candidate" --version 2>/dev/null </dev/null | grep -q 'GNU coreutils'; then
        timeout_cmd=$candidate
        break
    fi
done < <(type -aP timeout)

# Git Bash puts its own, older libstdc++ ahead of the compiler's on PATH.
if compiler=$(command -v "$CXX"); then
    PATH="$(dirname "$compiler"):$PATH"
fi

out=$(mktemp -d) || exit 1
trap 'rm -rf "$out"' EXIT

tests=(fast_tests/test_*.cpp)
sources=(src/MaaCore/FastBattle/*.cpp)
if ((${#tests[@]} == 0)); then
    echo "no tests found" >&2
    echo "0 passed, 0 failed"
    exit 1
fi

jobs=$(nproc 2>/dev/null || echo 2)
((jobs > 8)) && jobs=8

# Compile in parallel; each test keeps its own log so the messages do not interleave.
for test in "${tests[@]}"; do
    while (($(jobs -rp | wc -l) >= jobs)); do
        wait -n
    done
    name=$(basename "$test" .cpp)
    {
        "$CXX" -std=c++20 -Wall -Wextra -Werror -I src/MaaCore \
            "$test" ${sources[@]+"${sources[@]}"} -o "$out/$name" >"$out/$name.log" 2>&1 &&
            touch "$out/$name.built"
    } &
done
wait

passed=0
failed=0
for test in "${tests[@]}"; do
    name=$(basename "$test" .cpp)
    echo "== $name"
    cat "$out/$name.log"
    if [[ ! -e "$out/$name.built" ]]; then
        echo "FAILED to compile: $name"
        ((failed += 1))
        continue
    fi
    if [[ -n $timeout_cmd ]]; then
        "$timeout_cmd" -k 5 "$limit" "$out/$name"
    else
        "$out/$name"
    fi
    status=$?
    if [[ -n $timeout_cmd ]] && ((status == 124 || status == 137)); then
        echo "FAILED (timed out after ${limit}s): $name"
        ((failed += 1))
    elif ((status != 0)); then
        echo "FAILED (exit $status): $name"
        ((failed += 1))
    else
        ((passed += 1))
    fi
done

echo "$passed passed, $failed failed"
((failed == 0))
