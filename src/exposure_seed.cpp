#include "exposure_seed.h"

#include "frame_io.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

using namespace libcamera;

namespace {

constexpr const char *kSeedFile = "/var/lib/ocellus/exposure-seed";

} // namespace

void ExposureSeed::load(const std::string &model)
{
	model_ = model;
	std::ifstream f(kSeedFile);
	std::ostringstream text;
	text << f.rdbuf();
	table_ = SeedTable::parse(text.str());
	const Seed *s = table_.find(model_, profile_);
	current_ = s ? *s : Seed{};
}

void ExposureSeed::save()
{
	table_.put(model_, profile_, current_);
	mkdir("/var/lib/ocellus", 0755);
	const std::string text = table_.format();
	writeFileAtomic(kSeedFile, std::vector<uint8_t>(text.begin(), text.end()));
}

void ExposureSeed::select(const std::string &profile)
{
	if (profile == profile_)
		return;
	if (current_.valid())
		save();
	profile_ = profile;
	const Seed *s = table_.find(model_, profile_);
	current_ = s ? *s : Seed{};
}

void ExposureSeed::record(const FrameMeta &meta)
{
	Seed s{ meta.exposureUs, meta.gain, { meta.colourGains[0], meta.colourGains[1] } };
	if (!s.valid())
		return;
	bool first = !current_.valid();
	current_ = s;
	if (first)
		save();
}

void ExposureSeed::apply(ControlList &c, bool autoColour) const
{
	c.set(controls::ExposureTimeMode, int32_t(controls::ExposureTimeModeManual));
	c.set(controls::ExposureTime, int32_t(current_.exposureUs));
	c.set(controls::AnalogueGainMode, int32_t(controls::AnalogueGainModeManual));
	c.set(controls::AnalogueGain, current_.gain);
	if (autoColour && current_.colourGains[0] > 0) {
		c.set(controls::AwbEnable, false);
		c.set(controls::ColourGains, Span<const float, 2>(current_.colourGains, 2));
	}
}
