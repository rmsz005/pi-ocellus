#include "still.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <tuple>
#include <utility>
#include <vector>

#include "focus.h"
#include "frame_io.h"
#include "log.h"
#include "m2m.h"
#include "resample.h"
#include "swjpeg.h"

using namespace libcamera;
using Clock = std::chrono::steady_clock;

void encodeStill(const FrameBuffer *stillBuf, const FrameBuffer *liveBuf, const StreamConfiguration &still,
		 const StreamConfiguration &live, const StillJob &job, StillResult &r, YuvImage &liveCopy)
{
	r.width = still.size.width;
	r.height = still.size.height;

	std::vector<uint8_t> jpeg;
	std::string err;
	YuvFormat fmt{ still.size.width, still.size.height, still.stride };
	bool hwFits = fmt.width <= kMaxHwSize && fmt.height <= kMaxHwSize;
	if (hwFits && hwJpegEncode(stillBuf->planes()[0].fd.get(), bufferLength(stillBuf), fmt, job.quality,
				   jpeg, err)) {
		r.hardwareJpeg = true;
	} else {
		if (hwFits)
			LOG_WARN("hardware JPEG failed (" << err << "), using software");
		// Camera memory is uncached for the CPU: copy the frame to normal RAM in
		// one sequential pass, then encode from there.
		auto t0 = Clock::now();
		std::vector<uint8_t> copy(bufferLength(stillBuf));
		{
			DmaMapping m(stillBuf->planes()[0].fd.get(), copy.size());
			if (!m.data()) {
				r.error = "cannot map the photo buffer";
				return;
			}
			memcpy(copy.data(), m.data(), copy.size());
		}
		auto t1 = Clock::now();
		YuvView full = viewOf(copy.data(), stillBuf, still);
		bool ok = swJpegEncode(full, job.quality, jpeg);
		if (job.spot) {
			const unsigned cw = focusBoxWidth(job.spotW, full.width), ch = focusBoxHeight(job.spotH, full.height);
			const unsigned x0 = windowOrigin(job.spotX, full.width, cw), y0 = windowOrigin(job.spotY, full.height, ch);
			r.sharpness = measureSharpness({ full.y + y0 * full.strideY + x0, cw, ch, full.strideY }).score;
		}
		LOG_INFO("jpeg: copy " << std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()
				       << " ms, encode "
				       << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t1).count()
				       << " ms");
		if (!ok) {
			r.error = "JPEG encoding failed";
			return;
		}
	}
	if (!writeFileAtomic(job.jpegPath, jpeg)) {
		r.error = "could not write " + job.jpegPath;
		return;
	}

	// The thumbnail and preview come from the matching live frame, encoded
	// later without the buffers held: copy it out of camera memory now.
	if (!job.thumbPath.empty() || !job.previewPath.empty()) {
		DmaMapping m(liveBuf->planes()[0].fd.get(), bufferLength(liveBuf));
		if (m.data())
			liveCopy = copyImage(viewOf(m.data(), liveBuf, live));
		else
			LOG_WARN("cannot map the live frame: no thumbnail or preview");
	}
	r.ok = true;
}

namespace {

// Encodes img and writes it to path; false (logged) on failure.
bool writeJpeg(const YuvView &img, int quality, const std::string &path)
{
	std::vector<uint8_t> jpeg;
	if (swJpegEncode(img, quality, jpeg) && writeFileAtomic(path, jpeg))
		return true;
	LOG_ERR("could not write " << path);
	return false;
}

// Writes the live frame shrunk by a whole factor to at most `width` wide
// (the frame itself when it is no wider); returns the size written, 0x0 on failure.
std::pair<unsigned, unsigned> writeScaled(const YuvImage &live, unsigned width, int quality, const std::string &path)
{
	const unsigned factor = std::max(1u, live.width / std::max(1u, width));
	if (factor == 1)
		return writeJpeg(live.view(), quality, path) ? std::make_pair(live.width, live.height)
							     : std::make_pair(0u, 0u);
	const YuvImage small = downscale(live.view(), factor);
	return writeJpeg(small.view(), quality, path) ? std::make_pair(small.width, small.height)
						      : std::make_pair(0u, 0u);
}

} // namespace

void writeSmallCopies(const YuvImage &live, const StillJob &job, StillResult &r)
{
	if (live.data.empty())
		return;
	if (!job.thumbPath.empty())
		writeScaled(live, 400, 80, job.thumbPath);
	if (!job.previewPath.empty()) {
		auto t0 = Clock::now();
		// An exact size when asked for one and the live frame is at least that large
		// (never upscaled); otherwise the whole-factor shrink.
		YuvImage fixed;
		if (job.previewWidth && job.previewHeight &&
		    resampleCentred(live.view(), job.previewWidth, job.previewHeight, fixed)) {
			if (writeJpeg(fixed.view(), 85, job.previewPath))
				r.previewWidth = fixed.width, r.previewHeight = fixed.height;
		} else {
			std::tie(r.previewWidth, r.previewHeight) =
				writeScaled(live, job.previewWidth ? job.previewWidth : live.width, 85, job.previewPath);
		}
		LOG_INFO("preview " << r.previewWidth << "x" << r.previewHeight << " "
				    << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count()
				    << " ms");
	}
}
