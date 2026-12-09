// ocellus's command protocol: parsing command lines, running them on the
// CameraService, and formatting replies and the H.264 stream framing.
// Connections, polling and video fan-out are main.cpp's.
//
// One command per line, one reply line per command.
//   STATUS                              -> OK version=.. protocol=.. key=value ...
//                                          focusminw= focusminh= (smallest focus box, sensor px)
//                                          and focusdefw= focusdefh= (default box, used when
//                                          FOCUS gets no size) are the box limits clients use.
//   SET key=value [key=value ...]       -> OK | ERR message
//                                          profile=<name> (1-24 of A-Z a-z 0-9 _ -, initially
//                                          "default") names the settings now in force, e.g.
//                                          day or night: ocellus remembers the converged
//                                          exposure per profile and starts from it. Applied
//                                          after the line's other keys; STATUS reports it.
//   STILL <jpeg-path> <thumb-path|-> [quality [spot-x spot-y [spot-w spot-h]]]
//         [preview=<path>] [preview-width=<n> [preview-height=<n>]]
//                                       -> OK width=.. height=.. ... (when written) | ERR message
//                                          Every path: absolute, normalised, in an existing
//                                          directory inside OCELLUS_STILL_DIR (default
//                                          /var/lib/tintype, symlinks resolved); else ERR.
//                                          preview: a larger copy (the live frame, ~1280 px,
//                                          software JPEG) written before the reply. Older
//                                          versions ignore the options: check the file.
//                                          preview-width alone: shrunk by a whole factor, so
//                                          its size follows the live frame's. With
//                                          preview-height too (both even): exactly that size,
//                                          the live frame centre-cropped to the aspect ratio
//                                          and resampled; if the live frame is smaller in
//                                          either dimension, as with preview-width alone.
//                                          The reply then ends previewwidth= previewheight=
//                                          (the size written; absent without a preview, and
//                                          from versions before this field: read the file).
//   AF                                  -> OK   (start an autofocus scan)
//   WAKE                                -> OK   (start the camera now, e.g. a few seconds
//                                          before a scheduled photo, so exposure has settled
//                                          when STILL comes; it stops after the idle delay)
//   FOCUS <x> <y> [<w> <h>]             -> OK seq=.. score=.. (focus assist; keep calling
//                                          at least every 4 s, crop JPEG in /run/ocellus/focus.jpg)
//   STREAM                              -> OK, then the connection carries H.264:
//                                          repeated [u32 length][i64 timestamp_us][u8 keyframe][data]
//                                          (little endian). Stream clients start at a keyframe.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "camera.h"

// The protocol's version. Bump it when a client built for the previous
// version would misbehave: a command or reply field removed or changed in
// meaning. Adding commands, options or reply fields doesn't need a bump.
constexpr int kProtocolVersion = 2;

// ocellus's own version (the release tag), set at build time.
extern const char *const kOcellusVersion;

struct CommandResult {
	std::string reply;	  // reply line(s) with "\n"; empty when the reply comes later (STILL)
	bool startStream = false; // STREAM: the connection now carries H.264 (the caller adds the viewer)
};

// Delivers a later reply line (without "\n") to the connection that sent the
// command. Called on a worker thread.
using LateReply = std::function<void(std::string line)>;

CommandResult runCommand(CameraService &camera, const std::string &line, const LateReply &later);

// One encoded frame as sent to STREAM connections.
std::shared_ptr<std::string> videoPacket(const uint8_t *data, size_t len, int64_t tsUs, bool keyframe);
