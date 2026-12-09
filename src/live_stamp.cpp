#include "live_stamp.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "frame_io.h"
#include "log.h"

using namespace libcamera;

void LiveStamp::map(const std::vector<std::unique_ptr<FrameBuffer>> &buffers)
{
	for (const auto &b : buffers) {
		size_t len = bufferLength(b.get());
		void *p = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, b->planes()[0].fd.get(), 0);
		if (p == MAP_FAILED)
			LOG_ERR("cannot map live buffer for the timestamp: " << strerror(errno));
		else
			maps_[b.get()] = { static_cast<uint8_t *>(p), len };
	}
}

void LiveStamp::unmap()
{
	for (auto &[buf, m] : maps_)
		munmap(m.base, m.len);
	maps_.clear();
}

void LiveStamp::draw(const FrameBuffer *buf, const StreamConfiguration &live, Corner corner, const std::string &extra)
{
	auto it = maps_.find(buf);
	if (corner == Corner::Off || it == maps_.end())
		return;
	const auto &planes = buf->planes();
	if (live.pixelFormat != formats::YUV420)
		return;
	time_t now = time(nullptr);
	struct tm tm;
	char time_[32];
	strftime(time_, sizeof time_, "%Y-%m-%d %H:%M:%S", localtime_r(&now, &tm));
	const std::string text = extra.empty() ? std::string(time_) : std::string(time_) + "  " + extra;
	const unsigned scale = stampScale(live.size.height); // the same share as in photos and the timelapse
	if (mask_.text != text)
		mask_ = renderStamp(text, scale);

	// One dmabuf holds Y, then U, then V (planes may carry their own offsets).
	const unsigned yStride = live.stride, uvStride = live.stride / 2;
	size_t uOff = planes.size() >= 3 ? planes[1].offset : size_t(yStride) * live.size.height;
	size_t vOff = planes.size() >= 3 ? planes[2].offset : uOff + size_t(uvStride) * live.size.height / 2;
	uint8_t *base = it->second.base;
	dma_buf_sync s{ DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW };
	int fd = planes[0].fd.get();
	ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
	drawStamp({ base + planes[0].offset, base + uOff, base + vOff, live.size.width, live.size.height, yStride, uvStride },
		  mask_, corner, 3 * scale);
	s.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW;
	ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
}
