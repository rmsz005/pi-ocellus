# 0005. Pi Zero to Pi 4; no Pi 5

* Status: Accepted
* Date: 2026-10-02

## Context

ocellus's efficiency comes from the VideoCore hardware H.264 encoder and the
VC4 camera pipeline (Pi Zero W, Zero 2 W, 3, 4). The Pi 5 has no hardware
H.264 encoder and a different image processor (PiSP), so it would need
software encoding and a separate pipeline, with a different performance story.

## Decision

Support the Pi Zero W, Zero 2 W, 3 and 4. Do not support the Pi 5.

## Consequences

* One pipeline to optimise and test; the efficiency claims hold on every
  supported board.
* Pi 5 users are excluded; revisit if there is real demand and a good
  software-encoding story.
