// Unit tests for tracker.cpp and the focus box geometry in focus.cpp. Run with
// `make test` (builds natively in Docker).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "focus.h"
#include "tracker.h"

static int failures = 0;
#define CHECK(cond, ...)                                     \
	do {                                                 \
		if (!(cond)) {                               \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__);            \
			std::printf("\n");                   \
			failures++;                          \
		}                                            \
	} while (0)

// Deterministic scene with blobs of many sizes, so it has texture at the
// tracker's 8x downscale.
static std::vector<uint8_t> scene(unsigned w, unsigned h, unsigned seed)
{
	std::vector<uint8_t> img(w * h);
	srand(seed);
	for (auto &p : img)
		p = 60 + rand() % 40;
	for (int i = 0; i < 3000; i++) {
		int cx = rand() % w, cy = rand() % h, r = 4 + rand() % 20;
		uint8_t v = 30 + rand() % 200;
		for (int dy = -r; dy <= r; dy++)
			for (int dx = -r; dx <= r; dx++)
				if (dx * dx + dy * dy <= r * r && cx + dx >= 0 && cy + dy >= 0 && cx + dx < int(w) &&
				    cy + dy < int(h))
					img[(cy + dy) * w + cx + dx] = v;
	}
	return img;
}

// The search region of win, copied out of a frame as the focus assist does.
static std::vector<uint8_t> regionOf(const std::vector<uint8_t> &frame, const TrackWindow &win)
{
	std::vector<uint8_t> out(size_t(win.w) * win.h);
	for (unsigned r = 0; r < win.h; r++)
		for (unsigned c = 0; c < win.w; c++)
			out[r * win.w + c] = frame[(win.y0 + r) * win.frameW + win.x0 + c];
	return out;
}

// The frame shifted by (sx, sy) px, brighter, with a flat border.
static std::vector<uint8_t> shifted(const std::vector<uint8_t> &src, unsigned w, unsigned h, int sx, int sy)
{
	std::vector<uint8_t> out(w * h, 70);
	for (unsigned y = 0; y < h; y++)
		for (unsigned x = 0; x < w; x++) {
			int ox = int(x) - sx, oy = int(y) - sy;
			if (ox >= 0 && oy >= 0 && ox < int(w) && oy < int(h))
				out[y * w + x] = uint8_t(std::min(255, src[oy * w + ox] + 10));
		}
	return out;
}

