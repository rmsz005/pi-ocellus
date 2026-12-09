// Spot tracking for focus assist: remembers a small picture (template) of the
// spot and finds it again in each new frame, so the measured box follows the
// subject when the camera shifts. Pure, no camera dependencies (unit-tested).
//
// Not thread-safe: FocusAssist keeps the Tracker under CameraService::mutex_
// and runs locate() on a copy of the template without it.
#pragma once

#include <cstdint>
#include <vector>

struct TrackTemplate {
	std::vector<uint8_t> px;
	unsigned width = 0, height = 0;
};

// Geometry of one search, sensor px.
struct TrackWindow {
	unsigned frameW, frameH; // the whole frame
	unsigned boxW, boxH;	 // the measured box
	unsigned x0, y0, w, h;	 // search region: the box plus a margin, clamped to the frame, even
};

// The search region around a box of boxW x boxH centred on (x, y) (0..1).
TrackWindow trackWindow(float x, float y, unsigned boxW, unsigned boxH, unsigned frameW, unsigned frameH);

// Where the spot is in one frame.
struct TrackStep {
	int ex = 0, ey = 0;	   // top-left of the box inside the search region
	float x = 0.5f, y = 0.5f;  // centre of the spot, fractions of the frame
	bool matched = true;	   // false: the template was not found (position unchanged)
	TrackTemplate newTemplate; // first frame for a spot: its template; else empty
};

// Finds the spot last seen at (x, y) in the luma of the search region (win.w x
// win.h, stride win.w). With no template yet, captures one instead.
TrackStep locate(const uint8_t *region, const TrackWindow &win, float x, float y, const TrackTemplate &tmpl);

// Tracking state for the current spot.
class Tracker {
public:
	// A new spot: forget the template and start at (x, y).
	void reset(float x, float y);
	const TrackTemplate &tmpl() const { return tmpl_; }
	// Applies one frame's result (takes its new template, if any).
	void update(TrackStep &step);
	float x() const { return x_; }
	float y() const { return y_; }
	// Missed the spot in the last few frames.
	bool lost() const;

private:
	TrackTemplate tmpl_;
	float x_ = 0.5f, y_ = 0.5f;
	int lost_ = 0; // consecutive misses
};
