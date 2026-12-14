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

# record which z5 the headers came from
version=$(awk '/^#define Z5_VERSION_/ {print $3}' "$z5_dir/include/z5/z5.hxx" | paste -sd. -)
commit=$(git -C "$z5_dir" rev-parse --short HEAD 2>/dev/null || echo unknown)
if [ "$commit" != unknown ] && [ -n "$(git -C "$z5_dir" status --porcelain -- include 2>/dev/null)" ]; then
    commit="$commit (with uncommitted changes)"
fi
cat > "$pkg_dir/tools/z5-source.txt" <<SRC
z5 $version, commit $commit
copied from $z5_dir/include/z5
SRC

echo "sync-z5: copied z5 $version ($commit) into inst/include/z5"
