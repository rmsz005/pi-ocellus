// Date/time burned into live video frames: white digits with a dark outline,
// drawn straight into the YUV420 frame before it goes to the H.264 encoder.
// Pure functions, no camera dependencies (unit-tested).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class Corner { Off, TopLeft, TopRight, BottomLeft, BottomRight };

// "off", "top-left", "top-right", "bottom-left", "bottom-right"; false if unknown.
bool parseCorner(const std::string &s, Corner &out);

struct YuvFrame {
	uint8_t *y, *u, *v;
	unsigned width, height, yStride, uvStride;
};

// Pre-rendered text: 0 = untouched, 1 = outline, 2 = text.
struct StampMask {
	std::string text;
	unsigned width = 0, height = 0;
	std::vector<uint8_t> px;
};

// Renders text (printable ASCII; anything else as '?') at scale x the 5x7
// font, with a one-scaled-pixel outline.
StampMask renderStamp(const std::string &text, unsigned scale);

// The stamp's size for a picture of this height, the same share of the
// picture everywhere (live, timelapse frames, and tintype's photos, which
// draw the same font): height/150, at least 2. The margin to the corner is
// three times it.
unsigned stampScale(unsigned height);

// Draws the mask into a corner of the frame (clipped to the frame).
void drawStamp(const YuvFrame &f, const StampMask &m, Corner corner, unsigned margin);
