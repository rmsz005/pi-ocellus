#!/bin/sh
# Builds a Pi-equivalent sysroot from the Raspbian + Raspberry Pi archives,
# without the Pi: what CI uses, and an alternative to `make sysroot` locally.
#
#   docker run --rm -v "$PWD/cross:/cross:ro" -v "$PWD/.sysroot:/out" \
#     debian:trixie-slim /cross/debs-sysroot.sh /out
#
# Same archives as the Pi (Raspbian trixie armhf = ARMv6+VFP, plus the
# Raspberry Pi archive for libcamera), signatures checked against the keys in
# keys/. apt resolves the packages' dependency closure into an empty, private
# apt root; every .deb is then unpacked into the sysroot (no scripts run).
# The installed versions land in <out>/MANIFEST.
set -eu
OUT="${1:?usage: debs-sysroot.sh <out-dir>}"
HERE="$(cd "$(dirname "$0")" && pwd)"
# libcamera is pinned: the headers must match the libcamera the Pi runs
# (0.7.2+rpt20260817-1). The newer 0.7.2+rpt20261009-1 headers use std::span
# and do not compile as C++17 here. The archive index lists only the newest
# version, so the three pinned .debs are fetched from the archive pool and
# checked against the SHA-256 sums below. To move to a newer libcamera,
# upgrade the Pi first, then change this block and port the code in one commit.
LC_VER="0.7.2+rpt20260817-1"
LC_URL="https://archive.raspberrypi.com/debian/pool/main/libc/libcamera"
LC_SUMS="7511bf1aa4c08c0b2d75bc6fb70465cfabae56fa77ade2a2aa0d327dc73262c0  libcamera-dev_${LC_VER}_armhf.deb
f991fc673bfa0d94eb37c55a578944ef0e6d07e883c985552e4ea42a88a8b620  libcamera0.7_${LC_VER}_armhf.deb
990e27503a311fa9402899199da807f71621615bab0a3660921ed00e819caf34  libcamera-ipa_${LC_VER}_armhf.deb"
PKGS="libjpeg62-turbo-dev libstdc++-14-dev libc6-dev linux-libc-dev libgcc-14-dev"

A=$(mktemp -d)
mkdir -p "$A/etc/apt/sources.list.d" "$A/etc/apt/preferences.d" "$A/etc/apt/apt.conf.d" "$A/keys" \
  "$A/var/lib/apt/lists/partial" "$A/var/cache/apt/archives/partial" "$A/var/lib/dpkg"
: > "$A/var/lib/dpkg/status"
cp "$HERE/keys/raspbian.gpg" "$HERE/keys/raspberrypi.gpg" "$A/keys/"
cat > "$A/etc/apt/sources.list.d/pi.sources" <<EOF
Types: deb
URIs: http://raspbian.raspberrypi.com/raspbian
Suites: trixie
Components: main
Architectures: armhf
Signed-By: $A/keys/raspbian.gpg

Types: deb
URIs: https://archive.raspberrypi.com/debian
Suites: trixie
Components: main
Architectures: armhf
Signed-By: $A/keys/raspberrypi.gpg
EOF
apt_() {
  apt-get -q -o Dir="$A" -o Dir::State::status="$A/var/lib/dpkg/status" \
    -o Dir::Etc::SourceList=/dev/null -o Dir::Etc::Parts="$A/etc/apt/apt.conf.d" \
    -o Dir::Etc::Preferences=/dev/null -o Dir::Etc::PreferencesParts="$A/etc/apt/preferences.d" \
    -o Dir::Etc::TrustedParts="$A/keys" \
    -o APT::Architecture=armhf -o APT::Architectures::=armhf \
    -o APT::Install-Recommends=false -o Debug::NoLocking=true -o APT::Sandbox::User=root "$@"
}
# The host only needs apt itself plus HTTPS certificates for the RPi archive.
if ! [ -e /etc/ssl/certs/ca-certificates.crt ] || ! command -v curl >/dev/null; then
  DEBIAN_FRONTEND=noninteractive apt-get -q update >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get -q install -y --no-install-recommends ca-certificates curl >/dev/null
fi
apt_ update
# Pinned libcamera .debs: fetch, verify, then let apt resolve their dependencies.
P="$A/pin"
mkdir -p "$P"
echo "$LC_SUMS" | while read -r sum name; do curl -fsS -o "$P/$name" "$LC_URL/$name"; done
(cd "$P" && echo "$LC_SUMS" | sha256sum -c -)
apt_ install -y --download-only "$P"/*.deb $PKGS
cp "$P"/*.deb "$A/var/cache/apt/archives/"

mkdir -p "$OUT"
rm -rf "${OUT:?}"/*
for deb in "$A"/var/cache/apt/archives/*.deb; do
  dpkg-deb -x "$deb" "$OUT"
  dpkg-deb --showformat='${Package} ${Version}\n' -W "$deb"
done | sort > "$OUT/MANIFEST"
rm -rf "$OUT/usr/share/doc" "$OUT/usr/share/man" "$OUT/usr/share/locale" "$OUT/usr/share/lintian"
# Merged /usr, as on the Pi.
for d in lib bin sbin; do [ -e "$OUT/$d" ] || ln -s "usr/$d" "$OUT/$d"; done
# Absolute symlinks would point into the host; make them sysroot-relative.
find "$OUT" -type l | while read -r l; do
  t=$(readlink "$l")
  case "$t" in /*) ln -sfn "$(realpath -m --relative-to="$(dirname "$l")" "$OUT$t")" "$l" ;; esac
done
rm -rf "$A"
grep -E '^(libcamera0|libjpeg62-turbo |libc6 |libstdc\+\+6 )' "$OUT/MANIFEST" || true
du -sh "$OUT"
