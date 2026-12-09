# 0006. Cross-compile with clang against a sysroot from the Raspbian archives

* Status: Accepted
* Date: 2026-10-02

## Context

Building on a Pi Zero W took minutes and loaded the device. Cross-compiling
needs the Pi's own headers and libraries (libcamera, libjpeg, libc). Copying
them from a Pi works but requires a Pi and loaded it (compressing the copy).

## Decision

Cross-compile with clang + lld in a Docker image, for ARMv6 hard-float
(`-march=armv6kz -mfpu=vfp -mfloat-abi=hard -marm`), against a sysroot built
from the Raspbian and Raspberry Pi package archives (signatures checked
against committed keys). Copying the sysroot from a Pi stays as an option.
CI verifies the binary is ARMv6, EABI5, hard-float.

## Consequences

* Builds in seconds on any machine with Docker, and in CI, with no Pi.
* The sysroot must track the libcamera version on the Pis; it's pinned by
  the archive state and refreshed by bumping a cache key.
