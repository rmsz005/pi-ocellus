#include "controls.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>

using namespace libcamera;

namespace {

bool parseFloat(const std::string &s, float &out)
{
	char *end = nullptr;
	out = strtof(s.c_str(), &end);
	return end && *end == '\0' && !s.empty() && std::isfinite(out);
}

bool parseSize(const std::string &s, Size &out)
{
	unsigned w, h;
	char x;
	std::istringstream in(s);
	if (!(in >> w >> x >> h) || x != 'x' || w < 64 || h < 64 || w > 8192 || h > 8192)
		return false;
	out = { w, h };
	return true;
}

template<typename T>
bool oneOf(const std::string &v, std::initializer_list<T> options)
{
	return std::find(options.begin(), options.end(), v) != options.end();
}

} // namespace

std::string parseSetting(Settings &s, const std::string &key, const std::string &value, SettingEffect &effect)
{
	float f;
	bool reconfigure = false;
	effect = SettingEffect::Controls;

	auto num = [&](float lo, float hi, float &dst) -> std::string {
		if (!parseFloat(value, f) || f < lo || f > hi)
			return key + " must be a number between " + std::to_string(lo) + " and " + std::to_string(hi);
		dst = f;
		return "";
	};
	std::string err;
	if (key == "brightness")
		err = num(-1, 1, s.brightness);
	else if (key == "contrast")
		err = num(0, 4, s.contrast);
	else if (key == "saturation")
		err = num(0, 4, s.saturation);
	else if (key == "sharpness")
		err = num(0, 4, s.sharpness);
	else if (key == "ev")
		err = num(-4, 4, s.ev);
	else if (key == "gain")
		err = num(0, 16, s.gain);
	else if (key == "fps")
		err = num(1, 30, s.fps);
	else if (key == "lens")
		err = num(0, 32, s.lens);
	else if (key == "shutter") {
		float us;
		if (!(err = num(0, 1e6, us)).size())
			s.shutterUs = int(us);
	} else if (key == "flicker") {
		float us;
		if (!(err = num(0, 100000, us)).size())
			s.flickerUs = int(us);
	} else if (key == "bitrate") {
		float bps;
		if (!(err = num(100000, 20000000, bps)).size()) {
			s.bitrate = unsigned(bps);
			effect = SettingEffect::Bitrate;
			return "";
		}
	} else if (key == "awb") {
		if (!oneOf(value, { "auto", "incandescent", "tungsten", "fluorescent", "indoor", "daylight", "cloudy" }))
			err = "unknown white balance mode";
		else
			s.awb = value;
	} else if (key == "awbgains") {
		float r, b;
		char comma;
		std::istringstream in(value);
		if (!(in >> r >> comma >> b) || comma != ',' || r < 0 || b < 0 || r > 16 || b > 16)
			err = "awbgains must be red,blue (0,0 = automatic)";
		else
			s.awbGains[0] = r, s.awbGains[1] = b;
	} else if (key == "metering") {
		if (!oneOf(value, { "centre", "spot", "matrix" }))
			err = "metering must be centre, spot or matrix";
		else
			s.metering = value;
	} else if (key == "exposure") {
		if (!oneOf(value, { "normal", "short", "long" }))
			err = "exposure must be normal, short or long";
		else
			s.exposure = value;
	} else if (key == "denoise") {
		if (!oneOf(value, { "off", "fast", "hq" }))
			err = "denoise must be off, fast or hq";
		else
			s.denoise = value;
	} else if (key == "af") {
		if (!oneOf(value, { "manual", "auto", "continuous" }))
			err = "af must be manual, auto or continuous";
		else
			s.af = value;
	} else if (key == "zoom") {
		float z[4];
		char c1, c2, c3;
		std::istringstream in(value);
		if (!(in >> z[0] >> c1 >> z[1] >> c2 >> z[2] >> c3 >> z[3]) || z[2] <= 0.05f || z[3] <= 0.05f ||
		    z[0] < 0 || z[1] < 0 || z[0] + z[2] > 1.001f || z[1] + z[3] > 1.001f)
			err = "zoom must be x,y,w,h within 0..1";
		else
			std::copy(z, z + 4, s.zoom);
	} else if (key == "idr") {
		float n;
		if (!(err = num(1, 300, n)).size() && s.idrFrames != unsigned(n)) {
			s.idrFrames = unsigned(n);
			reconfigure = true; // the encoder reads it at creation
		}
	} else if (key == "stamp") {
		if (!parseCorner(value, s.stamp))
			err = "stamp must be off, top-left, top-right, bottom-left or bottom-right";
	} else if (key == "stamptext") {
		// Percent-encoded (SET values can't hold spaces); printable ASCII.
		const std::string text = percentDecode(value);
		if (text.size() > 60 || std::any_of(text.begin(), text.end(), [](char c) { return c < ' ' || c > '~'; }))
			err = "stamptext must be at most 60 printable characters (percent-encoded)";
		else
			s.stampText = text;
	} else if (key == "hflip" || key == "vflip") {
		bool &flip = key == "hflip" ? s.hflip : s.vflip;
		if (value != "0" && value != "1")
			err = key + " must be 0 or 1";
		else if (flip != (value == "1"))
			flip = value == "1", reconfigure = true;
	} else if (key == "live" || key == "still") {
		Size size;
		if (value == "auto" && key == "still")
			size = {};
		else if (!parseSize(value, size) || size.height % 16)
			err = key + " must be WxH with a height that is a multiple of 16";
		Size &cur = key == "live" ? s.live : s.still;
		if (err.empty() && cur != size)
			cur = size, reconfigure = true;
	} else {
		err = "unknown setting " + key;
	}
	if (reconfigure)
		effect = SettingEffect::Reconfigure;
	return err;
}

