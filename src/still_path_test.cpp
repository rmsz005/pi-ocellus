// Unit tests for still_path.h. Run with `make test`.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "still_path.h"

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

static bool ok(const std::string &path, const std::string &dir)
{
	return checkStillPath(path, dir).empty();
}

int main()
{
	// The directory from the environment.
	CHECK(stillDirFrom(nullptr) == kDefaultStillDir, "unset gives the default");
	CHECK(stillDirFrom("") == kDefaultStillDir, "empty gives the default");
	CHECK(stillDirFrom("photos") == kDefaultStillDir, "relative gives the default");
	CHECK(stillDirFrom("/srv/cam/") == "/srv/cam", "trailing slash dropped: %s", stillDirFrom("/srv/cam/").c_str());
	CHECK(stillDirFrom("/") == "/", "root stays root");

	// A fake data directory: root/data/photos/thumbs, a sibling root/datax,
	// a symlink out (data/photos/out -> root/elsewhere) and one inside
	// (data/link -> data/photos).
	char tmpl[] = "/tmp/still_path_test.XXXXXX";
	const char *made = mkdtemp(tmpl);
	CHECK(made, "mkdtemp");
	if (!made)
		return 1;
	const std::string root = made, data = root + "/data";
	for (const std::string &d : { data, data + "/photos", data + "/photos/thumbs", root + "/datax", root + "/elsewhere" })
		mkdir(d.c_str(), 0755);
	CHECK(symlink((root + "/elsewhere").c_str(), (data + "/photos/out").c_str()) == 0, "symlink out");
	CHECK(symlink((data + "/photos").c_str(), (data + "/link").c_str()) == 0, "symlink in");

	// Allowed: inside, at any depth, and through a symlink that stays inside.
	CHECK(ok(data + "/photos/20261020-120000.jpg", data), "a photo");
	CHECK(ok(data + "/photos/thumbs/20261020-120000.jpg", data), "a thumbnail");
	CHECK(ok(data + "/x.jpg", data), "directly in the directory");
	CHECK(ok(data + "/link/x.jpg", data), "a symlink that stays inside");
	CHECK(ok(data + "/photos/x.jpg", data + "/"), "allowed dir with a trailing slash");

	// Refused.
	CHECK(!ok("", data), "empty");
	CHECK(!ok("photos/x.jpg", data), "relative");
	CHECK(!ok("/etc/passwd", data), "outside");
	CHECK(!ok("/", data), "the root");
	CHECK(!ok(data + "/photos/../../elsewhere/x.jpg", data), "..");
	CHECK(!ok(data + "/photos/..", data), ".. at the end");
	CHECK(!ok(data + "/./photos/x.jpg", data), ".");
	CHECK(!ok(data + "//photos/x.jpg", data), "double slash");
	CHECK(!ok(data + "/photos/", data), "trailing slash");
	CHECK(!ok(data + "/photos/out/x.jpg", data), "a symlink out");
	CHECK(!ok(root + "/datax/x.jpg", data), "a sibling sharing the prefix");
	CHECK(!ok(data + "/missing/x.jpg", data), "a missing directory");
	CHECK(!ok(data + "/photos/x.jpg", root + "/nope"), "a missing allowed dir");
	CHECK(checkStillPath("/etc/passwd", data).find("not inside") == 0, "message: %s", checkStillPath("/etc/passwd", data).c_str());

	// The whole file system, when someone really asks for it.
	CHECK(ok(data + "/photos/x.jpg", "/"), "allowed dir /");

	unlink((data + "/photos/out").c_str());
	unlink((data + "/link").c_str());
	for (const std::string &d : { data + "/photos/thumbs", data + "/photos", data, root + "/datax", root + "/elsewhere", root })
		rmdir(d.c_str());

	if (failures) {
		std::printf("still_path_test: %d failure(s)\n", failures);
		return 1;
	}
	std::printf("still_path_test: ok\n");
	return 0;
}
