// Where STILL may write. A client names the files of a photo (JPEG, thumbnail,
// preview); ocellus writes them only inside one directory, so a process that
// reaches the socket cannot overwrite any other file. The checks are pure
// path logic plus realpath, so they are unit-tested (src/still_path_test.cpp).
#pragma once

#include <string>

// tintype's data directory: its photos and preset previews are below it.
constexpr const char *kDefaultStillDir = "/var/lib/tintype";

// OCELLUS_STILL_DIR (from the unit or /etc/ocellus/env); empty or not an
// absolute path gives the default. Trailing slashes are dropped.
std::string stillDirFrom(const char *value);

// The directory in force (the environment, read once).
const std::string &stillDir();

// Checks one output path of STILL. "" when it may be written; else why not:
// it must be absolute and normalised (no empty, "." or ".." components, no
// trailing slash), its directory must exist, and that directory, with every
// symlink resolved, must be dir or below it.
std::string checkStillPath(const std::string &path, const std::string &dir);
