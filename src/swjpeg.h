// Software JPEG (libjpeg-turbo) for small images: thumbnails, and a fallback
// when the hardware encoder is unavailable.
#pragma once

#include <cstdint>
#include <vector>

// A YUV420 image whose three planes may live in separate memory.
struct YuvView {
	const uint8_t *y, *u, *v;
	unsigned width, height;
	unsigned strideY, strideUV;
};

// A YUV420 image owning its pixels.
struct YuvImage {
	std::vector<uint8_t> data;
	unsigned width = 0, height = 0;
	YuvView view() const;
};

// Box-filter downscale by an integer factor (2, 4, ...).
YuvImage downscale(const YuvView &src, unsigned factor);

// A copy in normal RAM (e.g. out of uncached camera memory, in one pass).
YuvImage copyImage(const YuvView &src);

bool swJpegEncode(const YuvView &img, int quality, std::vector<uint8_t> &out);
