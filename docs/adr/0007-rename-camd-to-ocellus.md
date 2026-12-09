# 0007. Rename camd to ocellus everywhere

* Status: Accepted
* Date: 2026-10-02
* RFD: [0002](../rfd/0002-naming-and-paths.md)

## Decision

The binary, service, socket and files carry the project's name:
`/usr/local/bin/ocellus`, `ocellus.service`, `/run/ocellus/ocellus.sock` (and
the focus images next to it), `/var/lib/ocellus/exposure-seed`,
`/etc/ocellus/env`, `tools/ocellusctl`. The binary is `ocellus`, not
`ocellusd` (one word, like `mediamtx`).

The protocol is unchanged, so its version isn't bumped.

## Migration

* The exposure seed is moved from `/var/lib/camd` on first start.
* `make install` copies `/etc/camd/env`, disables `camd.service` and enables
  `ocellus.service`.
* For a release or two, the unit keeps `/run/camd/camd.sock` and the focus
  images as links to the new files, so clients built before the rename keep
  working. Roll back by re-enabling `camd.service`.

## Consequences

Clients should use `/run/ocellus/ocellus.sock` (tintype tries it first and
falls back to the old path). The compatibility links are to be removed in a
later release, noted in its changelog.
