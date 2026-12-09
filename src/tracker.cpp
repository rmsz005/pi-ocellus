#include "tracker.h"

#include <algorithm>
#include <cstring>

#include "focus.h"

namespace {

// Search this far (full-resolution px) around the spot, on an image downscaled
// so the template is about kTrackTemplateW px wide (at least 8x): the search
// costs the same for any box size. A match worse than kTrackMaxSad doesn't count.
constexpr unsigned kTrackMargin = 160, kTrackTemplateW = 60;
constexpr double kTrackMaxSad = 10.0;
constexpr int kTrackLostAfter = 3; // consecutive misses before reporting "lost"

} // namespace

TrackWindow trackWindow(float x, float y, unsigned boxW, unsigned boxH, unsigned frameW, unsigned frameH)
{
	TrackWindow win;
	win.frameW = frameW;
	win.frameH = frameH;
	win.boxW = boxW;
	win.boxH = boxH;
	win.w = std::min(boxW + 2 * kTrackMargin, frameW) & ~1u;
	win.h = std::min(boxH + 2 * kTrackMargin, frameH) & ~1u;
	win.x0 = windowOrigin(x, frameW, win.w);
	win.y0 = windowOrigin(y, frameH, win.h);
	return win;
}

TrackStep locate(const uint8_t *region, const TrackWindow &win, float x, float y, const TrackTemplate &tmpl)
{
	TrackStep s;
	s.x = x;
	s.y = y;
	const unsigned cw = win.boxW, ch = win.boxH;
	const unsigned kTrackScale = std::max(8u, cw / kTrackTemplateW);
	// Where the box would be inside the region if nothing moved.
	s.ex = int(windowOrigin(x, win.frameW, cw)) - int(win.x0);
	s.ey = int(windowOrigin(y, win.frameH, ch)) - int(win.y0);
	unsigned sw, sh;
	std::vector<uint8_t> small = downscaleLuma({ region, win.w, win.h, win.w }, kTrackScale, sw, sh);
	const unsigned smallTw = cw / kTrackScale, smallTh = ch / kTrackScale;
	const int sx = s.ex / int(kTrackScale), sy = s.ey / int(kTrackScale);
	if (tmpl.px.empty()) {
		// First frame for this spot: remember what it looks like.
		TrackTemplate &t = s.newTemplate;
		t.width = smallTw;
		t.height = smallTh;
		t.px.resize(size_t(t.width) * t.height);
		for (unsigned r = 0; r < t.height; r++)
			memcpy(t.px.data() + r * t.width, small.data() + (sy + r) * sw + sx, t.width);
	} else {
		Match mt = findTemplate({ small.data(), sw, sh, sw }, { tmpl.px.data(), tmpl.width, tmpl.height, tmpl.width },
					sx, sy, int(kTrackMargin / kTrackScale));
		s.matched = mt.sad <= kTrackMaxSad;
		if (s.matched && (mt.dx || mt.dy)) {
			s.ex += mt.dx * int(kTrackScale);
			s.ey += mt.dy * int(kTrackScale);
			s.x = std::clamp(x + float(mt.dx * int(kTrackScale)) / win.frameW, 0.0f, 1.0f);
			s.y = std::clamp(y + float(mt.dy * int(kTrackScale)) / win.frameH, 0.0f, 1.0f);
		}
	}
	return s;
}

void Tracker::reset(float x, float y)
{
	tmpl_.px.clear();
	x_ = x;
	y_ = y;
	lost_ = 0;
}

void Tracker::update(TrackStep &step)
{
	if (!step.newTemplate.px.empty())
		tmpl_ = std::move(step.newTemplate);
	if (step.matched) {
		x_ = step.x;
		y_ = step.y;
		lost_ = 0;
	} else {
		lost_++;
	}
}

bool Tracker::lost() const
{
	return lost_ >= kTrackLostAfter;
}
