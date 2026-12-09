#include "tuning_file.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool nameChar(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
	       c == '-';
}

} // namespace

std::string sanitisedPrefix(const std::string &s, size_t max)
{
	std::string out;
	for (size_t i = 0; i < s.size() && i < max; i++)
		out += (s[i] >= 0x20 && s[i] < 0x7f) ? s[i] : '?';
	if (s.size() > max)
		out += "...";
	return out;
}

std::string checkTuningName(const std::string &content, const std::string &dir, std::string &name)
{
	std::string n = content;
	if (!n.empty() && n.back() == '\n')
		n.pop_back();
	const std::string shown = "\"" + sanitisedPrefix(n) + "\"";
	if (n.empty())
		return "empty name";
	if (n.size() > kMaxTuningName)
		return "name longer than " + std::to_string(kMaxTuningName) + " bytes: " + shown;
	for (char c : n)
		if (!nameChar(c))
			return "name has a character other than A-Z a-z 0-9 _ . -: " + shown;
	if (n[0] == '.')
		return "name starts with \".\": " + shown;
	const std::string ext = ".json";
	if (n.size() <= ext.size() || n.compare(n.size() - ext.size(), ext.size(), ext) != 0)
		return "not a .json name: " + shown;
	struct stat st;
	const std::string path = dir + "/" + n;
	if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
		return "no colour profile " + n + " in " + dir;
	name = n;
	return "";
}

TuningChoice tuningFromSetting(const char *settingFile, const std::string &dir)
{
	TuningChoice c;
	if (!settingFile || !*settingFile)
		return c;
	const std::string file = settingFile;
	// No symbolic links, and O_NONBLOCK so a FIFO cannot hold up the start.
	int fd = open(file.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0) {
		if (errno == ENOENT)
			return c;
		c.status = TuningStatus::Refused;
		c.reason = "cannot open " + file + ": " + strerror(errno);
		return c;
	}
	struct stat st;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		close(fd);
		c.status = TuningStatus::Refused;
		c.reason = file + " is not a plain file";
		return c;
	}
	// Enough to tell a too-long name from a good one with its newline.
	std::string content;
	char buf[kMaxTuningName + 2];
	for (;;) {
		ssize_t n = read(fd, buf, sizeof buf - content.size());
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		content.append(buf, size_t(n));
		if (content.size() >= sizeof buf)
			break;
	}
	close(fd);
	std::string name;
	const std::string why = checkTuningName(content, dir, name);
	if (!why.empty()) {
		c.status = TuningStatus::Refused;
		c.reason = file + ": " + why;
		return c;
	}
	c.status = TuningStatus::Accepted;
	c.path = dir + "/" + name;
	return c;
}
