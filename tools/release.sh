#!/usr/bin/env bash
# Release a version: build the packages for Linux and Windows as Actions does, try both as a player (tools/tryout.sh), and
# only then tag it; the tag makes Actions build and publish them (.github/workflows/release.yml). Why: a package nobody has
# set up is not a release.
# The tag also waits for the CI of the commit to be green.
# Usage: tools/release.sh X.Y.Z [--apply]    without --apply it stops before the tag. Needs docker, Wine, gamescope, the copy
# of the game in game/ and a section "## X.Y.Z" in CHANGELOG.md. The build runs under the memory limit of its container.
set -euo pipefail
cd "$(dirname "$0")/.."
version=${1:?usage: tools/release.sh X.Y.Z [--apply]}
grep -qx "## $version" CHANGELOG.md || { echo "CHANGELOG.md has no section ## $version"; exit 1; }
[ "$(python3 -c 'import json; print(json.load(open("packaging/listing.json"))["version"])')" = "$version" ] ||
    { echo "packaging/listing.json has another version"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "there are changes without a commit"; exit 1; }
git fetch -q origin
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "HEAD is not origin/main"; exit 1; }
for system in linux windows; do
    echo "== $system"
    docker run --rm --memory 5g --cpus "${CPUS:-8}" -v "$PWD:/src" -w /src ubuntu:22.04 packaging/build.sh "$version" $system \
        > scratchpad/package.log 2>&1 || { grep -iE 'error|FAILED' scratchpad/package.log | head -20; exit 1; }
    tools/tryout.sh "build-release/dist/layton-recomp-$version-$system-x86_64" "scratchpad/tryout-$system" game/CTR-P-AVSZ.3ds
done
[ "${2:-}" = --apply ] || { echo "tried and good; --apply tags it"; exit 0; }
run=$(gh run list --workflow ci.yml --commit "$(git rev-parse HEAD)" --limit 1 --json databaseId -q '.[0].databaseId')
[ -n "$run" ] || { echo "no CI run for this commit"; exit 1; }
gh run watch "$run" --interval 20 --exit-status > /dev/null || { echo "the CI of this commit is not green: gh run view $run"; exit 1; }
git tag -a "v$version" -m "v$version"
git push -q origin "refs/tags/v$version"
echo "v$version tagged: follow the run with gh run watch, then try the published files with tools/tryout.sh"
