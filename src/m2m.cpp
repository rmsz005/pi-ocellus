#include "m2m.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdexcept>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "log.h"

namespace {

constexpr const char *kH264Device = "/dev/video11";
constexpr const char *kJpegDevice = "/dev/video31";
constexpr unsigned kInputSlots = 6;
// The driver's stop (bcm2835-codec, still so in kernel 6.18) waits for one
// buffer to come back from the VideoCore, not for all of them. With 12 output
// buffers out, a stop that woke up after the first one left the others behind:
// "stop_streaming operation is leaving buffer N in active state", then their
// late returns landing on memory that close() had freed, an oops, and a Pi
// frozen until its power was cut. With at most one buffer out
// per queue nothing can be left behind (at worst the stop waits 2 s and logs
// "Timeout waiting for buffers to be returned - 0 outstanding"). So: a single
// output buffer, handed back as soon as it is read, and the input drained
// before the stop (see ~H264Encoder). The JPEG encoders use one of each.
constexpr unsigned kOutputBuffers = 1;
// How long a stop waits for the frames still inside the encoder (a frame
// takes well under 200 ms).
constexpr auto kDrainTimeout = std::chrono::seconds(1);
constexpr unsigned kH264BufferSize = 512 << 10;
// The VideoCore codecs work on input buffers of at least this size, whatever
// the image: a smaller image (a tiny focus box) makes the driver warn "buffer
// size mismatch sizeimage ... < min size 81920" and the firmware then uses
// memory past the buffer, which corrupted kernel memory (an oops, then the
// codec and camera hung until a reboot). Images that small go to software.
constexpr size_t kMinHwInput = 81920;

// The input buffer the driver uses for an image: 32-px stride, 16-px rows, YUV420.
size_t hwInputSize(unsigned width, unsigned height)
{
	return size_t((width + 31) & ~31u) * ((height + 15) & ~15u) * 3 / 2;
}

int xioctl(int fd, unsigned long req, void *arg)
{
	int r;
	do
		r = ioctl(fd, req, arg);
	while (r == -1 && errno == EINTR);
	return r;
}

bool setCtrl(int fd, uint32_t id, int32_t value)
{
	v4l2_control c{};
	c.id = id;
	c.value = value;
	return xioctl(fd, VIDIOC_S_CTRL, &c) == 0;
}

std::string errnoStr(const char *what)
{
	return std::string(what) + ": " + strerror(errno);
}

// Configures a YUV420 input queue and a compressed output queue.
void setFormats(int fd, const YuvFormat &fmt, uint32_t outFourcc, size_t outSize)
{
	v4l2_format f{};
	f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	f.fmt.pix_mp.width = fmt.width;
	f.fmt.pix_mp.height = fmt.height;
	f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_YUV420;
	f.fmt.pix_mp.field = V4L2_FIELD_NONE;
	f.fmt.pix_mp.colorspace = V4L2_COLORSPACE_JPEG; // libcamera stills are full-range sYCC
	f.fmt.pix_mp.num_planes = 1;
	f.fmt.pix_mp.plane_fmt[0].bytesperline = fmt.stride;
	if (xioctl(fd, VIDIOC_S_FMT, &f) < 0)
		throw std::runtime_error(errnoStr("set input format"));

	v4l2_format o{};
	o.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	o.fmt.pix_mp.width = fmt.width;
	o.fmt.pix_mp.height = fmt.height;
	o.fmt.pix_mp.pixelformat = outFourcc;
	o.fmt.pix_mp.field = V4L2_FIELD_NONE;
	o.fmt.pix_mp.num_planes = 1;
	o.fmt.pix_mp.plane_fmt[0].sizeimage = outSize;
	if (xioctl(fd, VIDIOC_S_FMT, &o) < 0)
		throw std::runtime_error(errnoStr("set output format"));
}

void requestBuffers(int fd, uint32_t type, uint32_t memory, unsigned count)
{
	v4l2_requestbuffers rb{};
	rb.count = count;
	rb.type = type;
	rb.memory = memory;
	if (xioctl(fd, VIDIOC_REQBUFS, &rb) < 0)
		throw std::runtime_error(errnoStr("request buffers"));
}

// mmaps and queues every capture buffer.
void mapCaptureBuffers(int fd, unsigned count, std::vector<void *> &maps, std::vector<size_t> &lens)
{
	for (unsigned i = 0; i < count; i++) {
		v4l2_plane planes[VIDEO_MAX_PLANES]{};
		v4l2_buffer b{};
		b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		b.memory = V4L2_MEMORY_MMAP;
		b.index = i;
		b.length = 1;
		b.m.planes = planes;
		if (xioctl(fd, VIDIOC_QUERYBUF, &b) < 0)
			throw std::runtime_error(errnoStr("query buffer"));
		void *p = mmap(nullptr, planes[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
			       planes[0].m.mem_offset);
		if (p == MAP_FAILED)
			throw std::runtime_error(errnoStr("mmap"));
		maps.push_back(p);
		lens.push_back(planes[0].length);
		if (xioctl(fd, VIDIOC_QBUF, &b) < 0)
			throw std::runtime_error(errnoStr("queue capture buffer"));
	}
}

void streamOn(int fd)
{
	for (uint32_t t : { V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE })
		if (xioctl(fd, VIDIOC_STREAMON, &t) < 0)
			throw std::runtime_error(errnoStr("stream on"));
}

void streamOff(int fd)
{
	for (uint32_t t : { V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE })
		xioctl(fd, VIDIOC_STREAMOFF, &t);
}

bool queueDmabuf(int fd, unsigned index, int dmabuf, size_t size, int64_t tsUs)
{
	v4l2_plane planes[VIDEO_MAX_PLANES]{};
	v4l2_buffer b{};
	b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	b.memory = V4L2_MEMORY_DMABUF;
	b.index = index;
	b.field = V4L2_FIELD_NONE;
	b.length = 1;
	b.timestamp.tv_sec = tsUs / 1000000;
	b.timestamp.tv_usec = tsUs % 1000000;
	b.m.planes = planes;
	planes[0].m.fd = dmabuf;
	planes[0].bytesused = size;
	planes[0].length = size;
	return xioctl(fd, VIDIOC_QBUF, &b) == 0;
}

// Whether an Annex B buffer holds an IDR slice (NAL type 5).
bool hasIdrSlice(const uint8_t *p, size_t n)
{
	for (size_t i = 0; i + 3 < n; i++)
		if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1 && (p[i + 3] & 0x1f) == 5)
			return true;
	return false;
}

} // namespace

