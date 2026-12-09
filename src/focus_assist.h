// Focus assist: sharpness of a full-resolution box around a chosen spot, the
// box following the subject when the camera shifts (tracker.h), motion between
// measurements, and the crop plus an overview of the frame as JPEGs for the
// dashboard.
//
// Locking: FocusAssist has no locks of its own. Its members are called with
// CameraService::mutex_ held; the static image steps run on the still thread
// without it, extract() with CameraService::buffersMutex_ held.
#pragma once

#include <cstdint>
#include <vector>

#include <libcamera/libcamera.h>

#include "swjpeg.h"
#include "tracker.h"

// Latest focus measurement: sharpness of a full-resolution crop around the
// chosen spot, and that crop as a JPEG in /run/ocellus/focus.jpg.
struct FocusResult {
	uint64_t seq = 0; // increments with every new measurement
	double score = 0; // higher = sharper; only comparable within one scene and light
	double mean = 0;  // mean luma of the crop
	unsigned width = 0, height = 0;
	// How much the crop changed since the previous measurement (mean absolute
	// difference of 8x8 block averages, 0-255). High = the camera is moving.
	double motion = 0;
	bool stable = false;
	// Spot tracking: where the measured spot is now (it follows the subject if
	// the camera shifts), and 0 = starting, 1 = locked on, 2 = lost.
	float x = 0.5f, y = 0.5f;
	int tracking = 0;
	// The preview JPEG is the crop shrunk by this factor (1 = 100%); large
	// boxes are shrunk for the trip over Wi-Fi, the score is always full-res.
	unsigned previewScale = 1;
};

class FocusAssist {
public:
	// The spot when a frame was queued for measuring. gen changes with every
	// new box from the user, so a frame for an old box is dropped.
	struct Spot {
		float x = 0.5f, y = 0.5f, w = 0, h = 0; // w, h = 0: default box size
		uint64_t gen = 0;
	};

	// One frame's measurement on its way through the still thread.
	struct Measurement {
		Spot spot;
		TrackTemplate tmpl; // the tracking template when it started
		TrackStep track;
		YuvImage crop;
		std::vector<uint8_t> blocks; // 8x8 block averages of the crop, for motion
		FocusResult res;
	};

	// Sets the box (x, y centre, w x h size, fractions of the frame). A new box
	// restarts tracking; repeating the same request keeps the tracked position
	// (which may have followed the subject).
	void request(float x, float y, float w, float h);
	// Starts a new session on the requested box: a fresh tracking template, so
	// one left from an earlier session (in different light) can't report the
	// subject as lost.
	void restart();
	Spot spot() const;
	const FocusResult &result() const { return result_; }

	// A measurement: begin() (false if the box changed since the frame was
	// queued), extract(), analyse(), then finish() publishes the result.
	bool begin(const Spot &spot, Measurement &m) const;
	// Copies the crop out of the still frame, re-centred on the subject if the
	// camera moved, and writes the overview from the live frame (if any).
	// False if the still buffer can't be read.
	static bool extract(Measurement &m, const libcamera::FrameBuffer *stillBuf,
			    const libcamera::StreamConfiguration &still, const libcamera::FrameBuffer *liveBuf,
			    const libcamera::StreamConfiguration &live);
	// Sharpness, motion blocks and the preview JPEG.
	static void analyse(Measurement &m);
	// Frees the hardware JPEG encoders extract() and analyse() keep open.
	// Call on the same (still) thread, once focus assist is idle.
	static void releaseEncoders();
	void finish(Measurement &m);

private:
	// The box as last requested (to spot a new one), and its size.
	float reqX_ = -1, reqY_ = -1, reqW_ = -1, reqH_ = -1;
	float w_ = 0, h_ = 0;
	uint64_t gen_ = 0;
	Tracker tracker_;
	std::vector<uint8_t> blocks_; // previous crop's block averages, for motion
	FocusResult result_;
};
