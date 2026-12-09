// CPU access to camera frames: read mappings of libcamera's dmabufs, plane
// views into them, and the atomic file writes for the JPEGs made from them.
// No locks of their own: callers hold CameraService::buffersMutex_ while a
// camera buffer is mapped.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <libcamera/libcamera.h>

#include "swjpeg.h"

// Maps a whole dmabuf for CPU reads, with the cache sync the kernel requires.
class DmaMapping {
public:
	DmaMapping(int fd, size_t len);
	~DmaMapping();
	DmaMapping(const DmaMapping &) = delete;
	DmaMapping &operator=(const DmaMapping &) = delete;
	const uint8_t *data() const { return static_cast<const uint8_t *>(ptr_); }

private:
	int fd_;
	size_t len_;
	void *ptr_;
};

// Bytes from the start of the dmabuf to the end of the last plane.
inline size_t bufferLength(const libcamera::FrameBuffer *b)
{
	const auto &p = b->planes();
	return p.back().offset + p.back().length;
}

// The YUV420 planes of buffer b, mapped (or copied) at base.
inline YuvView viewOf(const uint8_t *base, const libcamera::FrameBuffer *b, const libcamera::StreamConfiguration &c)
{
	const auto &p = b->planes();
	unsigned strideUV = c.stride / 2;
	return { base + p[0].offset, base + p[1].offset, base + p[2].offset, c.size.width, c.size.height,
		 c.stride, strideUV };
}

// Writes path.tmp, then renames it over path.
// Writes data to path all at once, durably: never an empty or partial file,
// even after a power cut (flushed to the storage before it's renamed in).
bool writeFileAtomic(const std::string &path, const std::vector<uint8_t> &data);
