#!/usr/bin/env bash
# Release a version: build the packages for Linux and Windows as Actions does, try both as a player (tools/tryout.sh), and
# only then tag it; the tag makes Actions build and publish them (.github/workflows/release.yml). Why: a package nobody has
# set up is not a release.
# The tag also waits for the CI of the commit to be green.
# Usage: tools/release.sh X.Y.Z [--apply|--tried]    without either it stops before the tag; --tried tags too, without the
# builds and the tries, for packages already tried by hand. Needs docker, Wine, gamescope, the copy of the game in game/ and a
# section "## X.Y.Z" in CHANGELOG.md. The build runs under the memory limit of its container.
# COPIES: a folder with copies of the other versions of the game (*.3ds, at any depth), tried too with each package.
set -euo pipefail
cd "$(dirname "$0")/.."
version=${1:?usage: tools/release.sh X.Y.Z [--apply|--tried]} mode=${2:-}
case $mode in ''|--apply|--tried) ;; *) echo "unknown option $mode"; exit 2 ;; esac
grep -qx "## $version" CHANGELOG.md || { echo "CHANGELOG.md has no section ## $version"; exit 1; }
[ "$(python3 -c 'import json; print(json.load(open("packaging/listing.json"))["version"])')" = "$version" ] ||
    { echo "packaging/listing.json has another version"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "there are changes without a commit"; exit 1; }
git fetch -q origin
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "HEAD is not origin/main"; exit 1; }
git ls-remote --exit-code --tags origin "v$version" > /dev/null && { echo "v$version is already tagged"; exit 1; }
for system in linux windows; do
    [ "$mode" != --tried ] || break
    echo "== $system"
    docker run --rm --memory 5g --cpus "${CPUS:-8}" -v "$PWD:/src" -w /src ubuntu:22.04 packaging/build.sh "$version" $system \
        > scratchpad/package.log 2>&1 || { grep -iE 'error|FAILED' scratchpad/package.log | head -20; exit 1; }
    while IFS= read -r copy; do
        echo "-- $copy"
        tools/tryout.sh "build-release/dist/layton-recomp-$version-$system-x86_64" "scratchpad/tryout-$system" "$copy" < /dev/null
    done < <(echo game/CTR-P-AVSZ.3ds; [ -z "${COPIES:-}" ] || find "$COPIES" -name '*.3ds' | sort)
done
[ -n "$mode" ] || { echo "tried and good; --apply tags it"; exit 0; }
run=$(gh run list --workflow ci.yml --commit "$(git rev-parse HEAD)" --limit 1 --json databaseId -q '.[0].databaseId')
[ -n "$run" ] || { echo "no CI run for this commit"; exit 1; }
gh run watch "$run" --interval 20 --exit-status > /dev/null || { echo "the CI of this commit is not green: gh run view $run"; exit 1; }
git tag -a "v$version" -m "v$version"
git push -q origin "refs/tags/v$version"
echo "v$version tagged: follow the run with gh run watch, then try the published files with tools/tryout.sh"
