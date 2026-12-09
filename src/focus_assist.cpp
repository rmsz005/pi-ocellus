#include "focus_assist.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "focus.h"
#include "frame_io.h"
#include "log.h"
#include "m2m.h"

using namespace libcamera;

namespace {

constexpr const char *kFocusFile = "/run/ocellus/focus.jpg";
constexpr const char *kFocusOverviewFile = "/run/ocellus/focus-overview.jpg";
constexpr int kOverviewQuality = 70;   // the overview is for pointing at the subject, not for detail
constexpr double kFocusMotionLimit = 6.0; // block-average change (0-255) above which the view is "moving"

// The still thread's hardware JPEG encoders, kept open while focus assist runs
// (setting one up costs hundreds of ms) and released when it's idle.
struct Encoders {
	JpegEncoder overview, crop;
};
thread_local Encoders encoders;

} // namespace

void FocusAssist::releaseEncoders()
{
	encoders.overview.release();
	encoders.crop.release();
}

void FocusAssist::request(float x, float y, float w, float h)
{
	if (x == reqX_ && y == reqY_ && w == reqW_ && h == reqH_)
		return;
	LOG_INFO("focus box -> " << x << "," << y << " " << w << "x" << h << " (was " << reqX_ << "," << reqY_ << " "
				   << reqW_ << "x" << reqH_ << ")");
	reqX_ = x;
	reqY_ = y;
	reqW_ = w;
	reqH_ = h;
	tracker_.reset(std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f));
	w_ = std::clamp(w, 0.0f, 1.0f);
	h_ = std::clamp(h, 0.0f, 1.0f);
	gen_++;
	blocks_.clear();
	result_.tracking = 0;
}

void FocusAssist::restart()
{
	tracker_.reset(std::clamp(reqX_, 0.0f, 1.0f), std::clamp(reqY_, 0.0f, 1.0f));
	gen_++;
	blocks_.clear();
	result_.tracking = 0;
}

FocusAssist::Spot FocusAssist::spot() const
{
	return { tracker_.x(), tracker_.y(), w_, h_, gen_ };
}

bool FocusAssist::begin(const Spot &spot, Measurement &m) const
{
	if (spot.gen != gen_)
		return false;
	m.spot = spot;
	m.tmpl = tracker_.tmpl();
	return true;
}

// Called with buffersMutex_ held.
bool FocusAssist::extract(Measurement &m, const FrameBuffer *buf, const StreamConfiguration &still,
			  const FrameBuffer *liveBuf, const StreamConfiguration &live)
{
	const unsigned W = still.size.width, H = still.size.height;
	const unsigned cw = focusBoxWidth(m.spot.w, W), ch = focusBoxHeight(m.spot.h, H);
	const TrackWindow win = trackWindow(m.spot.x, m.spot.y, cw, ch, W, H);
	const unsigned rw = win.w, rh = win.h, rx0 = win.x0, ry0 = win.y0;

	DmaMapping map(buf->planes()[0].fd.get(), bufferLength(buf));
	if (!map.data())
		return false;
	YuvView src = viewOf(map.data(), buf, still);

	// Luma of the search region, copied out of uncached memory row by row.
	std::vector<uint8_t> region(size_t(rw) * rh);
	for (unsigned r = 0; r < rh; r++)
		memcpy(region.data() + r * rw, src.y + (ry0 + r) * src.strideY + rx0, rw);

	m.track = locate(region.data(), win, m.spot.x, m.spot.y, m.tmpl);

	const unsigned ox = unsigned(std::clamp(m.track.ex, 0, int(rw - cw))) & ~1u;
	const unsigned oy = unsigned(std::clamp(m.track.ey, 0, int(rh - ch))) & ~1u;
	YuvImage &crop = m.crop;
	crop.width = cw;
	crop.height = ch;
	crop.data.resize(cw * ch * 3 / 2);
	uint8_t *y = crop.data.data(), *u = y + cw * ch, *v = u + (cw / 2) * (ch / 2);
	for (unsigned r = 0; r < ch; r++)
		memcpy(y + r * cw, region.data() + (oy + r) * rw + ox, cw);
	const unsigned x0 = rx0 + ox, y0 = ry0 + oy;
	for (unsigned r = 0; r < ch / 2; r++) {
		memcpy(u + r * (cw / 2), src.u + (y0 / 2 + r) * src.strideUV + x0 / 2, cw / 2);
		memcpy(v + r * (cw / 2), src.v + (y0 / 2 + r) * src.strideUV + x0 / 2, cw / 2);
	}

	// Overview of the whole current frame, from the matching live frame, so
	// the dashboard shows exactly what is being measured (never a stale photo).
	// The hardware encoder reads the camera buffer directly: no CPU copy of
	// uncached memory, no software JPEG. Software is the fallback.
	if (liveBuf) {
		std::vector<uint8_t> jpeg;
		std::string err;
		YuvFormat fmt{ live.size.width, live.size.height, live.stride };
		bool ok = fmt.width <= kMaxHwSize && fmt.height <= kMaxHwSize &&
			  encoders.overview.encode(liveBuf->planes()[0].fd.get(), bufferLength(liveBuf), fmt, kOverviewQuality, jpeg, err);
		if (!ok) {
			std::vector<uint8_t> copy(bufferLength(liveBuf));
			DmaMapping lm(liveBuf->planes()[0].fd.get(), copy.size());
			if (lm.data()) {
				memcpy(copy.data(), lm.data(), copy.size()); // uncached: one sequential pass
				YuvView liveView = viewOf(copy.data(), liveBuf, live);
				YuvImage small = downscale(liveView, std::max(1u, liveView.width / 640));
				ok = swJpegEncode(small.view(), 80, jpeg);
			}
		}
		if (ok)
			writeFileAtomic(kFocusOverviewFile, jpeg);
	}
	return true;
}

