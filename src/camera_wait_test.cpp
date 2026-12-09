// Unit tests for camera_wait.h. Run with `make test`.
#include <cstdio>

#include "camera_wait.h"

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

// A fake world: the camera appears after appearsAfter finds (-1 = never), the
// clock only moves when the code sleeps, and a stop can come at a given sleep.
struct Fake {
	int appearsAfter = -1, stopAtSleep = -1;
	int finds = 0, warnings = 0, sleeps = 0;
	int64_t now = 0;
	CameraWaitHooks hooks()
	{
		CameraWaitHooks h;
		h.find = [this] { return ++finds > appearsAfter && appearsAfter >= 0; };
		h.onWaiting = [this] { warnings++; };
		h.sleepOrStop = [this](int ms) {
			sleeps++;
			if (sleeps == stopAtSleep)
				return true;
			now += ms;
			return false;
		};
		h.nowMs = [this] { return now; };
		return h;
	}
};

int main()
{
	{ // there at once: no warning, no sleep
		Fake f;
		f.appearsAfter = 0;
		CHECK(waitForCamera(f.hooks(), 30000) == WaitResult::Found, "found at once");
		CHECK(f.warnings == 0 && f.sleeps == 0 && f.finds == 1, "no warning/sleep: %d %d %d", f.warnings, f.sleeps, f.finds);
	}
	{ // appears on the 3rd try: one warning
		Fake f;
		f.appearsAfter = 2;
		CHECK(waitForCamera(f.hooks(), 30000) == WaitResult::Found, "found on 3rd try");
		CHECK(f.finds == 3 && f.warnings == 1 && f.now == 2000, "3rd try: finds=%d warnings=%d now=%lld", f.finds, f.warnings, (long long)f.now);
	}
	{ // never: one warning, gives up at the limit
		Fake f;
		CHECK(waitForCamera(f.hooks(), 30000) == WaitResult::TimedOut, "times out");
		CHECK(f.warnings == 1 && f.now == 30000 && f.finds == 31, "timeout: warnings=%d now=%lld finds=%d", f.warnings, (long long)f.now, f.finds);
	}
	{ // limit not a multiple of the interval: the last sleep is shortened
		Fake f;
		CHECK(waitForCamera(f.hooks(), 2500) == WaitResult::TimedOut, "times out 2.5s");
		CHECK(f.now == 2500, "stops exactly at the limit: %lld", (long long)f.now);
	}
	{ // stop requested during the wait: returns at once
		Fake f;
		f.stopAtSleep = 2;
		CHECK(waitForCamera(f.hooks(), 30000) == WaitResult::Stopped, "stopped");
		CHECK(f.sleeps == 2 && f.finds == 2, "no more tries after the stop: sleeps=%d finds=%d", f.sleeps, f.finds);
	}
	{ // wait 0: one look, no warning
		Fake f;
		CHECK(waitForCamera(f.hooks(), 0) == WaitResult::TimedOut, "no wait");
		CHECK(f.warnings == 0 && f.finds == 1 && f.sleeps == 0, "wait 0: %d %d %d", f.warnings, f.finds, f.sleeps);
	}
	// The option.
	CHECK(cameraWaitSeconds(nullptr) == 30 && cameraWaitSeconds("") == 30, "default");
	CHECK(cameraWaitSeconds("5") == 5 && cameraWaitSeconds("0") == 0, "values");
	CHECK(cameraWaitSeconds("-1") == 30 && cameraWaitSeconds("abc") == 30 && cameraWaitSeconds("5x") == 30, "invalid -> default");

	if (failures)
		return 1;
	std::printf("camera_wait_test: ok\n");
	return 0;
}
