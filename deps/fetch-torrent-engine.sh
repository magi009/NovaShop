#!/bin/sh
set -eu
destination=$1
revision=b23f145072a50f6583b43780fb3dee53159a113e
patch="$(cd "$(dirname "$0")" && pwd)/torrent-engine.patch"
tmp="$(mktemp -d "${destination}.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
git -C "$tmp" init -q
git -C "$tmp" fetch -q --depth 1 https://github.com/shodowlo/NX-torrent-player.git "$revision"
git -C "$tmp" checkout -q --detach FETCH_HEAD
git -C "$tmp" apply "$patch"
rm -rf "$destination"
mv "$tmp" "$destination"
touch "$destination/.ready"
