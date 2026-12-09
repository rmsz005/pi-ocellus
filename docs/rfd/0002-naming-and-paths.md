# RFD 0002: Rename camd to ocellus (binary, socket, service, paths)

* State: committed (2026-10-02, ADR 0007)
* Started: 2026-10-02

## Summary

The project is ocellus, but the binary, socket, service and files are still
named after the old internal name, camd. Rename them, without breaking a Pi
that's already running, or clients built for the old paths.

## Proposal

| Today | After |
|---|---|
| `/usr/local/bin/camd` | `/usr/local/bin/ocellus` |
| `camd.service` | `ocellus.service` |
| `/run/camd/camd.sock` | `/run/ocellus/ocellus.sock` |
| `/run/camd/focus*.jpg` | `/run/ocellus/focus*.jpg` |
| `/etc/camd/env` | `/etc/ocellus/env` |
| `/var/lib/camd/exposure-seed` | `/var/lib/ocellus/exposure-seed` |
| `tools/camdctl` | `tools/ocellusctl` |
| `CAMD_VERSION`, `kCamdVersion` | `OCELLUS_VERSION`, `kOcellusVersion` |

The protocol itself doesn't change (no protocol version bump).

## Compatibility and rollout

1. ocellus: new names; on start, if `/var/lib/camd/exposure-seed` exists and
   the new one doesn't, move it. The unit file adds `/run/camd` as a symlink
   to `/run/ocellus` for one release, so old clients keep working.
2. tintype: its client tries `/run/ocellus/ocellus.sock`, then the old path.
3. On the Pi: install `ocellus.service`, disable `camd.service`, start; roll
   back by re-enabling `camd.service`.
4. After one release, drop the symlink and the fallback.

## Open questions

* Binary name `ocellus` (one word, like `mediamtx`) or `ocellusd` (daemon
  convention)? Proposal: `ocellus`.
