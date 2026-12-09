#!/bin/sh
# Starts and stops the live view many times in a row, from another machine, to
# exercise the stop of the H.264 encoder (the bcm2835-codec stop race).
#   tools/live-cycle.sh https://pi.example:8080 60
# One cycle: watch tintype's /api/live.mp4 for 2 to 8 seconds, drop the
# connection, wait 3 seconds. It does nothing in the minutes ending in 0, 1 and
# 2 (a timelapse photo may be due) and stops at once if the Pi no longer answers.
# Read the result on the Pi afterwards: journalctl -u ocellus (one "H.264
# encoder:" line per stop) and journalctl -k (no "leaving buffer", no oops).
set -u
base=${1:?usage: live-cycle.sh <dashboard URL> [cycles]}
n=${2:-60}
i=0
ok=0
while [ "$i" -lt "$n" ]; do
	m=$(date +%M)
	case "$m" in ?0 | ?1 | ?2) sleep 10; continue ;; esac
	i=$((i + 1))
	watch=$((2 + i % 7))
	bytes=$(curl -sk -m "$watch" -o /dev/null -w '%{size_download}' "$base/api/live.mp4")
	[ "${bytes:-0}" -gt 0 ] && ok=$((ok + 1))
	echo "$(date +%T) cycle $i: watched ${watch}s, $bytes bytes"
	sleep 3
	if ! curl -skf -m 8 -o /dev/null "$base/api/state"; then
		echo "$(date +%T) the Pi does not answer after cycle $i: stopped"
		exit 1
	fi
done
echo "done: $ok of $n cycles got video"
