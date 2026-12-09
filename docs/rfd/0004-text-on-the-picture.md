# RFD 0004: Text on the picture

* State: committed (2026-10-06)
* Started: 2026-10-06
* Issue / discussion: replacing `stampday` (a client's idea that leaked in)

## Summary

ocellus burns text into the picture the way an IP camera's on-screen
display (OSD) does: the date and time, and an optional line of text a client
sets. The text is arbitrary: ocellus doesn't know or care what it means. It
replaces `SET stampday=N`, its `stampday` status field and the font that
knew only the letters of "Day".

## Problem

* ocellus learned a client's concept: `stampday=N` draws "Day N" after the
  time, and the font has exactly the letters D, a and y. Any other client
  wanting other text ("Cam 2", "Kitchen", "Build week 3") can't have it, and
  ocellus changes whenever that client's wording does.
* `FRAME`'s stamp text can only use digits, `-`, `:` and those three
  letters. Anything else silently renders blank.

## Proposal

* **Font**: the 5x7 font covers printable ASCII (space to `~`), with the
  same outline, size rule (`stampScale`, height/150) and margin as now.
  Characters outside it render as `?`.
* **Live OSD**:
  * `SET stamp=<corner>` keeps placing the date and time (`off` turns the
    whole OSD off).
  * New `SET stamptext=<text>`: a line drawn after the time, empty by
    default.
  * SET values can't contain spaces, so the text is percent-encoded
    (`Day%2018`), and so is any other text a SET may take later.
  * `STATUS` reports `stamptext=<percent-encoded>`, so a client can check
    what's drawn.
* **FRAME**: its text keeps its meaning (any printable ASCII now), unchanged
  on the wire.
* **Removed**: `SET stampday`, `stampday=` in STATUS, the "Day"-only glyphs.
  ocellus is pre-1.0 and has one client, so no compatibility shim.

What ocellus does not do: decide what the text says, when it changes, or
what a "day" is. A client that wants a counter, a name or a temperature
sets the text, and sets it again when it changes.

## Alternatives

* **`stampday` kept**: works for one client; it's the coupling this removes.
* **A format template** (`%Y-%m-%d %H:%M:%S %T`): more flexible than "time,
  then a line", but nobody has asked for another layout. Can come later
  without breaking `stamptext`.
* **No text in ocellus at all**: clients draw on top. But the stamp would then
  be missing from any recording or stream outside that client's app, and
  burned-in time is a basic camera feature.

## Compatibility and rollout

* Protocol stays 1 (additive key, removed key that only one client used).
  The client changes in the same rollout: ocellus first, then the client.

## Open questions

None. Settled: ocellus doesn't render text for clients to show on stills
(no `RENDER`). A client that shows text over photos draws it in its own
style, without copying ocellus's font: one owner per job.
