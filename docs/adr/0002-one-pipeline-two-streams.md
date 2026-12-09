# 0002. One sensor mode, two streams; stills from the running pipeline

* Status: Accepted
* Date: 2026-10-01

## Context

The Pi's image processor can produce two outputs from one sensor mode. The
VideoCore hardware encoders (H.264 and JPEG) accept at most 1920 px per side.
Camera (CMA) memory is uncached for the CPU: reading a 5 MP frame in place
took ~11 s on a Pi Zero W; copying it out first and then processing took
~70 ms plus encoding.

## Decision

* Configure one full-resolution sensor mode with two streams: a full-res
  YUV420 still stream (one buffer) and a 1280×960 live stream fed to the
  hardware H.264 encoder by DMABUF (no copy).
* Live requests carry only the live buffer; the ISP writes the large still
  buffer only for the one request that asks for a photo or a focus frame.
* Stills larger than the hardware JPEG limit are encoded with libjpeg-turbo,
  after a single sequential copy out of camera memory.
* Before a photo, wait until libcamera reports auto exposure converged; start
  sessions from the last converged exposure (persisted across restarts).

## Consequences

* Full-resolution photos with the live view's exposure, in ~1.6 s warm and
  ~2.6 s cold on a Pi Zero W.
* The full-resolution mode limits the live frame rate on a Pi Zero to about
  7.5–8 fps (an ISP limit); acceptable for this camera's uses.
* Two streams cost CMA memory: `cma=128M` on the kernel command line, which
  renames the dma-heap (handled by `dma-heap-alias.service`).
* On the OV5647 a plain stop/start leaves the sensor silent on kernel 6.18, so
  the pipeline is reconfigured before every start.
