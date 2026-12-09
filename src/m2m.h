// Hardware encoders of the Pi's VideoCore, driven through V4L2 memory-to-memory
// devices. Input frames are imported as dmabufs straight from libcamera, so
// pixels are never copied by the CPU.
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct YuvFormat {
	unsigned width;
	unsigned height;
	unsigned stride; // bytes per line of the Y plane
};

// Streaming H.264 encoder (/dev/video11).
class H264Encoder {
public:
	using InputDone = std::function<void(void *cookie)>;
	using Output = std::function<void(const uint8_t *data, size_t len, int64_t tsUs, bool keyframe)>;

	H264Encoder(const YuvFormat &fmt, unsigned fps, unsigned bitrate, unsigned idrPeriod,
		    InputDone inputDone, Output output);
	~H264Encoder();
	H264Encoder(const H264Encoder &) = delete;
	H264Encoder &operator=(const H264Encoder &) = delete;

	// Queues a frame. Returns false when all input slots are busy (frame dropped).
	bool encode(int fd, size_t size, int64_t tsUs, void *cookie);
	void forceKeyframe();
	void setBitrate(unsigned bps);

private:
	void pollLoop();

	int fd_ = -1;
	std::vector<void *> mapped_;
	std::vector<size_t> mappedLen_;
	std::mutex slotsMutex_;
	std::vector<void *> slots_; // cookie per input slot, nullptr = free
	std::vector<bool> busy_;
	InputDone inputDone_;
	Output output_;
	std::atomic<bool> stop_{false};
	std::chrono::steady_clock::time_point drainUntil_; // set before stop_, read by the thread after it
	std::atomic<unsigned> queued_{0}, returned_{0}, encoded_{0};
	std::thread thread_;
};

// One-shot hardware JPEG encode (/dev/video31) of a YUV420 dmabuf. The
// VideoCore encoders accept at most kMaxHwSize in either dimension.
constexpr unsigned kMaxHwSize = 1920;
bool hwJpegEncode(int fd, size_t size, const YuvFormat &fmt, int quality,
		  std::vector<uint8_t> &out, std::string &err);

// A hardware JPEG encoder (/dev/video31) kept open between frames: setting
// the device up costs hundreds of milliseconds, encoding a frame a few. It
// is reconfigured only when the frame format or the input kind changes. Not
// thread-safe: one per thread.
class JpegEncoder {
public:
	JpegEncoder() = default;
	~JpegEncoder();
	JpegEncoder(const JpegEncoder &) = delete;
	JpegEncoder &operator=(const JpegEncoder &) = delete;

	// Closes the device and frees its buffers (reopened on the next encode).
	void release() { close(); }
	// Encodes a YUV420 dmabuf (a camera buffer) without copying it.
	bool encode(int fd, size_t size, const YuvFormat &fmt, int quality, std::vector<uint8_t> &out, std::string &err);
	// Encodes planar YUV420 from ordinary memory (copied into the encoder's
	// own buffer). width and height must be even.
	bool encode(const uint8_t *y, const uint8_t *u, const uint8_t *v, unsigned width, unsigned height,
		    unsigned strideY, unsigned strideUV, int quality, std::vector<uint8_t> &out, std::string &err);

private:
	bool setup(const YuvFormat &fmt, bool dmabuf, std::string &err);
	bool run(std::vector<uint8_t> &out, std::string &err); // after the input is queued
	void close();

	int fd_ = -1;
	YuvFormat fmt_{ 0, 0, 0 };
	bool dmabuf_ = false;
	int quality_ = -1;
	void *in_ = nullptr; // MMAP input buffer (copy mode)
	size_t inLen_ = 0, inSize_ = 0;
	unsigned inStride_ = 0, inChromaOffset_ = 0;
	void *out_ = nullptr;
	size_t outLen_ = 0;
};
