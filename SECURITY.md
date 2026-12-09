# Security

## Reporting a vulnerability

Please do not open a public issue for a security problem. Use GitHub's
private vulnerability reporting: on the repository page choose
**Security > Report a vulnerability** (a private security advisory). Say what
you found, how to reproduce it and the version (`ocellus -version`).

You get an answer within a week. A fix is released as a normal patch release
and credited in the advisory, unless you prefer not to be named. Only the
latest release is supported. Problems in tintype (the dashboard) go to the
tintype repository in the same way.

## Trust model

ocellus is a local service. **It has no network port.** It listens only on a
Unix socket, `/run/ocellus/ocellus.sock`, and anything that can open that
socket is trusted completely: it can read the camera, change its settings and
make ocellus write JPEG files.

* **Socket permissions.** The socket's directory `/run/ocellus` is mode 0750,
  owner `ocellus`, group `ocellus`. Only root, ocellus and members of group
  `ocellus` (tintype's user) can connect. Do not add other users to that group.
  The protocol has no login of its own.
* **Where it writes.** `STILL` writes only inside one directory,
  `OCELLUS_STILL_DIR` (default `/var/lib/tintype`). Paths must be absolute and
  normalised and, with symlinks resolved, inside it; otherwise the reply is
  `ERR`. The systemd unit also makes everything else read-only.
* **Its environment is root's.** `/etc/ocellus/env` (systemd's
  `EnvironmentFile=`) can set any variable, `LD_PRELOAD` too, so only root
  writes it (`root:root`, mode 644). A client picks the colour profile in its
  own file, `OCELLUS_TUNING_FILE`: ocellus reads only a name from it and
  accepts it only when it is a file in `/usr/share/libcamera/ipa/rpi/vc4`
  (README, `src/tuning_file.h`).
* **Its own user and a sandbox.** It runs as system user `ocellus` (group
  `video` for the camera devices), not as root, with
  `deploy/systemd/ocellus.service`: read-only system, private `/tmp`, no new
  privileges, no capabilities, only Unix and netlink sockets (no IP),
  restricted system calls. Each option is explained in the unit's comments.

## What a default install exposes

Nothing on the network. The only interface is the socket above. Whatever you
put in front of it (tintype's dashboard, RTSP) has its own exposure: see
tintype's `SECURITY.md`.
