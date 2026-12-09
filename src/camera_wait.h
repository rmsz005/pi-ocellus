// Waiting for the camera at start-up. After a reboot ocellus can start before
// the kernel has set the camera up; instead of exiting (and being restarted by
// systemd with an error in the journal each time) it looks again every
// second for a bounded time. The logic is here, with the camera search, the
// sleep and the clock injected, so it is unit-tested (src/camera_wait_test.cpp).
#pragma once

#include <cstdint>
#include <cstdlib>
#include <functional>

enum class WaitResult { Found, TimedOut, Stopped };

constexpr int kDefaultCameraWaitSeconds = 30;
constexpr int kCameraWaitIntervalMs = 1000;

// OCELLUS_CAMERA_WAIT (seconds, 0 = do not wait) from /etc/ocellus/env; anything
// invalid or negative gives the default.
inline int cameraWaitSeconds(const char *value)
{
	if (!value || !*value)
		return kDefaultCameraWaitSeconds;
	char *end = nullptr;
	long v = std::strtol(value, &end, 10);
	if (*end || v < 0 || v > 86400)
		return kDefaultCameraWaitSeconds;
	return int(v);
}

struct CameraWaitHooks {
	std::function<bool()> find;                // looks for the camera now
	std::function<void()> onWaiting;           // called once, before the first wait
	std::function<bool(int ms)> sleepOrStop;   // sleeps up to ms; true if a stop was requested
	std::function<int64_t()> nowMs;            // monotonic clock
};

// Looks once; if the camera is missing, looks again every intervalMs for up
// to limitMs in total.
inline WaitResult waitForCamera(const CameraWaitHooks &h, int64_t limitMs, int intervalMs = kCameraWaitIntervalMs)
{
	if (h.find())
		return WaitResult::Found;
	int64_t start = h.nowMs();
	if (limitMs <= 0)
		return WaitResult::TimedOut;
	h.onWaiting();
	for (;;) {
		int64_t left = limitMs - (h.nowMs() - start);
		if (left <= 0)
			return WaitResult::TimedOut;
		if (h.sleepOrStop(left < intervalMs ? int(left) : intervalMs))
			return WaitResult::Stopped;
		if (h.find())
			return WaitResult::Found;
	}
}
