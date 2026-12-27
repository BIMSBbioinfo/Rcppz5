#!/bin/sh
# Copy the header-only z5 library into inst/include/z5.
#
# Usage: tools/sync-z5.sh [path/to/z5]
#
# The z5 checkout defaults to $Z5_DIR, or else ../z5 next to this package.
# Run it after changing z5 and reinstall the package. The headers are
# copied rather than referenced in place, so that a tarball of this package
# builds on its own and packages that use `LinkingTo: Rcppz5` find them.

set -e

pkg_dir=$(cd "$(dirname "$0")/.." && pwd)
z5_dir=${1:-${Z5_DIR:-"$pkg_dir/../z5"}}

if [ ! -f "$z5_dir/include/z5/z5.hxx" ]; then
    echo "sync-z5: no z5 headers found in '$z5_dir/include/z5'" >&2
    exit 1
fi
z5_dir=$(cd "$z5_dir" && pwd)

rm -rf "$pkg_dir/inst/include/z5"
mkdir -p "$pkg_dir/inst/include"
cp -R "$z5_dir/include/z5" "$pkg_dir/inst/include/z5"

# Record which z5 the headers came from, in tools/z5-source.txt and in a
# README.md next to the headers (which is installed with them). Neither names
# the local checkout: both are published, so they carry the repository URL.
version=$(awk '/^#define Z5_VERSION_/ {print $3}' "$z5_dir/include/z5/z5.hxx" | paste -sd. -)
commit=$(git -C "$z5_dir" rev-parse --short HEAD 2>/dev/null || echo unknown)
dirty=no
if [ "$commit" != unknown ] && [ -n "$(git -C "$z5_dir" status --porcelain -- include 2>/dev/null)" ]; then
    dirty=yes
    commit="$commit (with uncommitted changes)"
fi

# the repository URL as a web address, without credentials
repo=$(git -C "$z5_dir" remote get-url origin 2>/dev/null |
    sed -E -e 's#^git@([^:]+):#https://\1/#' -e 's#^(https?://)[^/@]*@#\1#' -e 's#\.git$##' -e 's#/$##')
[ -n "$repo" ] || repo=unknown
full=$(git -C "$z5_dir" rev-parse HEAD 2>/dev/null || echo unknown)
described=$(git -C "$z5_dir" describe --tags --always 2>/dev/null || echo unknown)
date=$(git -C "$z5_dir" log -1 --format=%cs 2>/dev/null || echo unknown)
subject=$(git -C "$z5_dir" log -1 --format=%s 2>/dev/null || echo unknown)

cat > "$pkg_dir/tools/z5-source.txt" <<SRC
z5 $version, commit $commit
from $repo
SRC

if [ "$dirty" = yes ]; then
    changes="**yes**: the checkout had uncommitted changes in \`include/\` when these were copied, so they cannot be rebuilt from the commit alone"
else
    changes="none: identical to \`include/z5\` at that commit"
fi
links=""
if [ "$full" != unknown ] && [ "${repo#https://github.com/}" != "$repo" ]; then
    links="
[this commit]($repo/commit/$full)"
    tag=$(echo "$described" | sed -nE 's/^(.*)-[0-9]+-g[0-9a-f]+$/\1/p')
    if [ -n "$tag" ]; then
        links="$links · [changes since the $tag release]($repo/compare/$tag...$full)"
    fi
fi

cat > "$pkg_dir/inst/include/z5/README.md" <<README
# z5, as bundled with Rcppz5

These headers are a copy of the header-only C++ library
[z5]($repo), not code of Rcppz5. Do not edit them here: the next
sync overwrites them.

| | |
| --- | --- |
| Upstream | $repo |
| Version | $version (the \`Z5_VERSION\` constants in \`z5.hxx\`) |
| Commit | \`$full\` |
| \`git describe\` | \`$described\` |
| Commit date | $date |
| Commit message | $subject |
| Local changes | $changes |
$links

\`$described\` means this is z5 $version plus the commits made after that release
up to this one, so it can be newer than the latest tagged release.

What was copied is the \`include/z5\` directory of the repository, as it is.
To update it, run \`tools/sync-z5.sh [path/to/z5]\` in the Rcppz5 sources, which
also rewrites this file and \`tools/z5-source.txt\`. z5 is MIT licensed
(Copyright (c) 2017 Constantin Pape); see \`inst/COPYRIGHTS\` of Rcppz5.
README

echo "sync-z5: copied z5 $version ($commit) into inst/include/z5"
