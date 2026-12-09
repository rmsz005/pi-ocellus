#include "still_path.h"

#include <climits>
#include <cstdlib>

namespace {

// realpath(3) as a string; "" when the path does not resolve.
std::string resolved(const std::string &path)
{
	char buf[PATH_MAX];
	return realpath(path.c_str(), buf) ? std::string(buf) : std::string();
}

} // namespace

std::string stillDirFrom(const char *value)
{
	std::string d = value ? value : "";
	if (d.empty() || d[0] != '/')
		return kDefaultStillDir;
	while (d.size() > 1 && d.back() == '/')
		d.pop_back();
	return d;
}

const std::string &stillDir()
{
	static const std::string dir = stillDirFrom(getenv("OCELLUS_STILL_DIR"));
	return dir;
}

std::string checkStillPath(const std::string &path, const std::string &dir)
{
	if (path.empty() || path[0] != '/')
		return "not an absolute path: " + path;
	// Every component after the leading '/': none empty, "." or "..".
	for (size_t start = 1; start <= path.size();) {
		size_t end = path.find('/', start);
		if (end == std::string::npos)
			end = path.size();
		const std::string part = path.substr(start, end - start);
		if (part.empty() || part == "." || part == "..")
			return "not a normalised path: " + path;
		start = end + 1;
	}
	const std::string parent = path.substr(0, path.rfind('/'));
	const std::string realParent = resolved(parent.empty() ? "/" : parent);
	if (realParent.empty())
		return "no such directory: " + (parent.empty() ? "/" : parent);
	const std::string realDir = resolved(dir);
	if (realDir.empty())
		return "the photo directory " + dir + " does not exist";
	const bool inside = realDir == "/" || realParent == realDir ||
			    realParent.compare(0, realDir.size() + 1, realDir + "/") == 0;
	if (!inside)
		return "not inside " + dir + ": " + path;
	return "";
}
