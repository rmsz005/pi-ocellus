// Unit tests for log.h. Run with `make test`.
#include <cstdio>
#include <string>

#include "log.h"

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
	// Prefix per level, and the message text itself unchanged.
	CHECK(formatLog(LogLevel::Error, "boom", true) == "<3>ocellus: ERROR: boom\n", "error prefix");
	CHECK(formatLog(LogLevel::Warning, "careful", true) == "<4>ocellus: careful\n", "warning prefix");
	CHECK(formatLog(LogLevel::Info, "hello", true) == "<6>ocellus: hello\n", "info prefix");

	// Without prefixes (a terminal): the old format exactly.
	CHECK(formatLog(LogLevel::Error, "boom", false) == "ocellus: ERROR: boom\n", "error plain");
	CHECK(formatLog(LogLevel::Warning, "careful", false) == "ocellus: careful\n", "warning plain");
	CHECK(formatLog(LogLevel::Info, "hello", false) == "ocellus: hello\n", "info plain");

	// Multi-line: every line carries the prefix; a trailing newline adds no empty line.
	CHECK(formatLog(LogLevel::Error, "a\nb", true) == "<3>ocellus: ERROR: a\n<3>ocellus: ERROR: b\n", "multi-line");
	CHECK(formatLog(LogLevel::Warning, "a\nb\n", true) == "<4>ocellus: a\n<4>ocellus: b\n", "trailing newline");
	CHECK(formatLog(LogLevel::Info, "a\n\nb", false) == "ocellus: a\nocellus: \nocellus: b\n", "blank line kept");
	CHECK(formatLog(LogLevel::Info, "", true) == "<6>ocellus: \n", "empty message");

	// The macros stream like std::cerr did.
	logPrefixes = false;
	std::fflush(stderr);
	LOG_INFO("n=" << 42 << " ok");

	std::printf(failures ? "%d test(s) FAILED\n" : "all log tests passed\n", failures);
	return failures ? 1 : 0;
}
