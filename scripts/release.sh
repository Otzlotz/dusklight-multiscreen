#!/usr/bin/env bash
# Build the mod for this machine's platform and publish it as a GitHub release.
#
#   scripts/release.sh             build HEAD, tag it and publish the release with the .dusk
#   scripts/release.sh --dry-run   build and check only, publish nothing
#   scripts/release.sh --bundle F  publish the already built F (the CI's all-platform bundle)
#
# The tag is v<version in mod.json>-b<number of commits up to HEAD>, so every merge gets its own
# and running it twice on one commit replaces the file instead of making a second release.
#
# Needs CMake, Ninja, a C++20 compiler, python3 and a signed-in gh.
# RELEASE_CMAKE_ARGS adds configure arguments, for example
#   RELEASE_CMAKE_ARGS="-DDSC_TOUCHVEIL_LIBRARY=/path/to/libtouchveil.so"
set -euo pipefail
cd "$(dirname "$0")/.."

fail() { echo "error: $*" >&2; exit 1; }

dry_run=0
bundle=
while (( $# )); do
    case "$1" in
        --dry-run) dry_run=1 ;;
        --bundle) bundle=${2:-}; [[ -f "$bundle" ]] || fail "no such bundle: $bundle"; shift ;;
        *) fail "unknown argument: $1" ;;
    esac
    shift
done

[[ "$(git rev-parse --is-shallow-repository)" == false ]] ||
    fail "shallow clone: the build number needs the whole history (git fetch --unshallow)"

sha=$(git rev-parse HEAD)
version=$(python3 -c 'import json; print(json.load(open("mod.json"))["version"])')
id=$(python3 -c 'import json; print(json.load(open("mod.json"))["id"])')
tag="v$version-b$(git rev-list --count HEAD)"

if (( ! dry_run )); then
    [[ -z "$(git status --porcelain --untracked-files=no)" ]] ||
        fail "uncommitted changes: a release must match its commit"
    repo=${GITHUB_REPOSITORY:-$(git remote get-url origin | sed -E 's#(\.git)?/?$##; s#.*[:/]([^/]+/[^/]+)$#\1#')}
    gh api "repos/$repo/commits/$sha" --silent || fail "$sha is not on GitHub yet, push it first"
fi

if [[ -z "$bundle" ]]; then
    # Dusklight and its aurora submodule (Dawn headers) are all the SDK needs.
    if [[ ! -e extern/dusklight/sdk/CMakeLists.txt || ! -e extern/dusklight/extern/aurora/CMakeLists.txt ]]; then
        git submodule update --init --depth 1 extern/dusklight || {
            pin=$(git ls-tree HEAD extern/dusklight | awk '{print $3}')
            git -C extern/dusklight fetch --depth 1 origin "$pin"
            git -C extern/dusklight checkout --force "$pin"
        }
        git -C extern/dusklight submodule update --init --depth 1 extern/aurora
    fi

    # shellcheck disable=SC2086  # several arguments on purpose
    cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ${RELEASE_CMAKE_ARGS:-}
    cmake --build build-release --parallel
    bundle="build-release/mods/$id.dusk"
fi

platforms=$(python3 - "$bundle" "$version" <<'PY'
import json, sys, zipfile
bundle = zipfile.ZipFile(sys.argv[1])
assert bundle.testzip() is None, "damaged bundle"
assert json.loads(bundle.read("mod.json"))["version"] == sys.argv[2], "wrong version in bundle"
libs = sorted(n.split("/")[1] for n in bundle.namelist()
              if n.startswith("lib/") and n.rsplit("/", 1)[1] in ("mod.so", "mod.dll"))
assert libs, "no mod library in bundle"
print(", ".join(libs))
PY
)
echo "built $bundle ($platforms) for $tag"
(( dry_run )) && exit 0

# Plain REST calls. The release stays a draft until the file is on it, so nobody finds an empty one.
release=$(gh api "repos/$repo/releases?per_page=100" --jq "[.[] | select(.tag_name == \"$tag\")][0].id // empty")
if [[ -z "$release" ]]; then
    release=$(gh api "repos/$repo/releases" -f tag_name="$tag" -f target_commitish="$sha" \
        -f name="$tag" -f body="Platforms: $platforms" \
        -F draft=true -F generate_release_notes=true --jq .id)
fi
old=$(gh api "repos/$repo/releases/$release/assets" --jq ".[] | select(.name == \"$id.dusk\") | .id")
[[ -z "$old" ]] || gh api -X DELETE "repos/$repo/releases/assets/$old" --silent
gh api -X POST "https://uploads.github.com/repos/$repo/releases/$release/assets?name=$id.dusk" \
    -H "Content-Type: application/octet-stream" --input "$bundle" --silent
gh api -X PATCH "repos/$repo/releases/$release" -F draft=false --jq .html_url
