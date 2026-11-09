#!/usr/bin/env bash
# Run clang-tidy (.clang-tidy at the repo root) over the mod's own sources.
# Uses the clang-tidy on PATH (override with CLANG_TIDY).
#   scripts/tidy.sh                 all sources
#   scripts/tidy.sh touch           only files matching the regex "touch"
#   scripts/tidy.sh '' -fix         extra args go to run-clang-tidy
# Needs a configured build dir (default: build, override with BUILD_DIR).
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="${BUILD_DIR:-$root/build}"
tidy="${CLANG_TIDY:-$(command -v clang-tidy || true)}"
[[ -x "$tidy" ]] || { echo "clang-tidy not found (set CLANG_TIDY)" >&2; exit 1; }

runner="$(command -v run-clang-tidy || true)"
if [[ -z "$runner" ]] && command -v brew >/dev/null; then
    runner="$(brew --prefix llvm)/bin/run-clang-tidy"
fi
[[ -x "$runner" ]] || { echo "run-clang-tidy not found (brew install llvm)" >&2; exit 1; }

[[ -f "$build/compile_commands.json" ]] || { echo "no compile_commands.json in $build" >&2; exit 1; }

filter="${1:-}"
shift || true
exec "$runner" -quiet -p "$build" -clang-tidy-binary "$tidy" "$@" \
    "$root/src/.*${filter}.*\.cpp$"
