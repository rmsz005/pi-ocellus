# 0003. C++17 directly on libcamera

* Status: Accepted
* Date: 2026-10-02

## Context

libcamera is a C++ library. Raspberry Pi's own camera tools (rpicam-apps) and
the closest comparable project (camera-streamer) are C++. Rust was
considered for safety and contributor appeal; the Rust bindings
(libcamera-rs) were young and incomplete at the time, and the daemon already
worked around several hardware quirks that a rewrite would have to rediscover.

## Decision

Write the daemon in C++17 against libcamera's native API, with no other
dependencies than libjpeg-turbo and the kernel's V4L2 interfaces. Keep image
code that doesn't touch the camera (sharpness, tracking, timestamp drawing) in
pure functions with unit tests that build with any compiler.

## Consequences

* Full access to libcamera features as they ship, no binding lag.
* Memory safety rests on review, tests and a small, well-locked core; the
  locking rules are documented where they apply.
* A future rewrite (e.g. in Rust, once bindings mature) stays possible as a
  drop-in replacement because clients only depend on the protocol (ADR 0004).
