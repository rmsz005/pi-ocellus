// Times the fixed-size preview against today's path on synthetic frames:
//
//   today      JPEG-encode the live frame as it is (quality 85)
//   resample   resampleCentred to 1280x960 only
//   preview    resample, then JPEG-encode (what STILL preview-height= costs)
//
// Prints milliseconds per frame, the median of N runs. Run it on the Pi:
//   resample-bench [runs] [width height]      (default 15 runs, 1280 960)
// Build: make bench (here) or make build-bench (the Pi's binary).
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../../src/resample.h"
#include "../../src/swjpeg.h"

namespace {

using Clock = std::chrono::steady_clock;

// A smooth picture with sensor-like noise: noise is the worst case for the
// JPEG encoder, so the encode times are an upper bound for real photos.
YuvImage syntheticFrame(unsigned w, unsigned h)
{
	YuvImage img;
	img.width = w, img.height = h;
	img.data.resize(size_t(w) * h * 3 / 2);
	uint32_t s = 2463534242u; // xorshift32
	auto noise = [&] {
		s ^= s << 13, s ^= s >> 17, s ^= s << 5;
		return int(s & 15) - 8;
	};
	for (size_t i = 0; i < img.data.size(); i++) {
		const bool luma = i < size_t(w) * h;
		const unsigned x = luma ? i % w : i % (w / 2) * 2, y = luma ? i / w : (i / (w / 2)) % (h / 2) * 2;
		int v = luma ? int(x * 160 / w + y * 60 / h + 40) : 128 + int(x * 40 / w) - int(y * 20 / h);
		img.data[i] = uint8_t(std::clamp(v + noise(), 0, 255));
	}
	return img;
}

double ms(Clock::time_point a, Clock::time_point b)
{
	return std::chrono::duration<double, std::milli>(b - a).count();
}

double median(std::vector<double> v)
{
	std::sort(v.begin(), v.end());
	return v[v.size() / 2];
}

} // namespace

int main(int argc, char **argv)
{
	const int runs = argc > 1 ? std::max(1, atoi(argv[1])) : 15;
	const unsigned dw = argc > 3 ? unsigned(atoi(argv[2])) : 1280, dh = argc > 3 ? unsigned(atoi(argv[3])) : 960;
	std::printf("median of %d runs, preview %ux%u, JPEG quality 85 (ms per frame)\n", runs, dw, dh);
	std::printf("%-10s %12s %10s %10s %10s %10s\n", "live", "today:encode", "resample", "res+encode", "vs today", "KB (new)");

	for (auto [w, h] : { std::pair{ 1296u, 968u }, std::pair{ 1440u, 1088u } }) {
		const YuvImage live = syntheticFrame(w, h);
		std::vector<double> today, resample, both;
		size_t oldKB = 0, newKB = 0;
		for (int i = 0; i < runs + 1; i++) { // the first run warms the caches and is dropped
			std::vector<uint8_t> jpeg;
			auto t0 = Clock::now();
			swJpegEncode(live.view(), 85, jpeg);
			auto t1 = Clock::now();
			oldKB = jpeg.size() / 1024;
			YuvImage small;
			auto t2 = Clock::now();
			if (!resampleCentred(live.view(), dw, dh, small)) {
				std::printf("%ux%u is smaller than the target\n", w, h);
				return 1;
			}
			auto t3 = Clock::now();
			swJpegEncode(small.view(), 85, jpeg);
			auto t4 = Clock::now();
			newKB = jpeg.size() / 1024;
			if (i) {
				today.push_back(ms(t0, t1));
				resample.push_back(ms(t2, t3));
				both.push_back(ms(t2, t4));
			}
		}
		std::printf("%ux%-5u %12.1f %10.1f %10.1f %+9.0f%% %7zu (%zu)\n", w, h, median(today), median(resample),
			    median(both), (median(both) / median(today) - 1) * 100, newKB, oldKB);
	}
	return 0;
}
