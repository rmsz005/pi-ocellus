# 0009. Timelapse video frames, made by the hardware encoder

* Status: Superseded by tintype RFD 0013 (previews replace H.264 frames; the FRAME command was removed, protocol 2)
* Date: 2026-10-03

## Context

tintype's timelapse player showed 426×320 thumbnails. The maintainer wanted a
high-quality timelapse made from the full photos, without wearing out the
Pi Zero's one core and 512 MB. Benchmarks on the Pi (tintype ADR 0017):

* The VideoCore H.264 encoder takes at most about 8,160 macroblocks per frame
  (1920×1088 worth): 1920×1440 is accepted but comes out corrupt from row
  1104. The largest whole 4:3 picture under that is about 1620×1210.
* Its JPEG decoder only takes up to 1920 px, so the 2592×1936 photos are
  decoded in software: libjpeg-turbo decoding at ⅝ scale gives 1620×1210
  directly, in about 0.45 s of CPU, no resize step.
* x264 at full resolution cost 5 s of CPU and 61 MB per photo, and kept less
  texture than the hardware encoder at the same size.

## Decision

* `FRAME <jpeg-path> <out-path>` makes one timelapse frame from a photo:
  decode at the largest M/8 scale that fits the encoder, encode it as a
  self-contained (IDR) H.264 frame at a fixed quality (QP 22, High profile,
  level 4.1), and write it to out-path as one MP4 sample (length-prefixed
  NAL units, without SPS/PPS). The reply, when done:
  `OK bytes=.. width=.. height=.. sps=<hex> pps=<hex>`, or `ERR ...`.
* `FRAME <jpeg-path> <out-path> <w> <h>` makes the frame that size: the
  photo is decoded at the smallest M/8 scale that covers it and
  centre-cropped. Every frame of one video must have the same size, and the
  library may hold photos of other sizes (an earlier camera setup):
  tintype asks for the size of the frames it already has.
* `FRAME <jpeg-path> <out-path> <w> <h> <text>` also burns text (a date
  and time: digits, `-`, `:`, spaces) into the frame's bottom-left corner,
  large enough to read when the whole video plays on a phone, so the time
  travels with the video (saved and shared too). The reply then ends in
  `stamped=1` (`stamped=0` without text). Added 2026-10-05.
* Frames are self-contained so a video can be put together from any subset
  of them (tintype leaves out deleted and archived photos) without
  re-encoding, and each new photo costs one frame.
* One worker thread at the lowest CPU priority makes frames one at a time,
  so the camera, live view and focus assist come first. The encoder stays
  open between frames and is closed after 10 s idle.

## Consequences

* A timelapse frame costs about 0.5 s of CPU and 10 MB, and about 215 KB on
  disk.
* Changing the frame settings changes the SPS/PPS: tintype notices and
  rebuilds its frames.
* Adds a command, so no protocol version bump (protocol.h).
