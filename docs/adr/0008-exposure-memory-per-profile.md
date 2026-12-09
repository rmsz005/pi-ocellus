# 0008. Remember the last converged exposure per profile

* Status: Accepted
* Date: 2026-10-02
* RFD: [0003](../rfd/0003-exposure-memory-per-profile.md)

## Context

ocellus seeds every start with the last converged exposure, from one shared
seed. tintype switches between named camera profiles (day, night under
infrared) at period boundaries, so with one seed a night start begins from
the day's exposure and settles slowly.

## Decision

* `SET profile=<name>` (1 to 24 of `A-Z a-z 0-9 _ -`, `default` until set)
  names the settings in force. It is a hint: no camera setting changes. It
  applies after the other keys of its `SET` line, whatever their order.
  `STATUS` reports `profile=`.
* Seeds are kept per camera model and profile in
  `/var/lib/ocellus/exposure-seed`, one line each
  (`<model> <profile> <exposureUs> <gain> <red> <blue>`), most recently saved
  first, at most 16, written atomically. A line in the old format
  (no profile) is the `default` profile's.
* A switch while the camera runs and exposure is automatic seeds exposure
  from the new profile's seed the way a start does, through requests
  (seed, held two frames, then the configured modes). Photos wait until the
  new settings have reached the camera and auto exposure has converged
  again; nothing is recorded into a seed until then.
* The protocol version is not bumped (a new key and field, ADR 0004).

## Consequences

* A day/night client gets a fast start in each period without managing
  exposure itself.
* Clients that never send `profile=` behave as before, in `default`.
* A `STILL` right after a switch takes longer (it waits for convergence) but
  is exposed for the new profile.
* The profile isn't persisted: after ocellus restarts, the client has to
  send it again; sending it with every profile's settings does that.
* An older ocellus doesn't understand the new seed file; a rollback costs
  one unseeded start.
* The seed file and its parser are a pure module (`src/seed_table.*`),
  unit-tested without libcamera.
