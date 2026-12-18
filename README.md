<div align="center">

# ocellus

**A camera server for the Raspberry Pi: one process owns the camera and shares live video, full-resolution photos and focus measurements with any number of clients. Light enough for a Pi Zero W.**

[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/rmsz005/pi-ocellus?include_prereleases&sort=semver)](https://github.com/rmsz005/pi-ocellus/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/rmsz005/pi-ocellus/ci.yml?branch=main&label=CI)](https://github.com/rmsz005/pi-ocellus/actions/workflows/ci.yml)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C.svg)](docs/adr/0003-cpp-on-libcamera.md)
[![Raspberry Pi Zero W](https://img.shields.io/badge/Raspberry%20Pi-Zero%20W%20%7C%20Zero%202%20W%20%7C%203%20%7C%204-c51a4a.svg)](#requirements)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.md)

[Features](#features) ·
[Screenshots](#screenshots) ·
[Architecture](#architecture) ·
[Quick start](#quick-start) ·
[Configuration](#configuration) ·
[Protocol](#protocol) ·
[Benchmarks](#benchmarks) ·
[FAQ](#faq) ·
[Docs](#documentation) ·
[Contributing](#contributing)

<img src="docs/img/hero.png" alt="Illustration: the ocellus socket protocol on the left, the camera pipeline on the right" width="900">

<sub>Illustration of the socket protocol and the pipeline (not a screenshot: ocellus has no interface of its own).</sub>

</div>

> **Status: early.** It speaks a small socket protocol (below). Its first
> client, **[tintype](https://github.com/rmsz005/pi-tintype)** (its own
> repository), turns that into a browser dashboard, MP4 live video and RTSP;
> standard endpoints in ocellus itself are discussed in
> [RFD 0001](docs/rfd/0001-standard-endpoints.md).

An *ocellus* is the small, simple eye many insects have next to their main
eyes: cheap, always there, very efficient.

## Features

* :camera: **One camera pipeline, shared.** Live video, photos and focus
  measurements come from the same running camera, so clients never fight over it.
* :zap: **Full-resolution photos from the live pipeline**, with the same exposure
  as the live view: 1.8 s with the camera running, 2.9 s from cold, 1.6 s when a
  client sends `WAKE` a few seconds ahead (Pi Zero W, 5 MP OV5647).
* :movie_camera: **Hardware H.264 live view** at 1280x960, encoded by the Pi's
  VideoCore, with the date and time drawn into the picture.
* :mag: **Focus assist:** sharpness score, motion detection and a full-resolution
  crop of a box you choose, twice a second on a Pi Zero; the box follows the
  subject if the camera moves.
* :bulb: **Fast, stable auto exposure** that starts from the last converged
  exposure (one per profile, such as day and night), so a photo from cold is
  neither black nor washed out.
* :sleeping: **On demand.** The camera starts with the first client and stops 10 s
  after the last one; hung pipelines are detected and restarted.
* :lock: **Sandboxed.** Runs as its own user in a systemd sandbox; photos can only
  be written inside one directory.
* :package: **Small:** C++17 directly on libcamera; 16 MB of RAM with the camera off (Pi Zero W).

## Screenshots

ocellus has no interface of its own. These are tintype, its first client,
showing demo photos (a drawn seedling on a window sill, made for this README).

| Photos | Timelapse player |
|---|---|
| ![tintype photo library](docs/img/client-photos.png) | ![tintype timelapse player](docs/img/client-timelapse.png) |

## Architecture

```mermaid
flowchart LR
    C["Clients<br/>(tintype, scripts, ocellusctl)"] <-->|"line protocol<br/>Unix socket"| O["ocellus (C++17)"]
    O --> L["libcamera<br/>(ISP, auto exposure)"]
    L --> S[("Camera sensor<br/>one mode")]
    L -->|"1280x960 live stream"| H["VideoCore<br/>H.264 encoder"]
    L -->|"full-resolution stills"| J["libjpeg-turbo<br/>JPEG"]
    H -->|"STREAM: framed H.264"| C
    J -->|"STILL: file on disk"| C
```

One sensor mode feeds two streams: a full-resolution still stream and a live
stream encoded in hardware. Details: [ADR 0001](docs/adr/0001-a-camera-server-owns-the-camera.md),
[ADR 0002](docs/adr/0002-one-pipeline-two-streams.md).

## Requirements

* A **Raspberry Pi Zero W or Zero 2 W** (also Pi 3 and 4; not the Pi 5, which
  has no hardware H.264 encoder) running **Raspberry Pi OS or Debian trixie**
  with libcamera (preinstalled on Raspberry Pi OS).
* A **camera module** on the CSI port (see the list under "What it does").
* ocellus alone only gives you a socket. For a dashboard, photos and
  timelapse you also install **tintype**, its client; the quick start below
  is the first half of tintype's.

## Quick start

On a stock Raspberry Pi OS (trixie), as root. Set `V` to the newest release tag
(`vX.Y.Z`, see the Releases page).

1. In `/boot/firmware/config.txt` set `camera_auto_detect=1`; in
   `/boot/firmware/cmdline.txt` add `cma=128M` to the single line. Reboot.
2. Install the release:

```sh
OC=rmsz005/pi-ocellus; V=v0.10.0
cd "$(mktemp -d)"
curl -fLO https://github.com/$OC/releases/download/$V/ocellus-linux-armv6
curl -fLO https://github.com/$OC/releases/download/$V/SHA256SUMS
sha256sum -c SHA256SUMS            # must say: ocellus-linux-armv6: OK
curl -fL https://github.com/$OC/archive/refs/tags/$V.tar.gz | tar xz --strip-components=1
install -m 755 ocellus-linux-armv6 /usr/local/bin/ocellus
getent group ocellus >/dev/null || groupadd --system ocellus
id -u ocellus >/dev/null 2>&1 || useradd --system --gid ocellus --no-create-home --home-dir /nonexistent --shell /usr/sbin/nologin ocellus
usermod -a -G video ocellus
install -m 644 deploy/udev/60-ocellus-dma-heap.rules /etc/udev/rules.d/
udevadm control --reload && udevadm trigger --subsystem-match=dma_heap
install -m 644 deploy/systemd/ocellus.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now ocellus
```

3. Check it: `systemctl is-active ocellus`, `ocellus -version` and
   `ls -l /run/ocellus/` (the socket, group `ocellus`). To send a command
   by hand, build the small Go tool: `go run ./tools/ocellusctl STATUS`.
4. Install tintype the same way (its README has the commands), then restart
   ocellus once so it can write photos below `/var/lib/tintype`:
   `systemctl restart ocellus`.

Update: repeat step 2 with the new tag.

## Configuration

ocellus has no command-line options to learn; it is configured by the systemd
unit (`deploy/systemd/ocellus.service`) and an optional environment file.

| Setting | Where | Default | What it does |
|---|---|---|---|
| `OCELLUS_CAMERA_WAIT` | `/etc/ocellus/env` | 30 (seconds) | How long to look for a camera at start-up before failing with "no camera detected". `0` = do not wait. |
| `OCELLUS_TUNING_FILE` | the unit | `/var/lib/tintype/ocellus/tuning` | A file with one line, the name of a libcamera tuning file such as `ov5647_noir.json` (the colour profile). |
| `OCELLUS_STILL_DIR` | the unit | `/var/lib/tintype` | The one directory `STILL` may write in. |
| `LIBCAMERA_RPI_TUNING_FILE` | set by ocellus, or by root in `/etc/ocellus/env` | libcamera's default | The tuning file libcamera loads. |

Files: the socket and focus images are in `/run/ocellus/`, the exposure memory
in `/var/lib/ocellus/`, and the optional environment in `/etc/ocellus/env`
(root's: `root:root`, mode 644; no client writes it).

The colour profile (libcamera tuning file) comes from a file of the client's,
`OCELLUS_TUNING_FILE` (set in the unit: `/var/lib/tintype/ocellus/tuning`). It
holds one line, only a name like `ov5647_noir.json`. At start-up ocellus
accepts the name only if it is at most 100 bytes of `A-Z a-z 0-9 _ . -`, does
not start with `.`, ends in `.json` and is a file in
`/usr/share/libcamera/ipa/rpi/vc4`; then it sets `LIBCAMERA_RPI_TUNING_FILE`
to that file. Otherwise it logs a warning and starts with the default. No
file: libcamera's default, or what root set in `/etc/ocellus/env`.

It runs as its own user `ocellus` (in group `video` for the camera) in a
systemd sandbox (`deploy/systemd/ocellus.service`); clients reach the socket
through group `ocellus`. `STILL` writes only inside one directory,
`OCELLUS_STILL_DIR` (default `/var/lib/tintype`, set in the unit): every path
must be absolute, normalised and, with symlinks resolved, inside it, or the
reply is `ERR`.

At start-up, if no camera is found yet (after a reboot the kernel may still be
setting it up), ocellus logs one warning and looks again every second for up
to 30 s before failing with "no camera detected". Set
`OCELLUS_CAMERA_WAIT=<seconds>` in `/etc/ocellus/env` to change that (`0` =
do not wait).

## How it works, in detail

* **One camera pipeline, shared.** One sensor mode with two outputs: a
  full-resolution still stream and a 1280×960 live stream encoded by the Pi's
  hardware H.264 encoder. Live video, photos and focus measurements all come
  from the same running camera, so they never fight over it.
* **Full-resolution photos from the live pipeline**, with the same exposure
  as the live view: 1.8 s with the camera running, 2.9 s from cold, 1.6 s
  when a client sends `WAKE` a few seconds ahead (Pi Zero W, 5 MP OV5647).
  Photos are encoded with libjpeg-turbo after a single copy out of camera
  memory (the hardware JPEG encoder stops at 1920 px).
* **On demand.** The camera starts with the first client and stops 10 s after
  the last one; hung pipelines are detected and restarted.
* **Fast, stable auto exposure.** Starts from the last converged exposure
  (saved across restarts, one per profile such as day and night) and waits
  for libcamera to report convergence, so a photo taken from cold is neither
  black nor washed out.
* **Focus assist.** Sharpness score, motion detection and a full-resolution
  crop of a box you choose, twice a second on a Pi Zero; the box follows the
  subject if the camera moves. The crop and an overview of the frame are
  JPEG-encoded on the VideoCore, so the CPU only measures.
* **Date and time burned into the live video** (configurable corner), drawn
  before hardware encoding.
* **Camera Module v2 (IMX219), OV5647 (incl. NoIR), HQ (IMX477), Camera Module 3
  (IMX708, autofocus: code paths present, untested)**, auto-detected.

Supported boards: Pi Zero W / Zero 2 W / 3 / 4 (the VideoCore hardware H.264
encoder). Not the Pi 5, which has no hardware H.264 encoder.

## Protocol

A Unix socket, `/run/ocellus/ocellus.sock`: one command per line, one reply line per
command. Full description in [`src/protocol.h`](src/protocol.h).

```
STATUS                          -> OK version=.. protocol=.. model=.. running=.. exposure=.. ...
SET key=value [key=value ...]   -> OK | ERR message        (brightness, ev, awb, fps, bitrate, zoom, profile, ...)
                                   (stamp=<corner> places the live time stamp; stamptext=<text> adds a line after it,
                                    percent-encoded, e.g. Kitchen%20cam: RFD 0004)
STILL <jpeg> <thumb|-> [quality [x y [w h]]] [preview=<path> [preview-width=<n> [preview-height=<n>]]]
                                -> OK width=.. height=.. exposure=.. gain=.. lux=.. sharpness=.. previewwidth=.. previewheight=..
                                   (width and height together make the preview exactly that size, the live frame
                                    centre-cropped; never upscaled: a smaller live frame keeps its own size)
FOCUS <x> <y> [<w> <h>]         -> OK seq=.. score=.. motion=.. stable=.. x=.. y=.. tracking=..
AF                              -> OK   (one autofocus scan, cameras with a focus motor)
WAKE                            -> OK   (start the camera now, e.g. before a scheduled photo)
STREAM                          -> OK, then framed H.264: [u32 length][i64 timestamp_us][u8 keyframe][data]
```

`profile=<name>` (1–24 letters, digits, `_` or `-`; `default` until set)
tells ocellus which of the client's profiles (e.g. `day`, `night`) is now in
force. It changes no camera setting: ocellus remembers the last converged
exposure per profile, and on a switch, or the next start, begins auto
exposure from that profile's. Send it on the same line as the profile's
settings (`SET profile=night ev=1 awb=auto`); it applies after the line's
other keys, whatever their order. `STATUS` reports `profile=`.
See [RFD 0003](docs/rfd/0003-exposure-memory-per-profile.md).

`protocol=` is the protocol version. It is bumped only when a change would
break a client written for the previous one (a command or reply field removed
or changed in meaning); new commands and fields don't bump it. Clients should
check it on connect.

`STATUS` also reports the focus box limits in sensor pixels, so clients need no copy:
`focusminw=`/`focusminh=` (smallest box) and `focusdefw=`/`focusdefh=` (default box).

`tools/ocellusctl` sends one command from the shell, for testing:
`ocellusctl STATUS`.

## Benchmarks

![ocellus benchmarks on a Raspberry Pi Zero W: focus assist per reading before and after, and CPU cost](docs/img/benchmarks.svg)

Raspberry Pi Zero W (one ARMv6 core, no NEON), OV5647: stills 2592×1936,
live 1280×960 at 8 fps. CPU is % of the single core, 30 s averages from
`/proc` (tintype's `tools/pi-cpu.sh`).

| ocellus doing | CPU | RAM |
|---|---|---|
| Nothing (camera off) | 0% | 16 MB |
| Live view, 1 or more viewers (ISP, auto exposure, H.264 in hardware, timestamp) | 8% | 17 MB |
| Focus assist, 2 readings/s | 28% | 17 MB |

**Focus assist, per reading** (928×768 box), and what changed it in 0.2.1:

| Step | 0.2.0 | 0.2.1+ | How |
|---|---|---|---|
| Wait for the full-resolution frame | 645 ms | 258 ms | one live request in flight instead of four, while nobody watches live |
| Subject tracking | 66 ms | 34 ms | integer template matching, window means from running sums |
| Sharpness | 30 ms | 16 ms | integer sums (exactly the same score) |
| Crop and overview JPEGs | ~190 ms | ~35 ms, mostly on the VideoCore | hardware encoder kept open; overview only when live view is off, once a second |
| **CPU per reading** | **340 ms** | **135 ms** | |
| **Readings per second** | **~1** | **2** | |

**A photo** (5 MP, quality 93): exposure settles in 0.1 s when the camera is
already running (1.4 s from cold; `WAKE` hides that), the frame arrives
~0.3 s later, JPEG encoding takes ~0.8 s in software, and the thumbnail and
file writes ~0.2 s.

## Build and install

Everything cross-compiles on any machine with Docker; no Pi needed to build.

```sh
make test            # unit tests (focus, tracking, timestamp, seed file), native compiler
make sysroot-debs    # once: the Pi's headers/libs from the Raspbian + Raspberry Pi archives
make build           # ocellus for ARMv6 hard-float (clang + lld in Docker)
make ci              # every CI job, in parallel
```

Maintainer tools (they log in to a Pi over `ssh` as root, or need push rights
on the GitHub repository; the quick start does not use them):

```sh
make install PI=root@mypi          # copy the binary, unit and udev rule over ssh and restart
make deploy PI=root@mypi           # build + install
make deploy-release VERSION=v0.1.0 PI=root@mypi   # install a published release (needs gh)
make release         # maintainers only: merge the release PR, build the tag here, install, e2e
make release-check VERSION=v0.1.0   # the Pi runs exactly the binary GitHub published
```

On the Pi: Raspberry Pi OS / Raspbian trixie with libcamera (preinstalled),
`deploy/systemd/ocellus.service` and `deploy/udev/60-ocellus-dma-heap.rules`.
With `cma=` on the kernel command line the rule also links
`/dev/dma_heap/linux,cma` (libcamera looks for it, and `cma=` renames it).

## Development

* CI runs on GitHub-hosted runners for pushes to `main` and for pull requests.
  `make ci` (`scripts/ci.sh`) runs the same jobs locally, in parallel: commit
  messages, unit tests with g++ and clang++, the ARMv6 build (checked to be
  ARMv6, EABI5, hard-float) and the ocellusctl tool.
* Commits follow [Conventional Commits](https://www.conventionalcommits.org)
  (`feat`, `fix`, `perf`, `refactor`, …), checked by `make ci` and by a local
  hook (`make hooks`).
* [release-please](https://github.com/googleapis/release-please) turns them
  into versions and a changelog. `make release` runs its CLI here through
  GitHub's API: it opens the release PR, the script merges it, release-please
  tags it and creates the release, and the script builds the tag here (the
  build is reproducible: the same cross-compiler image and sysroot give the
  same bytes), attaches `ocellus-linux-armv6` and `SHA256SUMS`, installs it
  and runs tintype's end-to-end checks. `make release-check` confirms the Pi
  runs the published binary. If a rebuild ever differs, the local
  cross-compiler image is out of date:
  `docker build --pull --no-cache -t ocellus-cross cross`.

## Lessons learned

* VideoCore hardware JPEG and H.264 encoders accept at most 1920 px per side.
* Camera (CMA) memory is uncached for the CPU: copy it out in one pass before
  processing (11 s → 70 ms for a 5 MP frame on a Pi Zero).
* A plain libcamera stop/start leaves the OV5647 silent on kernel 6.18:
  reconfigure before every start.
* After a stop, reconfiguring (or even releasing and re-acquiring the camera)
  leaves libcamera's auto exposure frozen at its last values in the next
  session; only a fresh `CameraManager` resets it (~230 ms on a Pi Zero).
* libcamera `Brightness` is a pixel offset, not exposure: use exposure
  compensation (EV) for brighter pictures.
* Opening and configuring a VideoCore encoder costs hundreds of milliseconds;
  encoding a frame costs a few. Keep the device open between frames.
* A full-resolution frame is captured behind every request already queued:
  with four live requests in flight at 8 fps that's ~0.6 s. Hold some back
  when nobody needs the live frames.
* On ARMv6 per-pixel loops in `double` are slow (VFP, no NEON). Integer sums
  give identical results several times faster.

## Limits

* Early software, tested on a Pi Zero W with an OV5647 camera. Other boards and
  sensors listed above have had little or no testing.
* No Raspberry Pi 5.
* No network endpoints of its own: clients talk to the local Unix socket.

## FAQ

**Do I need tintype?**
No. ocellus alone gives you a Unix socket and the `ocellusctl` test tool. For
a dashboard, photo library and timelapse, install tintype, its client.

**Does it run on a Raspberry Pi 5?**
No. The Pi 5 has no hardware H.264 encoder. Supported boards are the Pi Zero W,
Zero 2 W, 3 and 4.

**Which cameras work?**
Camera Module v2 (IMX219), OV5647 (including NoIR), HQ (IMX477) and Camera
Module 3 (IMX708; autofocus code paths are present but untested), detected
automatically. Only the OV5647 on a Pi Zero W has had real testing.

**Can it be reached over the network?**
Not by itself: it has no network endpoints, only the local Unix socket.
Clients such as tintype add HTTP and RTSP.

**Why C++?**
It talks to libcamera directly and has to fit a Pi Zero W's memory and CPU.
See [ADR 0003](docs/adr/0003-cpp-on-libcamera.md).

**Why does the camera turn off by itself?**
On purpose: it starts with the first client and stops 10 s after the last one.
Send `WAKE` ahead of a scheduled photo to have it ready.

## Documentation

The [`docs/`](docs/README.md) folder holds the design documents: RFDs
(proposals) and ADRs (recorded decisions). The protocol is described in
[`src/protocol.h`](src/protocol.h). Versions and what changed: the
[GitHub Releases](https://github.com/rmsz005/pi-ocellus/releases) page.

## Contributing

Bug reports, ideas and pull requests are welcome. Read
[CONTRIBUTING.md](CONTRIBUTING.md) first, and follow the
[Code of Conduct](CODE_OF_CONDUCT.md).

## Security

Report vulnerabilities privately: see [SECURITY.md](SECURITY.md).

## License

[Apache License 2.0](LICENSE). Third-party notices (the 5x7 font, libraries the
binary links): [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Acknowledgements

Built on [libcamera](https://libcamera.org) and the Raspberry Pi camera stack,
and libjpeg-turbo for JPEG encoding. Releases are automated with
[release-please](https://github.com/googleapis/release-please).

This project was built with AI coding agents.
