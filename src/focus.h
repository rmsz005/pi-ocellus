// Image measurements for focus assist and spot tracking. Pure functions on
// 8-bit luma planes, no camera or libcamera dependencies (unit-tested).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct LumaView {
	const uint8_t *data;
	unsigned width, height, stride;
};

struct Sharpness {
	double score = 0; // variance of the Laplacian / mean luma (x10): higher = sharper
	double mean = 0;  // mean luma
};

// Sharpness of the image. Dividing by brightness keeps small auto-exposure
// changes while turning the lens from moving the score much.
Sharpness measureSharpness(const LumaView &img);

// Box-filter downscale of a luma plane by an integer factor.
std::vector<uint8_t> downscaleLuma(const LumaView &img, unsigned factor, unsigned &outW, unsigned &outH);

struct Match {
	int dx = 0, dy = 0; // offset of the best match from the expected position
	double sad = 1e9;   // mean absolute difference per pixel at the best match (0-255)
};

// Finds tmpl inside img near (expectX, expectY), the expected top-left corner,
// searching offsets up to +-radius. Brightness differences are cancelled by
// comparing mean-subtracted pixels, so auto exposure doesn't break tracking.
Match findTemplate(const LumaView &img, const LumaView &tmpl, int expectX, int expectY, int radius);

// Focus box geometry, sensor px. A box size is a fraction of the frame (0 =
// the default box), from a small minimum up to the whole frame, and a multiple
// of 8 for the motion blocks and the tracker. Shared by focus assist and the
// photo's sharpness at a spot. Even a whole-frame box stays light enough on a
// Pi Zero (about one reading a second, half the CPU).
constexpr unsigned kFocusCropW = 480, kFocusCropH = 360; // default focus box (sensor px)
constexpr unsigned kFocusMinW = 96, kFocusMinH = 72;     // smallest box; no maximum: up to the whole frame

// The limits above as STATUS fields: "focusminw=.. focusminh=.. focusdefw=.. focusdefh=..".
// Clients (the tintype dashboard) take the box limits from here, not their own copy.
std::string focusLimitsStatus();

unsigned focusBoxWidth(float frac, unsigned frameWidth);
unsigned focusBoxHeight(float frac, unsigned frameHeight);

// How much a box's preview is shrunk: 1 (100%, to judge focus pixel by pixel)
// up to 640 px a side; larger boxes by a whole factor of at least 2, to at
// most 800 px a side, so a big box costs the Wi-Fi and the encoder no more
// than a normal one.
unsigned focusPreviewScale(unsigned w, unsigned h);

// Top-left of a window of `crop` px centred on `centre` (0..1), clamped and even.
unsigned windowOrigin(float centre, unsigned size, unsigned crop);
