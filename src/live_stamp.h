// The date/time burned into live video: keeps the live buffers mapped for
// writing and draws the stamp (stamp.h) into each frame before it goes to the
// H.264 encoder. Owned by CameraService and used with its mutex_ held (map and
// unmap also under buffersMutex_, as part of reallocating the buffers).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <libcamera/libcamera.h>

#include "stamp.h"

class LiveStamp {
public:
	LiveStamp() = default;
	~LiveStamp() { unmap(); }
	LiveStamp(const LiveStamp &) = delete;
	LiveStamp &operator=(const LiveStamp &) = delete;

	// Maps the live buffers for writing. A failed mapping only loses the
	// timestamp. Unmap before the allocator frees them.
	void map(const std::vector<std::unique_ptr<libcamera::FrameBuffer>> &buffers);
	void unmap();
	// Draws the wall-clock time into a live frame (nothing for Corner::Off or an unmapped buffer).
	// extra, if not empty, is drawn after the time.
	void draw(const libcamera::FrameBuffer *buf, const libcamera::StreamConfiguration &live, Corner corner, const std::string &extra);

private:
	struct Mapping {
		uint8_t *base;
		size_t len;
	};
	std::unordered_map<const libcamera::FrameBuffer *, Mapping> maps_;
	StampMask mask_;
};