H264Encoder::H264Encoder(const YuvFormat &fmt, unsigned fps, unsigned bitrate, unsigned idrPeriod,
			 InputDone inputDone, Output output)
	: slots_(kInputSlots, nullptr), busy_(kInputSlots, false),
	  inputDone_(std::move(inputDone)), output_(std::move(output))
{
	fd_ = open(kH264Device, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd_ < 0)
		throw std::runtime_error(errnoStr("open H.264 encoder"));
	try {
		setCtrl(fd_, V4L2_CID_MPEG_VIDEO_BITRATE, bitrate);
		setCtrl(fd_, V4L2_CID_MPEG_VIDEO_H264_PROFILE, V4L2_MPEG_VIDEO_H264_PROFILE_MAIN);
		setCtrl(fd_, V4L2_CID_MPEG_VIDEO_H264_LEVEL, V4L2_MPEG_VIDEO_H264_LEVEL_4_1);
		setCtrl(fd_, V4L2_CID_MPEG_VIDEO_H264_I_PERIOD, idrPeriod);
		// SPS/PPS before every keyframe, so a viewer can join at any keyframe.
		setCtrl(fd_, V4L2_CID_MPEG_VIDEO_REPEAT_SEQ_HEADER, 1);

		setFormats(fd_, fmt, V4L2_PIX_FMT_H264, kH264BufferSize);

		v4l2_streamparm parm{};
		parm.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		parm.parm.output.timeperframe.numerator = 1000;
		parm.parm.output.timeperframe.denominator = fps * 1000;
		xioctl(fd_, VIDIOC_S_PARM, &parm);

		requestBuffers(fd_, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, V4L2_MEMORY_DMABUF, kInputSlots);
		requestBuffers(fd_, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE, V4L2_MEMORY_MMAP, kOutputBuffers);
		mapCaptureBuffers(fd_, kOutputBuffers, mapped_, mappedLen_);
		streamOn(fd_);
	} catch (...) {
		for (size_t i = 0; i < mapped_.size(); i++)
			munmap(mapped_[i], mappedLen_[i]);
		close(fd_);
		throw;
	}
	thread_ = std::thread(&H264Encoder::pollLoop, this);
}

