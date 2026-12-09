# Design documents

How ocellus decides things, in writing.

* **RFDs** ([`rfd/`](rfd/)), *Requests for Discussion*: a proposal written
  **before** building anything significant (a new feature, a protocol change,
  a new dependency). It states the problem, the proposal, the alternatives and
  the open questions. States: `discussion` → `committed` (agreed; being or
  been built) or `abandoned`.
* **ADRs** ([`adr/`](adr/)), *Architecture Decision Records*: the short,
  permanent record of a decision once it's made: context, decision,
  consequences. An accepted ADR is never rewritten; a later ADR supersedes it.

A committed RFD ends with an ADR that records its outcome. Small changes need
neither: the commit message is enough.

Cross-repository decisions (the split from tintype, names, licence, release
process) live in [tintype's design documents](https://github.com/rmsz005/pi-tintype/tree/main/docs).

Templates: [`adr/template.md`](adr/template.md), [`rfd/template.md`](rfd/template.md).
Number files sequentially: `0007-short-title.md`.

## Index

| ADR | Decision | Status |
|---|---|---|
| [0001](adr/0001-a-camera-server-owns-the-camera.md) | A camera server owns the camera; clients share it | Accepted |
| [0002](adr/0002-one-pipeline-two-streams.md) | One sensor mode, two streams; stills from the running pipeline | Accepted |
| [0003](adr/0003-cpp-on-libcamera.md) | C++17 directly on libcamera | Accepted |
| [0004](adr/0004-versioned-line-protocol.md) | A line protocol on a Unix socket, with a protocol version | Accepted |
| [0005](adr/0005-pi-zero-to-pi-4-no-pi-5.md) | Pi Zero to Pi 4; no Pi 5 | Accepted |
| [0006](adr/0006-cross-compile-against-archive-sysroot.md) | Cross-compile with clang against a sysroot from the Raspbian archives | Accepted |
| [0007](adr/0007-rename-camd-to-ocellus.md) | Rename camd to ocellus everywhere | Accepted |
| [0008](adr/0008-exposure-memory-per-profile.md) | Remember the last converged exposure per profile | Accepted |
| [0009](adr/0009-timelapse-frames.md) | Timelapse video frames, made by the hardware encoder | Superseded |
| [0010](adr/0010-log-priorities.md) | Log with sd-daemon priority prefixes | Accepted |

| RFD | Proposal | State |
|---|---|---|
| [0001](rfd/0001-standard-endpoints.md) | Standard endpoints: RTSP, HTTP snapshot and control, authentication | discussion |
| [0002](rfd/0002-naming-and-paths.md) | Rename camd to ocellus (binary, socket, service, paths) | committed |
| [0003](rfd/0003-exposure-memory-per-profile.md) | Exposure memory per profile (`SET profile=`) | committed |
