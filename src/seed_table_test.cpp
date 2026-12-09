// Unit tests for seed_table.cpp. Run with `make test`.
#include <cstdio>
#include <string>

#include "seed_table.h"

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

int main()
{
	// Profile names.
	CHECK(validProfileName("default") && validProfileName("night") && validProfileName("Day_2-ir"), "valid names");
	CHECK(validProfileName("a") && validProfileName(std::string(24, 'x')), "1 and 24 characters");
	CHECK(!validProfileName("") && !validProfileName(std::string(25, 'x')), "empty or too long accepted");
	CHECK(!validProfileName("night mode") && !validProfileName("nuit/ir") && !validProfileName("é") &&
		      !validProfileName("a=b") && !validProfileName("a.b"),
	      "bad characters accepted");

	// The format before profiles reads as the default profile.
	SeedTable t = SeedTable::parse("ov5647 33000 4.5 1.6 1.9\n");
	const Seed *s = t.find("ov5647", "default");
	CHECK(t.size() == 1 && s && s->exposureUs == 33000 && s->gain == 4.5f && s->colourGains[0] == 1.6f &&
		      s->colourGains[1] == 1.9f,
	      "legacy line");
	CHECK(!t.find("ov5647", "night") && !t.find("imx219", "default"), "found a seed that isn't there");
	CHECK(SeedTable::parse("ov5647 33000 4.5 1.6 1.9").size() == 1, "legacy line without newline");

	// Profiles, one per line, round trip through format().
	t.put("ov5647", "night", Seed{ 100000, 8, { 1.2f, 1.3f } });
	CHECK(t.format() == "ov5647 night 100000 8 1.2 1.3\nov5647 default 33000 4.5 1.6 1.9\n", "format: %s",
	      t.format().c_str());
	SeedTable u = SeedTable::parse(t.format());
	CHECK(u.format() == t.format(), "round trip: %s", u.format().c_str());
	s = u.find("ov5647", "night");
	CHECK(s && s->exposureUs == 100000 && s->gain == 8 && s->colourGains[1] == 1.3f, "night seed");

	// put() replaces a profile's seed and makes it the most recent.
	t.put("ov5647", "default", Seed{ 20000, 2, { 1.5f, 1.8f } });
	CHECK(t.size() == 2 && t.format().rfind("ov5647 default 20000 2 1.5 1.8\n", 0) == 0, "replaced: %s",
	      t.format().c_str());
	t.put("ov5647", "day", Seed{}); // invalid: ignored
	CHECK(t.size() == 2 && !t.find("ov5647", "day"), "invalid seed stored");

	// Lines it doesn't understand are skipped, duplicates keep the first (most recent).
	SeedTable bad = SeedTable::parse("garbage\n"
					 "ov5647 night 0 8 1 1\n"     // no exposure
					 "ov5647 bad/name 1000 1 1 1\n"
					 "ov5647 night x 8 1 1\n"
					 "imx219 day 5000 1.5 2 2 extra\n"
					 "\n"
					 "imx219 day 5000 1.5 2 2\n"
					 "imx219 day 7000 1.5 2 2\n");
	s = bad.find("imx219", "day");
	CHECK(bad.size() == 1 && s && s->exposureUs == 5000, "bad lines: %s", bad.format().c_str());

	// At most kMaxSeeds, the least recently saved dropped.
	SeedTable many;
	for (int i = 0; i < int(kMaxSeeds) + 3; i++)
		many.put("imx219", "p" + std::to_string(i), Seed{ 1000 + i, 1, { 1, 1 } });
	CHECK(many.size() == kMaxSeeds, "kept %zu", many.size());
	CHECK(!many.find("imx219", "p0") && !many.find("imx219", "p2") && many.find("imx219", "p3") &&
		      many.find("imx219", "p" + std::to_string(kMaxSeeds + 2)),
	      "dropped the wrong seeds");
	std::string longFile;
	for (int i = 0; i < 20; i++)
		longFile += "imx219 p" + std::to_string(i) + " 1000 1 1 1\n";
	CHECK(SeedTable::parse(longFile).size() == kMaxSeeds, "parse keeps more than kMaxSeeds");

	std::printf(failures ? "%d test(s) FAILED\n" : "all seed table tests passed\n", failures);
	return failures ? 1 : 0;
}
