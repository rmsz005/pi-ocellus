# RFD 0003: Exposure memory per profile

* State: committed (2026-10-02, ADR 0008)
* Started: 2026-10-02
* Issue / discussion: tintype [RFD 0005: schedule periods and profiles](https://github.com/rmsz005/pi-tintype/blob/main/docs/rfd/0005-schedule-periods-and-profiles.md)

## Summary

ocellus remembers the last converged exposure per *profile*, a name the
client gives to the settings in force (`SET profile=night`). Starts and
profile switches begin auto exposure from that profile's exposure instead of
whatever the camera saw last.

## Problem

ocellus keeps one exposure seed (exposure time, analogue gain, colour gains)
in `/var/lib/ocellus/exposure-seed` and applies it for the first two frames
of every start, so auto exposure begins near the answer.

tintype's RFD 0005 gives each part of the day a named camera profile, e.g.
`day` in daylight and `night` under infrared, switched at period boundaries.
With one shared seed, the first night start begins from the day's exposure
(and the first day start from the night's), several stops away, and settles
slowly: dark or washed-out first frames, and photos that wait for
convergence longer than they need to.

## Proposal

**Protocol.** A new `SET` key, `profile=<name>`: 1 to 24 characters from
`A-Z a-z 0-9 _ -`, anything else is an error (`ERR profile must be ...`). It
is a hint naming the settings now in force; it changes no camera setting and
never rebuilds the pipeline. Until a client sets it, the profile is
`default`. It isn't persisted: after a restart of ocellus it is `default`
again until the client sends it. `STATUS` reports `profile=<name>`.

Clients send it on the same line as the profile's settings
(`SET profile=night ev=1 awb=auto`). Whatever the order of the keys on the
line, `profile=` takes effect after the others, so the seed is applied on
top of the new settings.

**Seeds.** One seed per camera model and profile, all in the same file, one
line each, most recently saved first, written atomically (temporary file and
rename) as today:

```
<model> <profile> <exposureUs> <gain> <red gain> <blue gain>
ov5647 night 100000 8 1.2 1.3
ov5647 day 12000 1 1.6 1.9
```

A line in today's format (`<model> <exposureUs> <gain> <red> <blue>`) is the
`default` profile's seed. At most 16 seeds are kept; the least recently
saved ones are dropped. Lines that don't parse are skipped.

Recording is unchanged, per profile: converged frames update the current
profile's seed in memory; the profile's first one is written at once, the
rest when the camera stops or the profile changes.

**Switching.**

* Camera stopped: the next start uses the new profile's seed.
* Camera running, the new profile has a seed and exposure is automatic (not
  both shutter and gain fixed): ocellus applies the seed as a start does,
  but through requests. The seed controls go into the next request; once
  that request completes they are held for two frames, then the configured
  (auto) modes are queued. Settings changed while the seed is held keep the
  seed on top until it's released.
* Camera running, no seed for the profile yet (or fixed exposure): nothing
  is seeded; the new settings take effect as usual.

In both running cases, no photo is taken until the request carrying the
profile's settings has completed and auto exposure reports convergence
again (or the usual 40-frame limit, counted from the switch). A `STILL` sent
right after a switch therefore waits for the night exposure rather than
taking a frame exposed for the day or for the seed. Converged frames are not
recorded while a switch is in progress, so the old profile's exposure never
lands in the new profile's seed.

## Alternatives

* **Keep one seed; let the client send exposure.** The client could send
  `shutter=`/`gain=` for a frame or two, but it would have to learn the
  converged values (from `STATUS`), store them, and time the release back
  to auto. ocellus already does all of that for starts.
* **Infer the profile from the settings** (e.g. a hash of `ev`, `awb`,
  `metering`). Brittle: any tweak to a profile forgets its exposure, and two
  profiles with identical settings but different light (day/IR night with
  the same settings) would share one seed, which is the problem.
* **Key seeds by light level** (lux buckets). Needs a first frame to measure
  before seeding, which is what the seed is meant to avoid.
* **One file per profile.** More files and more renames for the same data;
  a single small file keeps the atomic write and the old path.
* **Restart the camera on a switch** to reuse the start path. Costs a
  pipeline rebuild (every start reconfigures) and interrupts live view.

## Compatibility and rollout

* Protocol: one new `SET` key and one new `STATUS` field, so no bump of the
  protocol version (ADR 0004). Clients that never send `profile=` see no
  change: everything happens in the `default` profile.
* Older ocellus versions send `ERR unknown setting profile` for
  `profile=`, but apply the line's other keys. A client can check
  `version=` or ignore that error.
* The seed file: the old format is read as the `default` profile and the
  file is rewritten in the new format on the next save. An older ocellus
  reading the new file finds no seed it understands and starts unseeded
  once, then writes its own format, losing the other profiles' seeds.
  Rollback costs one slow start.
* Deploy order: ocellus first, then a tintype that sends `profile=`.

## Open questions

None left for this RFD. To check on a Pi: how quickly the night profile
settles after a running switch, with and without a seed (logged as
`photo: exposure settled after N frames`).
