// The colour profile (libcamera tuning file) a client picks. tintype writes
// only a profile NAME, one line like "ov5647_noir.json", into a file of its
// own (OCELLUS_TUNING_FILE, set in the unit); ocellus reads it once at
// start-up and, if the name is safe and one of the files libcamera ships,
// sets LIBCAMERA_RPI_TUNING_FILE before libcamera starts. A client never
// writes ocellus's environment, so it cannot set LD_PRELOAD or other
// variables. The checks are pure apart from stat/read, so they are
// unit-tested (src/tuning_file_test.cpp).
#pragma once

#include <cstddef>
#include <string>

// Where libcamera's Raspberry Pi (VC4) tuning files are; the only directory a
// name may point into.
constexpr const char *kTuningDir = "/usr/share/libcamera/ipa/rpi/vc4";

// A name longer than this is refused (the shipped ones are ~20 bytes).
constexpr size_t kMaxTuningName = 100;

// Checks the content of the setting file. "" when accepted, and name is the
// profile name; else why not. One trailing newline is dropped; then the name
// must be 1..kMaxTuningName bytes of [A-Za-z0-9_.-], not start with ".", end
// in ".json", and be a regular file in dir.
std::string checkTuningName(const std::string &content, const std::string &dir, std::string &name);

// At most max bytes of s, with anything but printable ASCII replaced by '?',
// so a log line never carries the raw content of a refused file.
std::string sanitisedPrefix(const std::string &s, size_t max = 32);

enum class TuningStatus { Unset, Accepted, Refused };

struct TuningChoice {
	TuningStatus status = TuningStatus::Unset;
	std::string path;   // Accepted: dir + "/" + name
	std::string reason; // Refused: why
};

// Reads the setting file (the value of OCELLUS_TUNING_FILE). Unset or empty,
// or no such file: Unset (libcamera's default, or what root set). Not a plain
// file (a symbolic link, a FIFO), unreadable or a bad name: Refused.
TuningChoice tuningFromSetting(const char *settingFile, const std::string &dir);
