#include "focus.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr unsigned kPreviewFullMax = 640, kPreviewMax = 800; // preview sizes, longest side (px)

unsigned boxSize(float frac, unsigned frame, unsigned def, unsigned lo)
{
	unsigned px = frac > 0 ? unsigned(frac * frame + 0.5f) : def;
	return std::clamp(px, std::min(lo, frame), frame) & ~7u;
}

} // namespace

unsigned focusBoxWidth(float frac, unsigned frameWidth)
{
	return boxSize(frac, frameWidth, kFocusCropW, kFocusMinW);
}

unsigned focusBoxHeight(float frac, unsigned frameHeight)
{
	return boxSize(frac, frameHeight, kFocusCropH, kFocusMinH);
}

unsigned focusPreviewScale(unsigned w, unsigned h)
{
	const unsigned side = std::max(w, h);
	if (side <= kPreviewFullMax)
		return 1;
	return std::max(2u, (side + kPreviewMax - 1) / kPreviewMax);
}

unsigned windowOrigin(float centre, unsigned size, unsigned crop)
{
	int o = int(centre * size) - int(crop / 2);
	return unsigned(std::clamp(o, 0, int(size - crop))) & ~1u;
}

// Integer sums (exact, so the score is the same as summing in double): the Pi
// Zero's ARMv6 has no NEON and slow floating point, and this runs on every
// pixel of the box several times a second.
Sharpness measureSharpness(const LumaView &img)
{
	Sharpness s;
	if (img.width < 3 || img.height < 3)
		return s;
	int64_t sum = 0;
	uint64_t sumSq = 0, lumaSum = 0;
	for (unsigned r = 1; r + 1 < img.height; r++) {
		const uint8_t *above = img.data + (r - 1) * img.stride, *row = above + img.stride,
			      *below = row + img.stride;
		int32_t rowSum = 0; // one row can't overflow 32 bits (|lap| <= 1020, width <= 4096)
		uint32_t rowSq = 0, rowLuma = 0;
		for (unsigned c = 1; c + 1 < img.width; c++) {
			int lap = above[c] + below[c] + row[c - 1] + row[c + 1] - 4 * row[c];
			rowSum += lap;
			rowSq += uint32_t(lap * lap);
			rowLuma += row[c];
		}
		sum += rowSum;
		sumSq += rowSq;
		lumaSum += rowLuma;
	}
	const double n = double(img.width - 2) * (img.height - 2);
	double mean = double(sum) / n;
	s.mean = double(lumaSum) / n;
	s.score = (double(sumSq) / n - mean * mean) / (s.mean > 1 ? s.mean : 1) * 10;
	return s;
}

std::vector<uint8_t> downscaleLuma(const LumaView &img, unsigned f, unsigned &outW, unsigned &outH)
{
	outW = img.width / f;
	outH = img.height / f;
	std::vector<uint8_t> out(size_t(outW) * outH);
	const unsigned area = f * f;
	for (unsigned y = 0; y < outH; y++)
		for (unsigned x = 0; x < outW; x++) {
			unsigned sum = 0;
			for (unsigned j = 0; j < f; j++) {
				const uint8_t *row = img.data + (y * f + j) * img.stride + x * f;
				for (unsigned i = 0; i < f; i++)
					sum += row[i];
			}
			out[y * outW + x] = uint8_t(sum / area);
		}
	return out;
}

// Finds tmpl in img by the smallest mean absolute difference after removing
// the brightness difference of each candidate window. Integer arithmetic with
// the brightness offset in 1/16 grey levels, and window means from a table of
// running sums: the same answer as in double, many times faster on ARMv6.
Match findTemplate(const LumaView &img, const LumaView &tmpl, int expectX, int expectY, int radius)
{
	Match best;
	const unsigned tw = tmpl.width, th = tmpl.height;
	const uint32_t n = tw * th;
	uint32_t tsum = 0;
	for (unsigned y = 0; y < th; y++)
		for (unsigned x = 0; x < tw; x++)
			tsum += tmpl.data[y * tmpl.stride + x];
	// integral[(y)(W+1) + x] = sum of img over rows < y, columns < x
	const unsigned W = img.width + 1;
	std::vector<uint32_t> integral(size_t(W) * (img.height + 1), 0);
	for (unsigned y = 0; y < img.height; y++) {
		uint32_t rowSum = 0;
		for (unsigned x = 0; x < img.width; x++) {
			rowSum += img.data[y * img.stride + x];
			integral[(y + 1) * W + x + 1] = integral[y * W + x + 1] + rowSum;
		}
	}
	for (int dy = -radius; dy <= radius; dy++) {
		int y0 = expectY + dy;
		if (y0 < 0 || y0 + int(th) > int(img.height))
			continue;
		for (int dx = -radius; dx <= radius; dx++) {
			int x0 = expectX + dx;
			if (x0 < 0 || x0 + int(tw) > int(img.width))
				continue;
			const uint32_t wsum = integral[(y0 + th) * W + x0 + tw] - integral[y0 * W + x0 + tw] -
					      integral[(y0 + th) * W + x0] + integral[y0 * W + x0];
			// offset = mean(window) - mean(tmpl), in 1/16 grey levels, rounded
			const int32_t off16 = int32_t((int64_t(wsum) - int64_t(tsum)) * 16 / int64_t(n));
			uint32_t sad16 = 0;
			for (unsigned y = 0; y < th; y++) {
				const uint8_t *a = img.data + (y0 + y) * img.stride + x0;
				const uint8_t *b = tmpl.data + y * tmpl.stride;
				for (unsigned x = 0; x < tw; x++) {
					int32_t d = (int32_t(a[x]) - int32_t(b[x])) * 16 - off16;
					sad16 += uint32_t(d < 0 ? -d : d);
				}
			}
			const double sad = double(sad16) / (16.0 * n);
			// Prefer the smallest move on ties, so a static scene never "drifts".
			if (sad < best.sad - 1e-9 ||
			    (sad < best.sad + 1e-9 && std::abs(dx) + std::abs(dy) < std::abs(best.dx) + std::abs(best.dy))) {
				best.sad = sad;
				best.dx = dx;
				best.dy = dy;
			}
		}
	}
	return best;
}

std::string focusLimitsStatus()
{
	return "focusminw=" + std::to_string(kFocusMinW) + " focusminh=" + std::to_string(kFocusMinH) +
	       " focusdefw=" + std::to_string(kFocusCropW) + " focusdefh=" + std::to_string(kFocusCropH);
}
