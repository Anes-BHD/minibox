#!/usr/bin/env bash
# Download the Alpine mini root filesystem into ./rootfs (or the folder given as $1).
set -eu

DEST=${1:-rootfs}
BASE=https://dl-cdn.alpinelinux.org/alpine/latest-stable/releases/x86_64
SUDO=sudo
[ "$(id -u)" -eq 0 ] && SUDO=

[ ! -e "$DEST" ] || { echo "$DEST already exists" >&2; exit 1; }

FILE=$(curl -fsS "$BASE/latest-releases.yaml" | grep -o 'alpine-minirootfs-[0-9.]*-x86_64.tar.gz' | head -1)
[ -n "$FILE" ] || { echo "could not find the rootfs file name" >&2; exit 1; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
curl -fsS -o "$TMP/$FILE" "$BASE/$FILE"

mkdir "$DEST"
$SUDO tar -xzf "$TMP/$FILE" -C "$DEST"   # as root, so the files keep their root owner
echo "rootfs ready in $DEST ($FILE)"