int main()
{
	// Box sizes: default, clamped to the limits and the frame, multiples of 8.
	CHECK(focusBoxWidth(0, 3280) == 480 && focusBoxHeight(0, 2464) == 360, "default box %ux%u",
	      focusBoxWidth(0, 3280), focusBoxHeight(0, 2464));
	CHECK(focusBoxWidth(0.001f, 3280) == 96 && focusBoxHeight(0.001f, 2464) == 72, "min box");
	CHECK(focusBoxWidth(1.0f, 2592) == 2592 && focusBoxHeight(1.0f, 1936) == 1936, "whole frame: %ux%u",
	      focusBoxWidth(1.0f, 2592), focusBoxHeight(1.0f, 1936));
	CHECK(focusBoxWidth(0.9f, 3280) == 2952 && focusBoxHeight(0.9f, 2464) == 2216, "large box");
	CHECK(focusBoxWidth(2.0f, 3280) == 3280, "never more than the frame");
	CHECK(focusPreviewScale(480, 360) == 1 && focusPreviewScale(640, 480) == 1, "normal boxes at 100%%");
	CHECK(focusPreviewScale(648, 480) == 2 && focusPreviewScale(1024, 768) == 2, "large boxes at least halved");
	CHECK(focusPreviewScale(2592, 1936) == 4 && focusPreviewScale(4608, 2592) == 6, "whole frame: %u, %u",
	      focusPreviewScale(2592, 1936), focusPreviewScale(4608, 2592));
	CHECK(focusPreviewScale(96, 1936) == 3, "a tall box: %u", focusPreviewScale(96, 1936));
	CHECK(focusBoxWidth(0.9f, 640) == 576, "box limited by frame: %u", focusBoxWidth(0.9f, 640));
	CHECK(focusBoxWidth(0.1f, 2000) == 200 && focusBoxWidth(0.1f, 2030) % 8 == 0, "fractional box");

	// Windows: centred, clamped inside the frame, even.
	CHECK(windowOrigin(0.5f, 1000, 200) == 400, "centred %u", windowOrigin(0.5f, 1000, 200));
	CHECK(windowOrigin(0.0f, 1000, 200) == 0 && windowOrigin(1.0f, 1000, 200) == 800, "clamped");
	CHECK(windowOrigin(0.5f, 1002, 200) % 2 == 0, "odd origin");

	const unsigned W = 1600, H = 1200;
	auto frame = scene(W, H, 1);
	const unsigned cw = focusBoxWidth(0, W), ch = focusBoxHeight(0, H);

	// The search region is the box plus a margin, inside the frame.
	TrackWindow win = trackWindow(0.5f, 0.5f, cw, ch, W, H);
	CHECK(win.w == cw + 320 && win.h == ch + 320 && win.x0 == (W - win.w) / 2, "region %u,%u %ux%u", win.x0,
	      win.y0, win.w, win.h);
	TrackWindow edge = trackWindow(0.0f, 1.0f, cw, ch, W, H);
	CHECK(edge.x0 == 0 && edge.y0 + edge.h == H, "edge region %u,%u", edge.x0, edge.y0);

	// First frame: captures a template, stays put.
	Tracker t;
	t.reset(0.5f, 0.5f);
	auto region = regionOf(frame, win);
	TrackStep s = locate(region.data(), win, t.x(), t.y(), t.tmpl());
	CHECK(s.matched && !s.newTemplate.px.empty() && s.x == 0.5f && s.y == 0.5f, "first frame");
	CHECK(s.newTemplate.width == cw / 8 && s.newTemplate.height == ch / 8, "template %ux%u",
	      s.newTemplate.width, s.newTemplate.height);
	CHECK(s.ex == int(windowOrigin(0.5f, W, cw)) - int(win.x0), "box in region %d", s.ex);
	t.update(s);
	CHECK(!t.tmpl().px.empty() && !t.lost(), "template kept");

	// The camera shifts: the spot follows the subject.
	const int sx = 48, sy = -32;
	auto moved = shifted(frame, W, H, sx, sy);
	win = trackWindow(t.x(), t.y(), cw, ch, W, H);
	region = regionOf(moved, win);
	s = locate(region.data(), win, t.x(), t.y(), t.tmpl());
	CHECK(s.matched && s.newTemplate.px.empty(), "shift not matched");
	CHECK(std::fabs(s.x - (0.5f + float(sx) / W)) < 1e-4f && std::fabs(s.y - (0.5f + float(sy) / H)) < 1e-4f,
	      "shift found at %.4f,%.4f", s.x, s.y);
	CHECK(s.ex == int(windowOrigin(0.5f, W, cw)) - int(win.x0) + sx, "box moved in region %d", s.ex);
	t.update(s);
	CHECK(t.x() == s.x && t.y() == s.y, "tracker moved");

	// A different scene: misses keep the position, and a few make it "lost".
	auto other = scene(W, H, 99);
	float x = t.x(), y = t.y();
	for (int i = 0; i < 3; i++) {
		CHECK(!t.lost(), "lost too early (%d)", i);
		win = trackWindow(t.x(), t.y(), cw, ch, W, H);
		region = regionOf(other, win);
		s = locate(region.data(), win, t.x(), t.y(), t.tmpl());
		CHECK(!s.matched, "unrelated scene matched (%d)", i);
		t.update(s);
	}
	CHECK(t.lost() && t.x() == x && t.y() == y, "lost after misses");

	// A new spot starts over.
	t.reset(0.25f, 0.75f);
	CHECK(t.tmpl().px.empty() && !t.lost() && t.x() == 0.25f && t.y() == 0.75f, "reset");

	std::printf(failures ? "%d test(s) FAILED\n" : "all tracker tests passed\n", failures);
	return failures ? 1 : 0;
}
