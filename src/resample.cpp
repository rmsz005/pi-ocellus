#include "resample.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace {

// Positions are 16.16 fixed point; weights sum to exactly 1 << 16.
constexpr unsigned kOne = 1u << 16;

// For each output sample, the source samples it averages and their weights.
struct Taps {
	std::vector<unsigned> first, count, offset; // per output sample
	std::vector<uint16_t> weight;		    // all taps, back to back
};

// Output sample i covers [origin + i*step, origin + (i+1)*step) of the source
// (16.16), clipped to [0, size) source samples. A source sample's weight is
// its covered share of that span, so a step of exactly 1 copies.
Taps makeTaps(unsigned n, uint64_t origin, uint64_t step, unsigned size)
{
	Taps t;
	t.first.resize(n);
	t.count.resize(n);
	t.offset.resize(n);
	for (unsigned i = 0; i < n; i++) {
		uint64_t a = origin + i * step, b = a + step;
		b = std::min<uint64_t>(b, uint64_t(size) << 16);
		a = std::min(a, b - 1);
		const unsigned i0 = unsigned(a >> 16), i1 = unsigned((b - 1) >> 16);
		t.first[i] = i0;
		t.count[i] = i1 - i0 + 1;
		t.offset[i] = unsigned(t.weight.size());
		const uint64_t span = b - a;
		unsigned sum = 0, widest = 0;
		for (unsigned k = i0; k <= i1; k++) {
			const uint64_t lo = std::max<uint64_t>(a, uint64_t(k) << 16);
			const uint64_t hi = std::min<uint64_t>(b, uint64_t(k + 1) << 16);
			const unsigned w = unsigned(((hi - lo) * kOne + span / 2) / span);
			t.weight.push_back(uint16_t(std::min(w, kOne - 1)));
			sum += w;
			if (w > t.weight[t.offset[i] + widest])
				widest = k - i0;
		}
		// Rounding leaves the sum a few units off: the widest tap takes the difference,
		// so a flat area stays exactly flat. (A lone tap would need 1 << 16, which does
		// not fit a uint16: resamplePlane treats count 1 as a plain copy.)
		int diff = int(kOne) - int(sum);
		t.weight[t.offset[i] + widest] = uint16_t(std::min<int>(65535, int(t.weight[t.offset[i] + widest]) + diff));
	}
	return t;
}

// One plane: horizontal pass over the source rows the output needs (into 8.8
// fixed point), then a vertical pass.
void resamplePlane(const uint8_t *src, unsigned stride, unsigned srcW, unsigned srcH, uint64_t ox, uint64_t oy,
		   uint64_t step, uint8_t *dst, unsigned dw, unsigned dh)
{
	const Taps cols = makeTaps(dw, ox, step, srcW), rows = makeTaps(dh, oy, step, srcH);
	const unsigned row0 = rows.first[0], row1 = rows.first[dh - 1] + rows.count[dh - 1];
	std::vector<uint16_t> mid(size_t(row1 - row0) * dw);
	for (unsigned r = row0; r < row1; r++) {
		const uint8_t *s = src + size_t(r) * stride;
		uint16_t *m = &mid[size_t(r - row0) * dw];
		for (unsigned x = 0; x < dw; x++) {
			const uint8_t *p = s + cols.first[x];
			if (cols.count[x] == 1) {
				m[x] = uint16_t(p[0] << 8);
				continue;
			}
			const uint16_t *w = &cols.weight[cols.offset[x]];
			if (cols.count[x] == 2) { // the common case near 1:1
				m[x] = uint16_t((uint32_t(p[0]) * w[0] + uint32_t(p[1]) * w[1]) >> 8);
				continue;
			}
			uint32_t acc = 0;
			for (unsigned k = 0; k < cols.count[x]; k++)
				acc += uint32_t(p[k]) * w[k];
			m[x] = uint16_t(acc >> 8); // at most 255 * 256
		}
	}
	std::vector<uint32_t> acc(dw);
	for (unsigned y = 0; y < dh; y++) {
		const uint16_t *w = &rows.weight[rows.offset[y]];
		const uint16_t *m = &mid[size_t(rows.first[y] - row0) * dw];
		uint8_t *d = dst + size_t(y) * dw;
		if (rows.count[y] == 1) {
			for (unsigned x = 0; x < dw; x++)
				d[x] = uint8_t((m[x] + 128) >> 8);
			continue;
		}
		if (rows.count[y] == 2) {
			const uint16_t *m1 = m + dw;
			for (unsigned x = 0; x < dw; x++)
				d[x] = uint8_t((uint32_t(m[x]) * w[0] + uint32_t(m1[x]) * w[1] + (1u << 23)) >> 24);
			continue;
		}
		std::fill(acc.begin(), acc.end(), 1u << 23); // rounding
		for (unsigned k = 0; k < rows.count[y]; k++, m += dw)
			for (unsigned x = 0; x < dw; x++)
				acc[x] += uint32_t(m[x]) * w[k]; // at most 255 * 256 * 65536, plus the rounding: fits
		for (unsigned x = 0; x < dw; x++)
			d[x] = uint8_t(acc[x] >> 24);
	}
}

} // namespace

bool resampleCentred(const YuvView &src, unsigned dstW, unsigned dstH, YuvImage &dst)
{
	if (!dstW || !dstH || (dstW | dstH) & 1 || src.width < dstW || src.height < dstH)
		return false;
	// One scale for both axes (the region keeps the target's aspect ratio): the
	// largest that fits, rounded down so the region never leaves the frame.
	const uint64_t step = std::min((uint64_t(src.width) << 16) / dstW, (uint64_t(src.height) << 16) / dstH);
	const uint64_t ox = ((uint64_t(src.width) << 16) - dstW * step) / 2;
	const uint64_t oy = ((uint64_t(src.height) << 16) - dstH * step) / 2;

	const unsigned cw = dstW / 2, ch = dstH / 2;
	YuvImage out;
	out.width = dstW;
	out.height = dstH;
	out.data.resize(size_t(dstW) * dstH + 2 * size_t(cw) * ch);
	uint8_t *y = out.data.data();
	resamplePlane(src.y, src.strideY, src.width, src.height, ox, oy, step, y, dstW, dstH);
	// A chroma sample is two luma samples wide: same step, half the origin.
	resamplePlane(src.u, src.strideUV, src.width / 2, src.height / 2, ox / 2, oy / 2, step, y + dstW * dstH, cw, ch);
	resamplePlane(src.v, src.strideUV, src.width / 2, src.height / 2, ox / 2, oy / 2, step,
		      y + dstW * dstH + cw * ch, cw, ch);
	dst = std::move(out);
	return true;
}
