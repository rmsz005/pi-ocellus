// ocellus's settings and libcamera controls, both ways: the user-adjustable
// Settings, parsing and validating SET key=value, building the ControlList
// that applies them, and reading the per-frame metadata ocellus reports.
// Plain functions of their arguments; CameraService calls them with mutex_ held.
#pragma once

#include <string>

#include <libcamera/libcamera.h>

#include "stamp.h"

// User-adjustable settings. Values are applied as libcamera controls, except
// the ones marked "reconfigure" which need the pipeline rebuilt.
struct Settings {
	float brightness = 0, contrast = 1, saturation = 1, sharpness = 1, ev = 0;
	std::string awb = "auto";
	float awbGains[2] = { 0, 0 }; // both > 0: fixed colour, AWB off
	int shutterUs = 0;	      // > 0: fixed exposure time
	float gain = 0;		      // > 0: fixed analogue gain
	std::string metering = "matrix";
	std::string exposure = "normal";
	int flickerUs = 10000; // 50 Hz mains
	std::string denoise = "hq";
	float fps = 10;
	float zoom[4] = { 0, 0, 1, 1 }; // normalised x, y, w, h of the sensor
	std::string af = "auto";	// manual | auto | continuous (cameras with a focus motor)
	float lens = 0;			// lens position in dioptres for manual focus
	unsigned bitrate = 2000000;
	unsigned idrFrames = 20;
	Corner stamp = Corner::BottomLeft;			// date/time burned into live video
	std::string stampText;					// a line after the time, set by the client (RFD 0004)
	bool hflip = false, vflip = false;	       // reconfigure
	libcamera::Size live{ 1280, 960 }, still{ 0, 0 }; // reconfigure; still 0x0 = sensor default
};

// What a changed setting needs to take effect.
enum class SettingEffect {
	Controls,    // new controls for the running camera
	Bitrate,     // only the running H.264 encoder's bitrate
	Reconfigure, // the pipeline rebuilt
};

// Parses and validates one setting into s. Returns an error message (s is
// then unchanged), or "" and sets effect.
std::string parseSetting(Settings &s, const std::string &key, const std::string &value, SettingEffect &effect);

// The controls that apply s, limited to those the camera supports.
libcamera::ControlList buildControls(const Settings &s, const libcamera::ControlInfoMap &info, bool hasFocusMotor);

struct FrameMeta {
	int exposureUs = 0;
	float gain = 0;
	float colourGains[2] = { 0, 0 };
	int colourTemp = 0;
	float lux = 0;
	int focusFom = 0;
	float lensPosition = -1; // -1 when the camera has no focus motor
	int afState = -1;
};

// Updates meta from a completed request's metadata. Missing values read as 0
// (-1 for the focus fields), except colour gains, which keep their last value.
void readFrameMeta(const libcamera::ControlList &md, bool hasFocusMotor, FrameMeta &meta);

// Text in SET values and STATUS, which can't hold spaces (RFD 0004).
std::string percentDecode(const std::string &s);
std::string percentEncode(const std::string &s);
