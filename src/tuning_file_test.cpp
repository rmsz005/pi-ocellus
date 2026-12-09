// Unit tests for tuning_file.h. Run with `make test`.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "tuning_file.h"

static int failures = 0;
#define CHECK(cond, ...)                                     \
	do {                                                 \
		if (!(cond)) {                               \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__);            \
			std::printf("\n");                   \
			failures++;                          \
		}                                            \
	} while (0)

static void writeFile(const std::string &path, const std::string &content)
{
	FILE *f = std::fopen(path.c_str(), "wb");
	if (f) {
		std::fwrite(content.data(), 1, content.size(), f);
		std::fclose(f);
	}
}

// The name checkTuningName accepts, or "" when it refuses.
static std::string accepted(const std::string &content, const std::string &dir)
{
	std::string name;
	return checkTuningName(content, dir, name).empty() ? name : std::string();
}

int main()
{
	// A fake tuning directory with two profiles, a directory named like one,
	// and a file outside it.
	char tmpl[] = "/tmp/tuning_file_test.XXXXXX";
	const char *made = mkdtemp(tmpl);
	CHECK(made, "mkdtemp");
	if (!made)
		return 1;
	const std::string root = made, dir = root + "/vc4";
	mkdir(dir.c_str(), 0755);
	mkdir((dir + "/folder.json").c_str(), 0755);
	writeFile(dir + "/ov5647_noir.json", "{}");
	writeFile(dir + "/imx708_wide-v2.json", "{}");
	writeFile(root + "/x.json", "{}");

	// Accepted, with or without one trailing newline.
	CHECK(accepted("ov5647_noir.json", dir) == "ov5647_noir.json", "a good name");
	CHECK(accepted("ov5647_noir.json\n", dir) == "ov5647_noir.json", "a good name and a newline");
	CHECK(accepted("imx708_wide-v2.json\n", dir) == "imx708_wide-v2.json", "- and digits");

	// Refused: paths, odd names, more than one line, NUL, too long, missing.
	CHECK(accepted("../x.json", dir).empty(), "../x.json");
	CHECK(accepted("/etc/x.json", dir).empty(), "/etc/x.json");
	CHECK(accepted(root + "/x.json", dir).empty(), "an absolute path to a real file");
	CHECK(accepted("a/b.json", dir).empty(), "a/b.json");
	CHECK(accepted("vc4/../x.json", dir).empty(), "a path that leaves and returns");
	CHECK(accepted(".json", dir).empty(), ".json alone");
	CHECK(accepted(".hidden.json", dir).empty(), "leading dot");
	CHECK(accepted("ov5647_noir", dir).empty(), "no .json");
	CHECK(accepted("ov5647_noir.json.bak", dir).empty(), "not .json at the end");
	CHECK(accepted("ov5647_noir.JSON", dir).empty(), ".JSON");
	CHECK(accepted("", dir).empty(), "empty");
	CHECK(accepted("\n", dir).empty(), "only a newline");
	CHECK(accepted("ov5647_noir.json\n\n", dir).empty(), "two newlines");
	CHECK(accepted("ov5647_noir.json\nLD_PRELOAD=/x.so\n", dir).empty(), "a second line");
	CHECK(accepted("LD_PRELOAD=/x.so\nov5647_noir.json", dir).empty(), "a first line");
	CHECK(accepted("ov5647_noir.json\r\n", dir).empty(), "CR LF");
	CHECK(accepted(" ov5647_noir.json", dir).empty(), "a space");
	CHECK(accepted(std::string("ov5647_noir.json\0x", 18), dir).empty(), "NUL inside");
	CHECK(accepted(std::string("ov5647\0_noir.json", 17), dir).empty(), "NUL in the middle");
	CHECK(accepted(std::string(kMaxTuningName - 4, 'a') + ".json", dir).empty(), "one byte too long");
	CHECK(accepted("imx219.json", dir).empty(), "not in the directory");
	CHECK(accepted("folder.json", dir).empty(), "a directory, not a file");
	CHECK(accepted("ov5647_noir.json", root + "/nope").empty(), "a missing directory");

	// The length limit is checked before the file: the reason says so.
	const std::string longName = std::string(kMaxTuningName + 1, 'a') + ".json";
	std::string ignored;
	CHECK(checkTuningName(longName, dir, ignored).find("name longer than") == 0, "message: %s",
	      checkTuningName(longName, dir, ignored).c_str());
	// A good name exactly at the limit is fine; one byte more is not, even
	// when such a file exists.
	const std::string maxName = std::string(kMaxTuningName - 5, 'b') + ".json";
	const std::string overName = std::string(kMaxTuningName - 4, 'b') + ".json";
	writeFile(dir + "/" + maxName, "{}");
	writeFile(dir + "/" + overName, "{}");
	CHECK(accepted(maxName, dir) == maxName, "a name of exactly %zu bytes", kMaxTuningName);
	CHECK(accepted(overName, dir).empty(), "a name of %zu bytes", kMaxTuningName + 1);

	// Log text: short, printable only.
	CHECK(sanitisedPrefix("ab\ncd\x01\xff") == "ab?cd??", "%s", sanitisedPrefix("ab\ncd\x01\xff").c_str());
	CHECK(sanitisedPrefix(std::string(40, 'x'), 8) == "xxxxxxxx...", "cut");
	CHECK(checkTuningName("LD_PRELOAD=/x.so\nmore", dir, ignored).find('\n') == std::string::npos,
	      "no newline in the reason");

	// The setting file.
	const std::string setting = root + "/tuning";
	CHECK(tuningFromSetting(nullptr, dir).status == TuningStatus::Unset, "unset");
	CHECK(tuningFromSetting("", dir).status == TuningStatus::Unset, "empty");
	CHECK(tuningFromSetting(setting.c_str(), dir).status == TuningStatus::Unset, "no such file");
	writeFile(setting, "ov5647_noir.json\n");
	TuningChoice c = tuningFromSetting(setting.c_str(), dir);
	CHECK(c.status == TuningStatus::Accepted && c.path == dir + "/ov5647_noir.json", "accepted: %s", c.path.c_str());
	writeFile(setting, "../x.json\n");
	c = tuningFromSetting(setting.c_str(), dir);
	CHECK(c.status == TuningStatus::Refused && c.path.empty(), "refused");
	writeFile(setting, std::string(500, 'a') + ".json");
	c = tuningFromSetting(setting.c_str(), dir);
	CHECK(c.status == TuningStatus::Refused && c.reason.find("longer than") != std::string::npos, "a long file: %s",
	      c.reason.c_str());
	CHECK(c.reason.size() < 200, "a short reason (%zu bytes)", c.reason.size());
	const std::string link = root + "/link";
	writeFile(setting, "ov5647_noir.json");
	CHECK(symlink(setting.c_str(), link.c_str()) == 0, "symlink");
	CHECK(tuningFromSetting(link.c_str(), dir).status == TuningStatus::Refused, "a symbolic link");
	const std::string fifo = root + "/fifo";
	CHECK(mkfifo(fifo.c_str(), 0600) == 0, "mkfifo");
	CHECK(tuningFromSetting(fifo.c_str(), dir).status == TuningStatus::Refused, "a FIFO (and no hang)");
	CHECK(tuningFromSetting(dir.c_str(), dir).status == TuningStatus::Refused, "a directory");

	for (const std::string &f : { setting, link, fifo, root + "/x.json", dir + "/ov5647_noir.json",
				      dir + "/imx708_wide-v2.json", dir + "/" + maxName, dir + "/" + overName })
		unlink(f.c_str());
	rmdir((dir + "/folder.json").c_str());
	rmdir(dir.c_str());
	rmdir(root.c_str());

	if (failures) {
		std::printf("tuning_file_test: %d failure(s)\n", failures);
		return 1;
	}
	std::printf("tuning_file_test: ok\n");
	return 0;
}