H264Encoder::~H264Encoder()
{
	// No frame arrives any more (encode() and this share the caller's lock):
	// let the thread collect the ones inside the encoder, so the input queue
	// is stopped empty (see kOutputBuffers).
	drainUntil_ = std::chrono::steady_clock::now() + kDrainTimeout;
	stop_ = true;
	if (thread_.joinable())
		thread_.join();
	LOG_INFO("H.264 encoder: " << queued_ << " frames in, " << returned_ << " returned, " << encoded_
				   << " encoded");
	streamOff(fd_);
	// Return frames the encoder still held, so their requests get recycled.
	for (unsigned i = 0; i < kInputSlots; i++)
		if (busy_[i])
			inputDone_(slots_[i]);
	for (size_t i = 0; i < mapped_.size(); i++)
		munmap(mapped_[i], mappedLen_[i]);
	close(fd_);
}

bool H264Encoder::encode(int fd, size_t size, int64_t tsUs, void *cookie)
{
	std::lock_guard<std::mutex> lock(slotsMutex_);
	for (unsigned i = 0; i < kInputSlots; i++) {
		if (busy_[i])
			continue;
		if (!queueDmabuf(fd_, i, fd, size, tsUs)) {
			LOG_ERR("H.264 queue failed: " << strerror(errno));
			return false;
		}
		busy_[i] = true;
		slots_[i] = cookie;
		queued_++;
		return true;
	}
	return false;
}

void H264Encoder::forceKeyframe()
{
	setCtrl(fd_, V4L2_CID_MPEG_VIDEO_FORCE_KEY_FRAME, 1);
}

void H264Encoder::setBitrate(unsigned bps)
{
	setCtrl(fd_, V4L2_CID_MPEG_VIDEO_BITRATE, bps);
}

void H264Encoder::pollLoop()
{
	// Once asked to stop, carry on until every input frame is back (or drainUntil_).
	while (!stop_ || (returned_ < queued_ && std::chrono::steady_clock::now() < drainUntil_)) {
		pollfd p{ fd_, POLLIN, 0 };
		if (poll(&p, 1, 200) < 0 && errno != EINTR)
			break;

		// Input frames the encoder has finished reading.
		for (;;) {
			v4l2_plane planes[VIDEO_MAX_PLANES]{};
			v4l2_buffer b{};
			b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			b.memory = V4L2_MEMORY_DMABUF;
			b.length = 1;
			b.m.planes = planes;
			if (xioctl(fd_, VIDIOC_DQBUF, &b) < 0)
				break;
			void *cookie;
			{
				std::lock_guard<std::mutex> lock(slotsMutex_);
				cookie = slots_[b.index];
				busy_[b.index] = false;
			}
			returned_++;
			inputDone_(cookie);
		}

		// Encoded output.
		for (;;) {
			v4l2_plane planes[VIDEO_MAX_PLANES]{};
			v4l2_buffer b{};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.length = 1;
			b.m.planes = planes;
			if (xioctl(fd_, VIDIOC_DQBUF, &b) < 0)
				break;
			encoded_++;
			int64_t ts = int64_t(b.timestamp.tv_sec) * 1000000 + b.timestamp.tv_usec;
			if (planes[0].bytesused)
				output_(static_cast<const uint8_t *>(mapped_[b.index]), planes[0].bytesused, ts,
					b.flags & V4L2_BUF_FLAG_KEYFRAME);
			xioctl(fd_, VIDIOC_QBUF, &b);
		}
	}
}

