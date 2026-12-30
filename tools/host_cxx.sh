#!/usr/bin/env bash
# Compiler call of tools/run_host_tests.sh that is left out when nothing changed since the last one: same command, same
# compiler, and neither a source file of the command nor a header it reads is newer than the program. Tests always run.
# FUEL_HOST_REBUILD=1 compiles everything.
# Many tests share sources: with several .cpp files each one becomes an object of its own (same flags), used again by every test
# with the same flags, FUEL_HOST_JOBS (default 4) at a time.
set -eu
root="$(cd "$(dirname "$0")/.." && pwd)"
cxx="${CXX:-$(command -v clang++ || echo g++)}" # g++ on a Linux without clang
out=""
sources=()
previous=""
for a in "$@"; do
    [ "$previous" = "-o" ] && out="$a"
    case "$a" in
    *.cpp)
        sources+=("$a")
        while read -r included; do sources+=("$(dirname "$a")/$included"); done \
            < <(sed -n 's/^ *#include "\([^"]*\.cpp\)".*/\1/p' "$a")
        ;;
    *.o) [ "$previous" = "-o" ] || sources+=("$a") ;;
    esac
    previous="$a"
done
[ -n "$out" ] && [ "${#sources[@]}" -gt 0 ] || exec "$cxx" "$@"

stamp="$out.cmd"
command="$("$cxx" --version | head -1) $cxx $*"
if [ "${FUEL_HOST_REBUILD:-0}" != 1 ] && [ -s "$out" ] && [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$command" ]; then
    # The compiler has listed what it read ($out.d); a file that is gone counts as changed. Without that list everything that is
    # no .cpp counts as a header.
    if [ -s "$out.d" ]; then
        read_files=("${sources[@]}")
        while read -r f; do read_files+=("$f"); done < <(sed -e 's/^[^ ]*: *//' -e 's/\\$//' "$out.d" | tr -s ' ' '\n' | sed '/^$/d' | sort -u)
        newer="$(find "${read_files[@]}" -newer "$stamp" -print 2>&1 || true)"
    else
        newer="$(find "${sources[@]}" -newer "$stamp" -print; find "$root/include" "$root/src" "$root/tests" -type f ! -name '*.cpp' -newer "$stamp" -print)"
    fi
    [ -z "$newer" ] && exit 0
fi
: >"$stamp" # not valid until the compiler has succeeded; its time is the start, so a change while compiling is not lost
start="$out.start"
: >"$start"
: >"$out.d"
units=()
flags=()
link=()
skip=0
for a in "$@"; do
    if [ "$skip" = 1 ]; then skip=0; continue; fi
    case "$a" in
    -o) skip=1 ;;
    -c) units=(); link=(); break ;;
    *.cpp) units+=("$a"); link+=("cpp:$a") ;;
    *.o) link+=("$a") ;;
    -l*) link+=("$a") ;; # for the linker only
    *) flags+=("$a"); link+=("$a") ;;
    esac
done
if [ "${#units[@]}" -gt 1 ]; then
    objects="$(dirname "$out")/objects/$(printf '%s ' "${flags[@]}" | shasum | cut -c1-10)"
    mkdir -p "$objects"
    object_of() { echo "$objects/$(basename "$1" .cpp)-$(printf '%s' "$1" | shasum | cut -c1-6).o"; }
    for u in "${units[@]}"; do printf '%s\0%s\0' "$u" "$(object_of "$u")"; done |
        xargs -0 -n 2 -P "${FUEL_HOST_JOBS:-4}" bash -c 'self="$1"; n="$2"; shift 2; flags=("${@:1:n}"); shift "$n"
            exec "$self" "${flags[@]}" -c "$1" -o "$2"' _ "$0" "${#flags[@]}" "${flags[@]}"
    for i in "${!link[@]}"; do case "${link[$i]}" in cpp:*) link[$i]="$(object_of "${link[$i]#cpp:}")" ;; esac; done
    "$cxx" "${link[@]}" -o "$out"
    for u in "${units[@]}"; do cat "$(object_of "$u").d"; done >"$out.d"
elif [[ " $* " == *".cpp "* ]]; then
    "$cxx" "$@" -MMD -MF "$out.d"
else
    "$cxx" "$@"
fi
printf '%s' "$command" >"$stamp"
touch -r "$start" "$stamp"
