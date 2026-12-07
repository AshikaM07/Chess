#!/usr/bin/env bash
# Frame sizes of the search's functions in the debug APK's engine (compiled
# with -fstack-usage, engine/CMakeLists.txt PLY_STACK_PROBE), per ABI: the
# recursion (alphaBetaRec, quiescence), then the 15 largest frames.
# Clang's .su lines: "file:line:col:function<TAB>bytes<TAB>static|dynamic".
set -u
for abi in x86_64 arm64-v8a; do
    files=$(find android/app/.cxx -path "*/$abi/*" -name "*.su" 2>/dev/null)
    [ -z "$files" ] && { echo "== $abi: no .su files"; continue; }
    echo "== $abi: the recursion"
    cat $files | grep -E "alphaBetaRec|quiescence|searchRoot|think" | awk -F'\t' '{printf "%8s %-8s %s\n", $2, $3, $1}'
    echo "== $abi: largest frames"
    cat $files | sort -t$'\t' -k2,2nr | head -15 | awk -F'\t' '{printf "%8s %-8s %s\n", $2, $3, $1}'
done
