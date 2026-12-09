// Unit tests for focus.cpp. Run with `make test` (builds natively in Docker).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "focus.h"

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

// Deterministic textured test image ("perlite on soil").
static std::vector<uint8_t> texture(unsigned w, unsigned h, unsigned seed)
{
	std::vector<uint8_t> img(w * h);
	srand(seed);
	for (auto &p : img)
		p = 60 + rand() % 40;
	for (int i = 0; i < 400; i++) { // bright grains
		unsigned cx = rand() % w, cy = rand() % h;
		for (int dy = -2; dy <= 2; dy++)
			for (int dx = -2; dx <= 2; dx++)
				if (cx + dx < w && cy + dy < h)
					img[(cy + dy) * w + cx + dx] = 220;
	}
	return img;
}

static std::vector<uint8_t> blur(const std::vector<uint8_t> &src, unsigned w, unsigned h, int radius)
{
	std::vector<uint8_t> out(src.size());
	for (unsigned y = 0; y < h; y++)
		for (unsigned x = 0; x < w; x++) {
			unsigned sum = 0, n = 0;
			for (int dy = -radius; dy <= radius; dy++)
				for (int dx = -radius; dx <= radius; dx++) {
					int xx = int(x) + dx, yy = int(y) + dy;
					if (xx >= 0 && yy >= 0 && xx < int(w) && yy < int(h))
						sum += src[yy * w + xx], n++;
				}
			out[y * w + x] = sum / n;
		}
	return out;
}

int main()
{
	const unsigned W = 320, H = 240;
	auto sharp = texture(W, H, 1);
	auto soft = blur(sharp, W, H, 1), softer = blur(sharp, W, H, 2);

	// Sharper images score higher, monotonically.
	double s0 = measureSharpness({ sharp.data(), W, H, W }).score;
	double s1 = measureSharpness({ soft.data(), W, H, W }).score;
	double s2 = measureSharpness({ softer.data(), W, H, W }).score;
	CHECK(s0 > s1 && s1 > s2, "sharpness not monotonic: %.1f %.1f %.1f", s0, s1, s2);

	// Brightness changes (auto exposure) barely move the score.
	auto brighter = sharp;
	for (auto &p : brighter)
		p = uint8_t(std::min(255, int(p * 1.15)));
	double sb = measureSharpness({ brighter.data(), W, H, W }).score;
	CHECK(std::fabs(sb - s0) / s0 < 0.25, "brightness moved score too much: %.1f vs %.1f", sb, s0);

	// Template matching finds a shifted spot, including under a brightness change.
	const unsigned tw = 60, th = 45, tx = 120, ty = 90;
	std::vector<uint8_t> tmpl(tw * th);
	for (unsigned y = 0; y < th; y++)
		for (unsigned x = 0; x < tw; x++)
			tmpl[y * tw + x] = sharp[(ty + y) * W + tx + x];
	for (int sx : { -13, 0, 7 })
		for (int sy : { -9, 0, 11 }) {
			std::vector<uint8_t> moved(W * H, 70);
			for (unsigned y = 0; y < H; y++)
				for (unsigned x = 0; x < W; x++) {
					int ox = int(x) - sx, oy = int(y) - sy;
					if (ox >= 0 && oy >= 0 && ox < int(W) && oy < int(H))
						moved[y * W + x] = uint8_t(std::min(255, sharp[oy * W + ox] + 12));
				}
			Match m = findTemplate({ moved.data(), W, H, W }, { tmpl.data(), tw, th, tw }, tx, ty, 20);
			CHECK(m.dx == sx && m.dy == sy, "shift (%d,%d) found as (%d,%d) sad %.1f", sx, sy, m.dx, m.dy, m.sad);
			CHECK(m.sad < 3, "exact match should have low SAD, got %.1f", m.sad);
		}

	// An unrelated image matches poorly.
	auto other = texture(W, H, 99);
	Match bad = findTemplate({ other.data(), W, H, W }, { tmpl.data(), tw, th, tw }, tx, ty, 20);
	CHECK(bad.sad > 8, "unrelated image matched too well: sad %.1f", bad.sad);

	// Downscaling halves dimensions and averages.
	unsigned ow, oh;
	std::vector<uint8_t> flat(8 * 8, 100);
	auto small = downscaleLuma({ flat.data(), 8, 8, 8 }, 4, ow, oh);
	CHECK(ow == 2 && oh == 2 && small[0] == 100, "downscale wrong: %ux%u %d", ow, oh, small[0]);

	// The integer versions agree with the original floating-point formulas.
	for (unsigned seed = 1; seed <= 5; seed++) {
		const unsigned w = 200 + seed * 37, h = 150 + seed * 11;
		auto img = texture(w, h, seed);
		double sum = 0, sumSq = 0, luma = 0;
		unsigned n = 0;
		for (unsigned r = 1; r + 1 < h; r++)
			for (unsigned c = 1; c + 1 < w; c++) {
				const uint8_t *above = img.data() + (r - 1) * w, *row = above + w, *below = row + w;
				int lap = above[c] + below[c] + row[c - 1] + row[c + 1] - 4 * row[c];
				sum += lap;
				sumSq += double(lap) * lap;
				luma += row[c];
				n++;
			}
		const double mean = sum / n, m = luma / n, ref = (sumSq / n - mean * mean) / (m > 1 ? m : 1) * 10;
		Sharpness got = measureSharpness({ img.data(), w, h, w });
		CHECK(std::fabs(got.score - ref) < 1e-9 * ref && std::fabs(got.mean - m) < 1e-9, "sharpness %f, reference %f", got.score, ref);

		// Template matching: the best offset of the reference (double) search.
		auto scene = texture(160, 120, seed + 10);
		const unsigned tw2 = 40, th2 = 30;
		std::vector<uint8_t> t2(tw2 * th2);
		for (unsigned y = 0; y < th2; y++)
			for (unsigned x = 0; x < tw2; x++)
				t2[y * tw2 + x] = uint8_t(std::min(255, scene[(50 + y) * 160 + 63 + x] + 12)); // brighter copy
		Match mt = findTemplate({ scene.data(), 160, 120, 160 }, { t2.data(), tw2, th2, tw2 }, 60, 47, 8);
		CHECK(mt.dx == 3 && mt.dy == 3 && mt.sad < 0.5, "seed %u: matched at %+d,%+d sad %.2f, want +3,+3", seed, mt.dx, mt.dy, mt.sad);
	}

	// The limits STATUS reports are the ones the box functions enforce.
	CHECK(focusLimitsStatus() == "focusminw=96 focusminh=72 focusdefw=480 focusdefh=360", "limits: %s", focusLimitsStatus().c_str());
	CHECK(focusBoxWidth(0, 2592) == kFocusCropW && focusBoxHeight(0, 1944) == kFocusCropH, "default box");
	CHECK(focusBoxWidth(0.001f, 2592) == kFocusMinW && focusBoxHeight(0.001f, 1944) == kFocusMinH, "minimum box");

	std::printf(failures ? "%d test(s) FAILED\n" : "all focus tests passed\n", failures);
	return failures ? 1 : 0;
}