void FocusAssist::analyse(Measurement &m)
{
	const YuvImage &crop = m.crop;
	const unsigned w = crop.width, h = crop.height;
	const uint8_t *Y = crop.data.data();
	Sharpness sharp = measureSharpness({ Y, w, h, w });
	FocusResult &res = m.res;
	res.score = sharp.score;
	res.mean = sharp.mean;
	res.width = w;
	res.height = h;

	// Motion: 8x8 block averages, compared with the previous crop's in finish().
	std::vector<uint8_t> &blocks = m.blocks;
	for (unsigned by = 0; by + 8 <= h; by += 8)
		for (unsigned bx = 0; bx + 8 <= w; bx += 8) {
			unsigned sum = 0;
			for (unsigned r = 0; r < 8; r++)
				for (unsigned c = 0; c < 8; c++)
					sum += Y[(by + r) * w + bx + c];
			blocks.push_back(uint8_t(sum / 64));
		}

	// Preview: 100% for normal boxes; large boxes shrunk to spare the Wi-Fi
	// (focusPreviewScale).
	// Hardware JPEG (the crop is copied into the encoder's buffer, a few
	// hundred KB); software if the encoder fails.
	std::vector<uint8_t> jpeg;
	res.previewScale = focusPreviewScale(w, h);
	YuvImage small;
	if (res.previewScale > 1)
		small = downscale(crop.view(), res.previewScale);
	const YuvView pv = res.previewScale > 1 ? small.view() : crop.view();
	const int quality = res.previewScale > 1 ? 88 : 90;
	std::string err;
	bool encoded = (pv.width & ~1u) == pv.width && (pv.height & ~1u) == pv.height &&
		       encoders.crop.encode(pv.y, pv.u, pv.v, pv.width, pv.height, pv.strideY, pv.strideUV, quality, jpeg, err);
	if (!encoded)
		encoded = swJpegEncode(pv, quality, jpeg);
	if (encoded)
		writeFileAtomic(kFocusFile, jpeg);
}

void FocusAssist::finish(Measurement &m)
{
	if (m.spot.gen != gen_)
		return;
	FocusResult &res = m.res;
	std::vector<uint8_t> &blocks = m.blocks;
	if (blocks_.size() == blocks.size()) {
		double d = 0;
		for (size_t i = 0; i < blocks.size(); i++)
			d += std::abs(int(blocks[i]) - int(blocks_[i]));
		res.motion = d / blocks.size();
		res.stable = res.motion < kFocusMotionLimit;
	}
	blocks_ = std::move(blocks);
	tracker_.update(m.track);
	res.x = tracker_.x();
	res.y = tracker_.y();
	res.tracking = tracker_.lost() ? 2 : 1;
	res.seq = result_.seq + 1;
	result_ = res;
}
