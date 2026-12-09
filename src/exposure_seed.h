// The exposure seed: the last converged exposure and colour, kept in
// /var/lib/ocellus/exposure-seed so every start (even the first after a reboot)
// begins auto exposure near the answer instead of from scratch. One seed per
// profile (SET profile=), so a night start doesn't begin from the day's
// exposure; the file format is seed_table.h's.
// Plain data, guarded by CameraService::mutex_.
#pragma once

#include <string>

#include <libcamera/libcamera.h>

#include "controls.h"
#include "seed_table.h"

class ExposureSeed {
public:
	// Reads the file and selects the default profile's seed for this camera model.
	void load(const std::string &model);
	// Writes the current seed (if any) and the other profiles' to the file.
	void save();
	// Makes profile's seed the current one, saving the previous profile's first.
	void select(const std::string &profile);
	const std::string &profile() const { return profile_; }
	bool valid() const { return current_.valid(); }
	// Remembers a converged frame's exposure and colour for the current
	// profile; the profile's first one is saved at once.
	void record(const FrameMeta &meta);
	// Controls holding exposure (and colour, with autoColour) at the seed.
	void apply(libcamera::ControlList &c, bool autoColour) const;

private:
	std::string model_, profile_ = kDefaultProfile;
	SeedTable table_;
	Seed current_;
};
