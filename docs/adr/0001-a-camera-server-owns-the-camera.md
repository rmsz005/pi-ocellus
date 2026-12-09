# 0001. A camera server owns the camera; clients share it

* Status: Accepted
* Date: 2026-10-01

## Context

The first setup used Raspberry Pi's one-shot tools: mediamtx's built-in camera
source for live video and `rpicam-still` for photos. A camera can only be
opened by one process, so taking a photo meant stopping the live view, and
each `rpicam-still` started the sensor from cold: photos took several seconds,
and auto exposure often had not settled, giving white or dark pictures. On a
Pi Zero W every restart of the pipeline also cost noticeable CPU and memory.

## Decision

A long-running daemon is the only process that opens the camera. It keeps one
camera session and serves every use from it (live H.264, full-resolution
stills, focus measurements) to any number of clients over a local protocol.
It starts the camera with the first client and stops it 10 s after the last.

## Consequences

* Live view, photos and focus assist never fight over the camera, and a photo
  doesn't interrupt the live view.
* Photos inherit the live view's settled exposure: fast (~1.6 s warm) and
  consistent.
* Clients (the tintype dashboard, a recorder, a script) depend on the daemon's
  protocol, which therefore needs versioning and documentation (ADR 0004).
* The daemon must be robust: it detects hung pipelines and restarts them, and
  systemd restarts it if it dies.
