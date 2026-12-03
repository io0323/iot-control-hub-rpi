#!/bin/sh
# タグ名（v1.2.3）と CMakeLists.txt の project の VERSION が同じかを確かめる。CI がタグの push のときに呼ぶ。
#   scripts/check-version-tag.sh v0.9.1
set -eu
TAG=${1:?タグ名を指定する}
VERSION=$(sed -n 's/^project(.* VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
if [ -z "$VERSION" ] || [ "$TAG" != "v$VERSION" ]; then
  echo "タグと版が食い違う: タグ=$TAG CMakeLists.txt=${VERSION:-（読めない）}" >&2
  exit 1
fi
echo "タグ $TAG と CMake の VERSION $VERSION は一致"
