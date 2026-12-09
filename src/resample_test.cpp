// Unit tests for resample.cpp. Run with `make test`; `make test-asan` runs them
// (and the others) under AddressSanitizer and UndefinedBehaviorSanitizer.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <vector>

#include "resample.h"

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

namespace {

// A source frame in three separate, exactly sized allocations (so a read past
// the end is an AddressSanitizer error), optionally with row padding.
struct Frame {
	std::vector<uint8_t> y, u, v;
	unsigned w, h, strideY, strideUV;
	YuvView view() const { return { y.data(), u.data(), v.data(), w, h, strideY, strideUV }; }
};

Frame makeFrame(unsigned w, unsigned h, const std::function<uint8_t(unsigned, unsigned)> &luma, unsigned pad = 0)
{
	Frame f;
	f.w = w, f.h = h, f.strideY = w + pad, f.strideUV = w / 2 + pad;
	f.y.assign(size_t(f.strideY) * (h - 1) + w, 0);
	f.u.assign(size_t(f.strideUV) * (h / 2 - 1) + w / 2, 90);
	f.v.assign(size_t(f.strideUV) * (h / 2 - 1) + w / 2, 200);
	for (unsigned r = 0; r < h; r++)
		for (unsigned c = 0; c < w; c++)
			f.y[size_t(r) * f.strideY + c] = luma(c, r);
	return f;
}

// Output planes of a resampled image.
struct Planes {
	const uint8_t *y, *u, *v;
	unsigned w, h;
};
Planes planes(const YuvImage &i)
{
	return { i.data.data(), i.data.data() + i.width * i.height, i.data.data() + i.width * i.height * 5 / 4, i.width, i.height };
}

void sizes()
{
	for (auto [w, h] : { std::pair{ 1296u, 968u }, std::pair{ 1440u, 1088u } }) {
		Frame f = makeFrame(w, h, [](unsigned, unsigned) { return uint8_t(100); });
		YuvImage out;
		bool ok = resampleCentred(f.view(), 1280, 960, out);
		CHECK(ok && out.width == 1280 && out.height == 960, "%ux%u -> %ux%u", w, h, out.width, out.height);
		CHECK(out.data.size() == 1280u * 960 * 3 / 2, "%ux%u: %zu bytes", w, h, out.data.size());
	}
}

// A bright frame of 2 (1296 wide: crop 1290.67) or 4 (1088 high: crop 1080) pixels
// around dark content: none of it may reach the output, so the crop is centred
// and takes the margin from both sides.
void centred()
{
	for (auto [w, h] : { std::pair{ 1296u, 968u }, std::pair{ 1440u, 1088u } }) {
		const unsigned mx = w == 1296 ? 2 : 0, my = h == 1088 ? 4 : 0;
		Frame f = makeFrame(w, h, [&](unsigned x, unsigned y) {
			bool border = x < mx || x >= w - mx || y < my || y >= h - my;
			return uint8_t(border ? 255 : 0);
		});
		YuvImage out;
		CHECK(resampleCentred(f.view(), 1280, 960, out), "%ux%u refused", w, h);
		unsigned bright = 0;
		for (size_t i = 0; i < size_t(1280) * 960; i++)
			bright += out.data[i] != 0;
		CHECK(bright == 0, "%ux%u: %u bright pixels leaked in from the margin", w, h, bright);
		// ...and not over-cropped: the first row (1440x1088) or column (1296x968)
		// inside the region reaches the output's edge.
		Frame g = makeFrame(w, h, [&](unsigned x, unsigned y) { return uint8_t((my ? y == my : x == 3) ? 255 : 0); });
		resampleCentred(g.view(), 1280, 960, out);
		CHECK(my ? out.data[100] > 150 : out.data[100 * 1280] > 150, "%ux%u: edge lost (%d)", w, h,
		      my ? out.data[100] : out.data[100 * 1280]);
	}
	// Cropping the sides of a wider source, the top and bottom of a taller one.
	Frame wide = makeFrame(1920, 1080, [](unsigned x, unsigned) { return uint8_t(x < 200 || x >= 1720 ? 255 : 0); });
	Frame tall = makeFrame(1000, 1400, [](unsigned, unsigned y) { return uint8_t(y < 190 || y >= 1210 ? 255 : 0); });
	YuvImage out;
	CHECK(resampleCentred(wide.view(), 1280, 960, out), "wide");
	{
		unsigned bright = 0;
		for (size_t i = 0; i < size_t(1280) * 960; i++)
			bright += out.data[i] != 0;
		CHECK(bright == 0, "wide: %u bright pixels from the margin", bright);
	}
	CHECK(out.width == 1280 && out.height == 960, "wide size");
	CHECK(resampleCentred(tall.view(), 1000, 1000, out) && out.width == 1000 && out.height == 1000, "tall");
	{
		unsigned bright = 0;
		for (size_t i = 0; i < size_t(1000) * 1000; i++)
			bright += out.data[i] != 0;
		CHECK(bright == 0, "tall: %u bright pixels from the margin", bright);
	}
}

void flat()
{
	for (unsigned v : { 0u, 1u, 77u, 128u, 254u, 255u }) {
		Frame f = makeFrame(1440, 1088, [&](unsigned, unsigned) { return uint8_t(v); });
		YuvImage out;
		resampleCentred(f.view(), 1280, 960, out);
		Planes p = planes(out);
		unsigned off = 0;
		for (size_t i = 0; i < size_t(1280) * 960; i++)
			off += p.y[i] != v;
		for (size_t i = 0; i < size_t(640) * 480; i++)
			off += p.u[i] != 90 || p.v[i] != 200;
		CHECK(off == 0, "flat %u: %u samples changed", v, off);
	}
}

void gradients()
{
	for (auto [w, h] : { std::pair{ 1296u, 968u }, std::pair{ 1440u, 1088u } }) {
		// Left to right, and top to bottom, over the full range.
		Frame f = makeFrame(w, h, [&](unsigned x, unsigned y) { return uint8_t((x * 255 / (w - 1) + y * 0) ); });
		Frame g = makeFrame(w, h, [&](unsigned, unsigned y) { return uint8_t(y * 255 / (h - 1)); });
		YuvImage out;
		resampleCentred(f.view(), 1280, 960, out);
		Planes p = planes(out);
		unsigned bad = 0;
		for (unsigned r = 0; r < p.h; r++)
			for (unsigned c = 1; c < p.w; c++)
				bad += p.y[r * p.w + c] < p.y[r * p.w + c - 1];
		CHECK(bad == 0, "%ux%u horizontal gradient: %u decreasing steps", w, h, bad);
		// Symmetric about the centre: the crop is centred.
		unsigned asym = 0;
		for (unsigned c = 0; c < p.w; c++) {
			int s = p.y[c] + p.y[p.w - 1 - c];
			asym += s < 253 || s > 257;
		}
		CHECK(asym == 0, "%ux%u horizontal gradient not symmetric (%u)", w, h, asym);
		resampleCentred(g.view(), 1280, 960, out);
		p = planes(out);
		bad = 0;
		for (unsigned c = 0; c < p.w; c++)
			for (unsigned r = 1; r < p.h; r++)
				bad += p.y[r * p.w + c] < p.y[(r - 1) * p.w + c];
		CHECK(bad == 0, "%ux%u vertical gradient: %u decreasing steps", w, h, bad);
		asym = 0;
		for (unsigned r = 0; r < p.h; r++) {
			int s = p.y[r * p.w] + p.y[(p.h - 1 - r) * p.w];
			asym += s < 253 || s > 257;
		}
		CHECK(asym == 0, "%ux%u vertical gradient not symmetric (%u)", w, h, asym);
	}
}

// Averaging, not picking: a pixel checkerboard comes out mid grey.
void averages()
{
	Frame f = makeFrame(64, 64, [](unsigned x, unsigned y) { return uint8_t((x + y) & 1 ? 255 : 0); });
	YuvImage out;
	CHECK(resampleCentred(f.view(), 32, 32, out), "2:1");
	Planes p = planes(out);
	unsigned off = 0;
	for (size_t i = 0; i < 32 * 32; i++)
		off += p.y[i] < 126 || p.y[i] > 129;
	CHECK(off == 0, "checkerboard 2:1 not grey (%u)", off);
	// Same size: a plain copy, byte for byte.
	Frame g = makeFrame(1280, 960, [](unsigned x, unsigned y) { return uint8_t(x * 7 + y * 13); });
	CHECK(resampleCentred(g.view(), 1280, 960, out), "1:1");
	CHECK(std::equal(g.y.begin(), g.y.end(), out.data.begin()), "1:1 is not a copy");
}

void noUpscale()
{
	YuvImage out;
	out.width = 7; // left alone on a refusal
	Frame small = makeFrame(1280, 720, [](unsigned, unsigned) { return uint8_t(5); });
	CHECK(!resampleCentred(small.view(), 1280, 960, out), "1280x720 upscaled vertically");
	Frame narrow = makeFrame(1200, 1000, [](unsigned, unsigned) { return uint8_t(5); });
	CHECK(!resampleCentred(narrow.view(), 1280, 960, out), "1200x1000 upscaled horizontally");
	Frame ok = makeFrame(1280, 960, [](unsigned, unsigned) { return uint8_t(5); });
	CHECK(resampleCentred(ok.view(), 1280, 960, out), "exact size refused");
	out.width = 7;
	CHECK(!resampleCentred(ok.view(), 1282, 960, out) && !resampleCentred(ok.view(), 0, 960, out) &&
		      !resampleCentred(ok.view(), 1279, 959, out),
	      "bad target accepted");
	CHECK(out.width == 7, "dst touched on a refusal");
}

// Odd and padded sources, exactly sized buffers: run under the sanitizers.
void bounds()
{
	struct Case { unsigned sw, sh, dw, dh, pad; };
	for (Case c : { Case{ 1297, 969, 1280, 960, 0 }, Case{ 1281, 961, 1280, 960, 0 }, Case{ 1296, 968, 1280, 960, 64 },
			Case{ 2, 2, 2, 2, 0 }, Case{ 3, 3, 2, 2, 0 }, Case{ 5, 4, 4, 2, 0 }, Case{ 4000, 3000, 1280, 960, 0 },
			Case{ 1921, 1080, 1280, 960, 8 }, Case{ 100, 1000, 98, 98, 0 } }) {
		Frame f = makeFrame(c.sw, c.sh, [](unsigned x, unsigned y) { return uint8_t(x * 31 + y * 17); }, c.pad);
		YuvImage out;
		bool ok = resampleCentred(f.view(), c.dw, c.dh, out);
		CHECK(ok && out.width == c.dw && out.height == c.dh && out.data.size() == c.dw * c.dh * 3 / 2,
		      "%ux%u -> %ux%u failed", c.sw, c.sh, c.dw, c.dh);
	}
}

} // namespace

int main()
{
	sizes();
	centred();
	flat();
	gradients();
	averages();
	noUpscale();
	bounds();
	if (failures) {
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("resample_test: ok\n");
	return 0;
}
