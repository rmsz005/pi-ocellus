// Photo encoding: a full-resolution still frame to a JPEG file (the hardware
// encoder when the size allows, else libjpeg from a copy in RAM), a thumbnail
// from the matching live frame, and optionally the sharpness at a spot.
#pragma once

#include <string>

#include <libcamera/libcamera.h>

#include "controls.h"
#include "swjpeg.h"

struct StillJob {
	std::string jpegPath;
	std::string thumbPath;
	std::string previewPath; // a larger copy for timelapse players (RFD 0013 in tintype); "" = none
	unsigned previewWidth = 0; // at most this wide; 0 = the live frame's width
	unsigned previewHeight = 0; // with previewWidth: exactly width x height (centre-cropped), if the live frame is that large
	int quality = 93;
	bool spot = false; // also measure sharpness in the box at (spotX, spotY)
	float spotX = 0.5f, spotY = 0.5f;
	float spotW = 0, spotH = 0; // box size as a fraction of the frame; 0 = default
};

struct StillResult {
	bool ok = false;
	std::string error;
	unsigned width = 0, height = 0;
	FrameMeta meta;
	bool hardwareJpeg = false;
	double sharpness = -1; // at the job's spot, if requested
	unsigned previewWidth = 0, previewHeight = 0; // the preview as written; 0 = none
	int elapsedMs = 0;
};

// Encodes and writes the photo, filling r (all but meta and elapsedMs), and
// copies the matching live frame to liveCopy when the job wants a thumbnail
// or preview. Reads camera buffers: call with CameraService::buffersMutex_ held.
void encodeStill(const libcamera::FrameBuffer *stillBuf, const libcamera::FrameBuffer *liveBuf,
		 const libcamera::StreamConfiguration &still, const libcamera::StreamConfiguration &live,
		 const StillJob &job, StillResult &r, YuvImage &liveCopy);

// Writes the job's thumbnail and preview from the live frame's copy, in
// software (no locks needed), and reports the preview's size in r. Best effort:
// a failure is logged, not returned.
void writeSmallCopies(const YuvImage &live, const StillJob &job, StillResult &r);
