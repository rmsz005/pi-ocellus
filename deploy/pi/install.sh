#!/bin/sh
# Installs ocellus on this Pi. Run as root, with the current directory set to
# the unpacked repo (or release archive) root:
#
#   deploy/pi/install.sh <path-to-ocellus-binary>
#
# Installs the binary, the udev rule and the systemd unit, creates the system
# user and group `ocellus` (also in group video), restarts the service.
# Safe to run again. Used by `make install` and by the install "door".
set -eu

[ $# -eq 1 ] || { echo "usage: $0 <path-to-ocellus-binary>" >&2; exit 2; }
bin=$1
[ -f "$bin" ] || { echo "install: no such binary: $bin" >&2; exit 2; }
[ "$(id -u)" -eq 0 ] || { echo "install: run as root" >&2; exit 2; }
for f in deploy/udev/60-ocellus-dma-heap.rules deploy/systemd/ocellus.service; do
	[ -f "$f" ] || { echo "install: $f not found: run from the archive root" >&2; exit 2; }
done

dest=/usr/local/bin/ocellus

install -m 755 "$bin" "$dest.new"

getent group ocellus >/dev/null || groupadd --system ocellus
id -u ocellus >/dev/null 2>&1 ||
	useradd --system --gid ocellus --no-create-home --home-dir /nonexistent --shell /usr/sbin/nologin ocellus
usermod -a -G video ocellus
if [ -d /var/lib/ocellus ]; then chown -R ocellus:ocellus /var/lib/ocellus; fi

install -m 644 deploy/udev/60-ocellus-dma-heap.rules /etc/udev/rules.d/60-ocellus-dma-heap.rules
udevadm control --reload
udevadm trigger --subsystem-match=dma_heap

install -m 644 deploy/systemd/ocellus.service /etc/systemd/system/ocellus.service
# The udev rule now names the CMA heap linux,cma; the root unit that did it
# before goes. The link it made stays until the next boot (udev makes the same).
if [ -f /etc/systemd/system/dma-heap-alias.service ]; then
	systemctl disable -q dma-heap-alias.service || true
	rm -f /etc/systemd/system/dma-heap-alias.service
fi

mv "$dest.new" "$dest"
systemctl daemon-reload
systemctl enable -q ocellus
systemctl restart ocellus
sleep 2

sha256sum "$dest"
"$dest" -version
systemctl is-active ocellus