bool hwJpegEncode(int fd, size_t size, const YuvFormat &fmt, int quality,
		  std::vector<uint8_t> &out, std::string &err)
{
	int dev = open(kJpegDevice, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (dev < 0) {
		err = errnoStr("open JPEG encoder");
		return false;
	}
	std::vector<void *> maps;
	std::vector<size_t> lens;
	bool ok = false;
	try {
		setCtrl(dev, V4L2_CID_JPEG_COMPRESSION_QUALITY, quality);
		setFormats(dev, fmt, V4L2_PIX_FMT_JPEG, size_t(fmt.stride) * fmt.height);
		requestBuffers(dev, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, V4L2_MEMORY_DMABUF, 1);
		requestBuffers(dev, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE, V4L2_MEMORY_MMAP, 1);
		mapCaptureBuffers(dev, 1, maps, lens);
		streamOn(dev);
		if (!queueDmabuf(dev, 0, fd, size, 0))
			throw std::runtime_error(errnoStr("queue frame"));

		for (int waited = 0; waited < 3000 && !ok; waited += 100) {
			pollfd p{ dev, POLLIN, 0 };
			poll(&p, 1, 100);
			v4l2_plane planes[VIDEO_MAX_PLANES]{};
			v4l2_buffer b{};
			b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.length = 1;
			b.m.planes = planes;
			if (xioctl(dev, VIDIOC_DQBUF, &b) == 0) {
				auto *data = static_cast<const uint8_t *>(maps[0]);
				out.assign(data, data + planes[0].bytesused);
				ok = planes[0].bytesused > 0;
				if (!ok)
					err = "encoder returned an empty image";
				break;
			}
		}
		if (!ok && err.empty())
			err = "JPEG encoder timed out";
	} catch (const std::exception &e) {
		err = e.what();
	}
	streamOff(dev);
	for (size_t i = 0; i < maps.size(); i++)
		munmap(maps[i], lens[i]);
	close(dev);
	return ok;
}

JpegEncoder::~JpegEncoder()
{
	close();
}

void JpegEncoder::close()
{
	if (fd_ < 0)
		return;
	streamOff(fd_);
	if (in_)
		munmap(in_, inLen_);
	if (out_)
		munmap(out_, outLen_);
	::close(fd_);
	fd_ = -1;
	in_ = out_ = nullptr;
	fmt_ = { 0, 0, 0 };
	quality_ = -1;
}

bool JpegEncoder::setup(const YuvFormat &fmt, bool dmabuf, std::string &err)
{
	if (fd_ >= 0 && dmabuf == dmabuf_ && fmt.width == fmt_.width && fmt.height == fmt_.height && fmt.stride == fmt_.stride)
		return true;
	if (hwInputSize(fmt.width, fmt.height) < kMinHwInput) {
		err = "image too small for the hardware encoder";
		return false;
	}
	close();
	fd_ = open(kJpegDevice, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd_ < 0) {
		err = errnoStr("open JPEG encoder");
		return false;
	}
	try {
		setFormats(fd_, fmt, V4L2_PIX_FMT_JPEG, size_t(fmt.stride) * fmt.height);
		if (!dmabuf) {
			// Where the driver wants the planes (its stride and plane height
			// alignment), to copy the input into place.
			v4l2_format f{};
			f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			if (xioctl(fd_, VIDIOC_G_FMT, &f) < 0)
				throw std::runtime_error(errnoStr("get input format"));
			inStride_ = f.fmt.pix_mp.plane_fmt[0].bytesperline;
			inSize_ = f.fmt.pix_mp.plane_fmt[0].sizeimage;
			// sizeimage = stride * alignedHeight * 3/2
			inChromaOffset_ = unsigned(inSize_ * 2 / 3);
		}
		requestBuffers(fd_, V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, dmabuf ? V4L2_MEMORY_DMABUF : V4L2_MEMORY_MMAP, 1);
		requestBuffers(fd_, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE, V4L2_MEMORY_MMAP, 1);
		std::vector<void *> maps;
		std::vector<size_t> lens;
		mapCaptureBuffers(fd_, 1, maps, lens);
		out_ = maps[0];
		outLen_ = lens[0];
		if (!dmabuf) {
			v4l2_plane planes[VIDEO_MAX_PLANES]{};
			v4l2_buffer b{};
			b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
			b.memory = V4L2_MEMORY_MMAP;
			b.index = 0;
			b.length = 1;
			b.m.planes = planes;
			if (xioctl(fd_, VIDIOC_QUERYBUF, &b) < 0)
				throw std::runtime_error(errnoStr("query input buffer"));
			in_ = mmap(nullptr, planes[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, planes[0].m.mem_offset);
			if (in_ == MAP_FAILED) {
				in_ = nullptr;
				throw std::runtime_error(errnoStr("mmap input"));
			}
			inLen_ = planes[0].length;
		}
		streamOn(fd_);
	} catch (const std::exception &e) {
		err = e.what();
		close();
		return false;
	}
	fmt_ = fmt;
	dmabuf_ = dmabuf;
	return true;
}

bool JpegEncoder::run(std::vector<uint8_t> &out, std::string &err)
{
	bool ok = false;
	for (int waited = 0; waited < 3000; waited += 50) {
		pollfd p{ fd_, POLLIN, 0 };
		poll(&p, 1, 50);
		v4l2_plane planes[VIDEO_MAX_PLANES]{};
		v4l2_buffer b{};
		b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
		b.memory = V4L2_MEMORY_MMAP;
		b.length = 1;
		b.m.planes = planes;
		if (xioctl(fd_, VIDIOC_DQBUF, &b) == 0) {
			auto *data = static_cast<const uint8_t *>(out_);
			out.assign(data, data + planes[0].bytesused);
			ok = planes[0].bytesused > 0;
			if (!ok)
				err = "encoder returned an empty image";
			xioctl(fd_, VIDIOC_QBUF, &b); // the capture buffer, ready for the next frame
			break;
		}
	}
	// Take the input buffer back (done by now), so it can be queued again.
	for (int i = 0; i < 20; i++) {
		v4l2_plane planes[VIDEO_MAX_PLANES]{};
		v4l2_buffer b{};
		b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
		b.memory = dmabuf_ ? V4L2_MEMORY_DMABUF : V4L2_MEMORY_MMAP;
		b.length = 1;
		b.m.planes = planes;
		if (xioctl(fd_, VIDIOC_DQBUF, &b) == 0)
			break;
		pollfd p{ fd_, POLLOUT, 0 };
		poll(&p, 1, 10);
	}
	if (!ok) {
		if (err.empty())
			err = "JPEG encoder timed out";
		close(); // start clean next time
	}
	return ok;
}

bool JpegEncoder::encode(int fd, size_t size, const YuvFormat &fmt, int quality, std::vector<uint8_t> &out,
			 std::string &err)
{
	if (!setup(fmt, true, err))
		return false;
	if (quality != quality_ && setCtrl(fd_, V4L2_CID_JPEG_COMPRESSION_QUALITY, quality))
		quality_ = quality;
	if (!queueDmabuf(fd_, 0, fd, size, 0)) {
		err = errnoStr("queue frame");
		close();
		return false;
	}
	return run(out, err);
}

bool JpegEncoder::encode(const uint8_t *y, const uint8_t *u, const uint8_t *v, unsigned width, unsigned height,
			 unsigned strideY, unsigned strideUV, int quality, std::vector<uint8_t> &out, std::string &err)
{
	if (!setup({ width, height, (width + 31) & ~31u }, false, err))
		return false;
	if (quality != quality_ && setCtrl(fd_, V4L2_CID_JPEG_COMPRESSION_QUALITY, quality))
		quality_ = quality;
	// Planar YUV420 in the driver's layout: Y rows of inStride_, then U and V
	// planes of half the stride.
	auto *dst = static_cast<uint8_t *>(in_);
	const unsigned cs = inStride_ / 2, chromaPlane = (inSize_ - inChromaOffset_) / 2;
	for (unsigned r = 0; r < height; r++)
		memcpy(dst + r * inStride_, y + r * strideY, width);
	for (unsigned r = 0; r < height / 2; r++) {
		memcpy(dst + inChromaOffset_ + r * cs, u + r * strideUV, width / 2);
		memcpy(dst + inChromaOffset_ + chromaPlane + r * cs, v + r * strideUV, width / 2);
	}
	v4l2_plane planes[VIDEO_MAX_PLANES]{};
	v4l2_buffer b{};
	b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	b.memory = V4L2_MEMORY_MMAP;
	b.index = 0;
	b.field = V4L2_FIELD_NONE;
	b.length = 1;
	b.m.planes = planes;
	planes[0].bytesused = inSize_;
	if (xioctl(fd_, VIDIOC_QBUF, &b) < 0) {
		err = errnoStr("queue frame");
		close();
		return false;
	}
	return run(out, err);
}