ControlList buildControls(const Settings &s, const ControlInfoMap &info, bool hasFocusMotor)
{
	ControlList c(controls::controls);
	auto setIf = [&](const auto &ctrl, auto value) {
		if (info.count(&ctrl))
			c.set(ctrl, value);
	};
	setIf(controls::Brightness, s.brightness);
	setIf(controls::Contrast, s.contrast);
	setIf(controls::Saturation, s.saturation);
	setIf(controls::Sharpness, s.sharpness);
	setIf(controls::ExposureValue, s.ev);

	setIf(controls::ExposureTimeMode, int32_t(s.shutterUs > 0 ? controls::ExposureTimeModeManual
								   : controls::ExposureTimeModeAuto));
	if (s.shutterUs > 0)
		setIf(controls::ExposureTime, int32_t(s.shutterUs));
	setIf(controls::AnalogueGainMode,
	      int32_t(s.gain > 0 ? controls::AnalogueGainModeManual : controls::AnalogueGainModeAuto));
	if (s.gain > 0)
		setIf(controls::AnalogueGain, s.gain);

	static const std::map<std::string, int32_t> metering{
		{ "centre", controls::MeteringCentreWeighted },
		{ "spot", controls::MeteringSpot },
		{ "matrix", controls::MeteringMatrix },
	};
	static const std::map<std::string, int32_t> exposure{
		{ "normal", controls::ExposureNormal },
		{ "short", controls::ExposureShort },
		{ "long", controls::ExposureLong },
	};
	setIf(controls::AeMeteringMode, metering.at(s.metering));
	setIf(controls::AeExposureMode, exposure.at(s.exposure));
	if (s.flickerUs > 0) {
		setIf(controls::AeFlickerMode, int32_t(controls::FlickerManual));
		setIf(controls::AeFlickerPeriod, int32_t(s.flickerUs));
	} else {
		setIf(controls::AeFlickerMode, int32_t(controls::FlickerOff));
	}

	bool fixedColour = s.awbGains[0] > 0 && s.awbGains[1] > 0;
	setIf(controls::AwbEnable, !fixedColour);
	if (fixedColour) {
		setIf(controls::ColourGains, Span<const float, 2>(s.awbGains, 2));
	} else {
		static const std::map<std::string, int32_t> awb{
			{ "auto", controls::AwbAuto },		   { "incandescent", controls::AwbIncandescent },
			{ "tungsten", controls::AwbTungsten },	   { "fluorescent", controls::AwbFluorescent },
			{ "indoor", controls::AwbIndoor },	   { "daylight", controls::AwbDaylight },
			{ "cloudy", controls::AwbCloudy },
		};
		setIf(controls::AwbMode, awb.at(s.awb));
	}

	static const std::map<std::string, int32_t> denoise{
		{ "off", controls::draft::NoiseReductionModeOff },
		{ "fast", controls::draft::NoiseReductionModeFast },
		{ "hq", controls::draft::NoiseReductionModeHighQuality },
	};
	setIf(controls::draft::NoiseReductionMode, denoise.at(s.denoise));

	int64_t frameUs = int64_t(1e6 / s.fps);
	const int64_t limits[2] = { frameUs, frameUs };
	setIf(controls::FrameDurationLimits, Span<const int64_t, 2>(limits, 2));

	if (info.count(&controls::ScalerCrop)) {
		Rectangle max = info.at(&controls::ScalerCrop).max().get<Rectangle>();
		Rectangle crop(max.x + int(s.zoom[0] * max.width), max.y + int(s.zoom[1] * max.height),
			       unsigned(s.zoom[2] * max.width), unsigned(s.zoom[3] * max.height));
		c.set(controls::ScalerCrop, crop);
	}

	if (hasFocusMotor) {
		if (s.af == "manual") {
			c.set(controls::AfMode, int32_t(controls::AfModeManual));
			setIf(controls::LensPosition, s.lens);
		} else {
			c.set(controls::AfMode,
			      int32_t(s.af == "continuous" ? controls::AfModeContinuous : controls::AfModeAuto));
		}
	}
	return c;
}

void readFrameMeta(const ControlList &md, bool hasFocusMotor, FrameMeta &meta)
{
	meta.exposureUs = md.get(controls::ExposureTime).value_or(0);
	meta.gain = md.get(controls::AnalogueGain).value_or(0);
	if (auto cg = md.get(controls::ColourGains)) {
		meta.colourGains[0] = (*cg)[0];
		meta.colourGains[1] = (*cg)[1];
	}
	meta.colourTemp = md.get(controls::ColourTemperature).value_or(0);
	meta.lux = md.get(controls::Lux).value_or(0);
	meta.focusFom = md.get(controls::FocusFoM).value_or(0);
	if (hasFocusMotor) {
		meta.lensPosition = md.get(controls::LensPosition).value_or(-1);
		meta.afState = md.get(controls::AfState).value_or(-1);
	}
}

std::string percentDecode(const std::string &s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); i++) {
		if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) {
			out += char(std::stoi(s.substr(i + 1, 2), nullptr, 16));
			i += 2;
		} else {
			out += s[i];
		}
	}
	return out;
}

std::string percentEncode(const std::string &s)
{
	static const char hex[] = "0123456789ABCDEF";
	std::string out;
	for (unsigned char c : s) {
		if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == ':') {
			out += char(c);
		} else {
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 15];
		}
	}
	return out;
}
