#!/bin/sh
# dist/linux/lightsynth-collection/ (tools/package_linux.sh) -> dist/rpm/*.rpm
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOP="$(mktemp -d)"
V="$(sed -n 's/^Version: *//p' "$ROOT/linux/lightsynth-collection.spec")"
mkdir -p "$TOP/SOURCES" "$ROOT/dist/rpm"
tar -C "$ROOT/dist/linux" --owner=0 --group=0 -czf "$TOP/SOURCES/lightsynth-collection-$V-tree.tar.gz" lightsynth-collection
cp "$ROOT/linux/lightsynth-collection.desktop" "$ROOT/res/icons/lightsynth.png" "$TOP/SOURCES/"
rpmbuild -bb --define "_topdir $TOP" "$ROOT/linux/lightsynth-collection.spec"
cp "$TOP"/RPMS/*/*.rpm "$ROOT/dist/rpm/"
rm -rf "$TOP"
ls -la "$ROOT/dist/rpm"
