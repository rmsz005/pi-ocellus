// The exposure seeds on disk: one per camera model and profile (the client's
// name for the settings in force, e.g. "day" or "night"), so a switch to a
// profile starts auto exposure from that profile's last converged values.
// Pure, no camera dependencies (unit-tested); ExposureSeed reads and writes it.
//
// File format, one seed per line, most recently saved first:
//   <model> <profile> <exposureUs> <gain> <red gain> <blue gain>
// A line without a profile (<model> <exposureUs> <gain> <red> <blue>, the
// format before profiles) is the "default" profile's.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

struct Seed {
	int exposureUs = 0;
	float gain = 0, colourGains[2] = { 0, 0 };
	bool valid() const { return exposureUs > 0 && gain > 0; }
};

// The profile before any SET profile=.
constexpr const char *kDefaultProfile = "default";
// Seeds kept in the file; the least recently saved ones are dropped.
constexpr size_t kMaxSeeds = 16;

// 1 to 24 characters from A-Z a-z 0-9 _ -.
bool validProfileName(const std::string &name);

class SeedTable {
public:
	// Reads the file's contents, skipping lines it doesn't understand.
	static SeedTable parse(const std::string &text);
	std::string format() const;

	// The seed for model and profile, or nullptr.
	const Seed *find(const std::string &model, const std::string &profile) const;
	// Stores a valid seed as the most recent one, dropping the oldest beyond kMaxSeeds.
	void put(const std::string &model, const std::string &profile, const Seed &seed);
	size_t size() const { return entries_.size(); }

private:
	struct Entry {
		std::string model, profile;
		Seed seed;
	};
	std::vector<Entry> entries_; // most recent first
};
