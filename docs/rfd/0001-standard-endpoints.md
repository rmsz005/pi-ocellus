# RFD 0001: Standard endpoints: RTSP, HTTP snapshot and control, authentication

* State: discussion
* Started: 2026-10-02

## Summary

Make ocellus a network camera on its own: an RTSP stream any player or
recorder can open, an HTTP snapshot and a small JSON control API, protected by
a token when exposed beyond the Pi. The Unix-socket protocol stays for local
clients.

## Problem

Today ocellus is only useful through a client that speaks its socket
protocol: tintype (live view, photos) plus mediamtx (to turn the stream into
RTSP/WebRTC). Someone who wants "my Pi as a camera in Frigate / Home Assistant
/ VLC / go2rtc" has to install all three. Standard endpoints are what make
ocellus a brick that fits other people's tools.

## Proposal

* **RTSP** (`rtsp://<pi>:8554/stream`): the existing hardware H.264 stream,
  RTP-packetised (RFC 6184, FU-A), TCP interleaved first (works through every
  network and player), UDP later if needed. SDP carries SPS/PPS. On demand,
  as today: the first session starts the camera, the last one leaving lets it
  stop. Reuses the existing video fan-out and its backpressure.
* **HTTP** (`:8080` or configurable):
  * `GET /snapshot.jpg`: a live-resolution JPEG (hardware JPEG, fast);
    `?full=1` for a full-resolution still from the running pipeline.
  * `GET /status`: the STATUS fields as JSON.
  * `PATCH /settings`: the SET keys as JSON.
* **Authentication**: network endpoints listen on 127.0.0.1 by default.
  Listening on the LAN requires a token: `Authorization: Bearer` for HTTP,
  basic auth for RTSP (what players and recorders support). The Unix socket
  keeps relying on file permissions.
* **Configuration**: `/etc/ocellus/ocellus.conf` (listen addresses, token,
  default camera settings), flags override it.
* **No new heavy dependencies**: a small RTSP and HTTP implementation in-tree
  (or a single-header, permissively licensed HTTP library), to keep the binary
  small and the install one file.

## Alternatives

* Keep only the socket protocol and let clients adapt (today): every user
  needs tintype or their own bridge.
* Ship mediamtx alongside: works, but two daemons and two configs; mediamtx
  also can't serve stills or controls.
* live555 for RTSP: mature, but large, LGPL and overkill for one stream.

## Compatibility and rollout

New endpoints only; the socket protocol and its version are unchanged.
tintype can later read live video from ocellus's RTSP instead of its own
bridge (tintype RFD on dropping mediamtx).

## Open questions

* Default ports and whether HTTP and RTSP share a port.
* Is MJPEG over HTTP worth having (very widely supported, but CPU-heavy at
  full rate on a Zero)?
* Token management: generated at install and shown once, or set by the user?
* Recording (CCTV) stays out of ocellus (recorders do it), right?
