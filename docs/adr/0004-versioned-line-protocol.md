# 0004. A line protocol on a Unix socket, with a protocol version

* Status: Accepted
* Date: 2026-10-02

## Context

Clients need to control the camera, take stills, run focus assist and receive
video. Releasing the daemon separately from its clients means a client may
meet an older or newer daemon.

## Decision

* A Unix socket with one text command per line and one reply line per
  command (`STATUS`, `SET`, `STILL`, `FOCUS`, `AF`), plus `STREAM`, after
  which the connection carries framed H.264
  (`[u32 length][i64 timestamp_us][u8 keyframe][data]`).
* `STATUS` reports `version=` (the daemon's release) and `protocol=` (the
  protocol version). The protocol version is bumped only when a change would
  break a client written for the previous one: a command or reply field
  removed or changed in meaning. Adding commands or fields doesn't bump it.
* Clients check `protocol=` on connect and warn on a mismatch.

## Consequences

* Trivial to use from any language, or by hand (`camdctl`, `socat`).
* Local only: network clients need the standard endpoints proposed in
  RFD 0001.
* Every protocol change has to state whether it bumps the version.
