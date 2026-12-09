// Logging to stderr; systemd's journal adds timestamps. Under systemd each
// line starts with an sd-daemon priority prefix (<3> error, <4> warning,
// <6> info) so `journalctl -p err` works (ADR 0010). When stderr is a
// terminal the prefixes are left out, so manual runs stay readable.
#pragma once

#include <unistd.h>

#include <cstdio>
#include <sstream>
#include <string>

enum class LogLevel { Error, Warning, Info };

// Decided once, at start-up (static initialisation): prefixes only when stderr is not a terminal.
inline bool logPrefixes = !isatty(STDERR_FILENO);

// The text to write for one message: every line gets the level's prefix (when
// prefixes is true) and "ocellus: " (and "ERROR: " for errors), and the whole
// ends in a newline. Pure, so it is unit-tested (src/log_test.cpp).
inline std::string formatLog(LogLevel level, const std::string &msg, bool prefixes)
{
	const char *prio = level == LogLevel::Error ? "<3>" : level == LogLevel::Warning ? "<4>" : "<6>";
	const char *label = level == LogLevel::Error ? "ocellus: ERROR: " : "ocellus: ";
	std::string out;
	size_t pos = 0;
	do {
		size_t nl = msg.find('\n', pos);
		if (prefixes)
			out += prio;
		out += label;
		out.append(msg, pos, nl == std::string::npos ? std::string::npos : nl - pos);
		out += '\n';
		pos = nl == std::string::npos ? nl : nl + 1;
	} while (pos != std::string::npos && pos < msg.size());
	return out;
}

// One write per message, so lines from different threads do not interleave.
inline void logWrite(LogLevel level, const std::string &msg)
{
	const std::string line = formatLog(level, msg, logPrefixes);
	fwrite(line.data(), 1, line.size(), stderr);
	fflush(stderr);
}

#define OCELLUS_LOG(level, msg)                    \
	do {                                       \
		std::ostringstream logStream_;     \
		logStream_ << msg;                 \
		logWrite(level, logStream_.str()); \
	} while (0)

// A real failure: camera, encoder or I/O error, or a fatal start-up error.
#define LOG_ERR(msg) OCELLUS_LOG(LogLevel::Error, msg)
// Recoverable, or caused by a client: a fallback, a retry, a bad command, a dropped client.
#define LOG_WARN(msg) OCELLUS_LOG(LogLevel::Warning, msg)
// Everything else.
#define LOG_INFO(msg) OCELLUS_LOG(LogLevel::Info, msg)
