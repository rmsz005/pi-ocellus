#include "camera.h"
#include "camera_wait.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <sstream>

#include "focus.h"
#include "log.h"

using namespace libcamera;
using namespace std::chrono_literals;

namespace {

constexpr unsigned kLiveBuffers = 5; // 4 cycling for live view + 1 paired with the still buffer
constexpr auto kIdleStop = 10s;	     // stop the camera this long after the last user leaves
constexpr auto kStillTimeout = 15s;
constexpr auto kFrameTimeout = 5s; // no frames for this long while running = camera hung
constexpr int kMaxSettleFrames = 40;
constexpr auto kFocusLease = 4s;	   // focus mode ends this long after the last FOCUS
constexpr auto kFocusInterval = 250ms; // at most 4 measurements per second
constexpr auto kFocusOverviewInterval = 900ms; // the whole-frame JPEG: about once a second

// Full-resolution still size per sensor. Heights are multiples of 16, which
// the VideoCore encoders need; the ISP scales the few rows of difference.
Size defaultStillSize(const std::string &model)
{
	if (model == "imx219")
		return { 3280, 2464 };
	if (model == "ov5647")
		return { 2592, 1936 };
	if (model == "imx708")
		return { 4608, 2592 };
	if (model == "imx477")
		return { 4048, 3040 };
	return { 1920, 1440 };
}

} // namespace

CameraService::CameraService(VideoOut videoOut) : videoOut_(std::move(videoOut)) {}

CameraService::~CameraService()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stop();
	}
	{
		std::lock_guard<std::mutex> lock(queueMutex_);
		quit_ = true;
	}
	frameCv_.notify_all();
	stillCv_.notify_all();
	if (frameThread_.joinable())
		frameThread_.join();
	if (stillThread_.joinable())
		stillThread_.join();
	parked_.clear();
	liveRequests_.clear();
	stillRequest_.reset();
	stamp_.unmap();
	alloc_.reset();
	if (cam_) {
		cam_->release();
		cam_.reset();
	}
	if (manager_)
		manager_->stop();
}

bool CameraService::init(std::string &err, int waitSeconds, std::function<bool(int)> sleepOrStop)
{
	manager_ = std::make_unique<CameraManager>();
	if (manager_->start()) {
		err = "camera manager failed to start";
		return false;
	}
	if (manager_->cameras().empty() && waitSeconds > 0 && sleepOrStop) {
		// At boot the camera driver can finish a few seconds after we start.
		// The manager lists cameras as of its start(), so each try stops it and
		// starts a fresh one (as reacquire() does).
		CameraWaitHooks hooks;
		hooks.find = [this] {
			manager_->stop();
			manager_.reset(); // libcamera allows one CameraManager at a time
			manager_ = std::make_unique<CameraManager>();
			return manager_->start() == 0 && !manager_->cameras().empty();
		};
		hooks.onWaiting = [waitSeconds] { LOG_WARN("no camera yet, waiting up to " << waitSeconds << " s"); };
		hooks.sleepOrStop = sleepOrStop;
		hooks.nowMs = [] {
			return std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
		};
		// The first look was the check above; do not repeat it before the wait.
		bool first = true;
		auto find = hooks.find;
		hooks.find = [&first, find] {
			if (first) {
				first = false;
				return false;
			}
			return find();
		};
		if (waitForCamera(hooks, int64_t(waitSeconds) * 1000) == WaitResult::Stopped) {
			err = "stopped while waiting for the camera";
			return false;
		}
	}
	if (manager_->cameras().empty()) {
		err = "no camera detected (check the ribbon cable)";
		return false;
	}
	cam_ = manager_->cameras()[0];
	if (cam_->acquire()) {
		err = "camera is in use by another program";
		return false;
	}
	model_ = cam_->properties().get(properties::Model).value_or("unknown");
	seed_.load(model_);
	hasFocusMotor_ = cam_->controls().count(&controls::AfMode) > 0;
	cam_->requestCompleted.connect(this, &CameraService::onRequestCompleted);
	LOG_INFO("camera " << model_ << (hasFocusMotor_ ? " (autofocus)" : ""));

	std::lock_guard<std::mutex> lock(mutex_);
	if (!configure(err))
		return false;
	frameThread_ = std::thread(&CameraService::frameLoop, this);
	stillThread_ = std::thread(&CameraService::stillLoop, this);
	return true;
}

// Builds the two-stream pipeline. Called with mutex_ held and the camera stopped.
// Gives the next session a fresh camera: buffers freed, the camera and the
// libcamera camera manager released and started again. Reconfiguring alone left libcamera's auto exposure stuck
// at its last values in every session after the first (ocellus #3). Called
// with mutex_ held and the camera stopped.
bool CameraService::reacquire(std::string &err)
{
	{
		std::lock_guard<std::mutex> buffers(buffersMutex_);
		parked_.clear();
		liveRequests_.clear();
		stillRequest_.reset();
		stamp_.unmap();
		alloc_.reset();
	}
	configured_ = false;
	auto t0 = Clock::now();
	cam_->requestCompleted.disconnect(this, &CameraService::onRequestCompleted);
	cam_->release();
	cam_.reset();
	manager_->stop();
	manager_.reset(); // libcamera allows one CameraManager at a time
	manager_ = std::make_unique<CameraManager>();
	if (manager_->start() || manager_->cameras().empty()) {
		err = "camera manager failed to restart";
		return false;
	}
	cam_ = manager_->cameras()[0];
	if (cam_->acquire()) {
		err = "could not re-acquire the camera";
		return false;
	}
	cam_->requestCompleted.connect(this, &CameraService::onRequestCompleted);
	LOG_INFO("camera re-acquired in "
		 << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count() << " ms");
	return true;
}

bool CameraService::configure(std::string &err)
{
	auto t0 = Clock::now();
	std::lock_guard<std::mutex> buffers(buffersMutex_);
	parked_.clear();
	liveRequests_.clear();
	stillRequest_.reset();
	stamp_.unmap();
	alloc_.reset();

	config_ = cam_->generateConfiguration({ StreamRole::StillCapture, StreamRole::Viewfinder });
	if (!config_ || config_->size() != 2) {
		err = "camera cannot produce two streams";
		return false;
	}
	Size stillSize = settings_.still.isNull() ? defaultStillSize(model_) : settings_.still;
	StreamConfiguration &still = config_->at(0), &live = config_->at(1);
	still.size = stillSize;
	still.pixelFormat = formats::YUV420;
	still.colorSpace = ColorSpace::Sycc;
	still.bufferCount = 1;
	live.size = settings_.live;
	live.pixelFormat = formats::YUV420;
	live.colorSpace = ColorSpace::Sycc;
	live.bufferCount = kLiveBuffers;
	if (settings_.hflip && settings_.vflip)
		config_->orientation = Orientation::Rotate180;
	else if (settings_.hflip)
		config_->orientation = Orientation::Rotate0Mirror;
	else if (settings_.vflip)
		config_->orientation = Orientation::Rotate180Mirror;
	else
		config_->orientation = Orientation::Rotate0;

	if (config_->validate() == CameraConfiguration::Invalid) {
		err = "camera rejected the configuration";
		return false;
	}
	if (cam_->configure(config_.get())) {
		err = "camera configuration failed";
		return false;
	}
	stillStream_ = still.stream();
	liveStream_ = live.stream();

	alloc_ = std::make_unique<FrameBufferAllocator>(cam_);
	for (Stream *s : { stillStream_, liveStream_ })
		if (alloc_->allocate(s) < 0) {
			err = "not enough camera memory (CMA) for the buffers";
			return false;
		}
	const auto &liveBufs = alloc_->buffers(liveStream_);
	const auto &stillBufs = alloc_->buffers(stillStream_);
	if (liveBufs.size() < 2 || stillBufs.empty()) {
		err = "camera allocated too few buffers";
		return false;
	}
	// Live requests carry only a live buffer, so the ISP writes the large still
	// output only for the one request that asks for a photo.
	for (size_t i = 0; i + 1 < liveBufs.size(); i++) {
		auto r = cam_->createRequest(i);
		r->addBuffer(liveStream_, liveBufs[i].get());
		liveRequests_.push_back(std::move(r));
	}
	stillRequest_ = cam_->createRequest(1000);
	stillRequest_->addBuffer(stillStream_, stillBufs[0].get());
	stillRequest_->addBuffer(liveStream_, liveBufs.back().get());
	stamp_.map(liveBufs);

	configured_ = true;
	needReconfigure_ = false;
	LOG_INFO("configured in "
		 << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count()
		 << " ms: still " << still.size.toString() << ", live " << live.size.toString());
	return true;
}

// Called with mutex_ held.
void CameraService::applySettingsLocked()
{
	ControlList c = buildControls(settings_, cam_->controls(), hasFocusMotor_);
	// A profile switch is holding its seed: keep holding it, the configured
	// modes follow when it's done (processFrame).
	if ((switch_ == Switch::SeedQueued || switch_ == Switch::Seeding) && seed_.valid())
		seed_.apply(c, settings_.awbGains[0] <= 0);
	queueControlsLocked(c, false);
}

// Called with mutex_ held. With mark, processFrame() learns when the request
// carrying these controls completes (marked_).
void CameraService::queueControlsLocked(const ControlList &c, bool mark)
{
	std::lock_guard<std::mutex> lock(controlsMutex_);
	pendingControls_.merge(c, ControlList::MergePolicy::OverwriteExisting);
	if (mark) {
		markNext_ = true;
		marked_ = nullptr;
	}
}

// Called with mutex_ held.
void CameraService::start()
{
	if (running_)
		return;
	if (needReconfigure_ || !configured_) {
		std::string err;
		if (configured_ && !reacquire(err)) {
			lastError_ = err;
			LOG_ERR(err);
			return;
		}
		if (!configure(err)) {
			lastError_ = err;
			LOG_ERR(err);
			return;
		}
	}
	ControlList initial = buildControls(settings_, cam_->controls(), hasFocusMotor_);
	seedFramesLeft_ = 0;
	bool autoExposure = settings_.shutterUs <= 0 || settings_.gain <= 0;
	if (seed_.valid() && autoExposure) {
		seed_.apply(initial, settings_.awbGains[0] <= 0);
		seedFramesLeft_ = 2; // then hand control back to auto (applySettingsLocked)
	}
	if (cam_->start(&initial)) {
		lastError_ = "camera failed to start";
		LOG_ERR(lastError_);
		return;
	}
	running_ = true;
	starts_++;
	framesSinceStart_ = 0;
	convergedFrames_ = 0;
	recentExposure_.clear();
	lastFrameAt_ = Clock::now();
	for (auto &r : liveRequests_)
		if (int ret = cam_->queueRequest(r.get()); ret < 0)
			LOG_ERR("queueRequest failed: " << strerror(-ret) << " (status " << r->status() << ")");
	updateEncoderLocked();
	LOG_INFO("camera started");
}

// Called with mutex_ held.
void CameraService::stop()
{
	if (!running_)
		return;
	running_ = false;
	focusQueued_ = false;
	if (seed_.valid())
		seed_.save();
	{
		std::lock_guard<std::mutex> lock(controlsMutex_);
		if (switch_ != Switch::None)
			pendingControls_.clear(); // a profile switch's seed must not reach the next start
		markNext_ = false;
		marked_ = nullptr;
	}
	switch_ = Switch::None;
	encoder_.reset(); // returns frames the encoder held; requeue() ignores them now
	cam_->stop();
	stillQueued_ = false;
	{
		std::lock_guard<std::mutex> lock(queueMutex_);
		frameQueue_.clear();
	}
	parked_.clear(); // start() queues every live request again
	for (auto &r : liveRequests_)
		r->reuse(Request::ReuseBuffers);
	stillRequest_->reuse(Request::ReuseBuffers);
	// A plain stop/start leaves the sensor silent (seen with the OV5647 on
	// kernel 6.18), so every start after a stop rebuilds the configuration.
	needReconfigure_ = true;
	LOG_INFO("camera stopped");
}

// Called with mutex_ held.
void CameraService::updateEncoderLocked()
{
	bool want = running_ && viewers_ > 0;
	if (want && !encoder_) {
		const StreamConfiguration &live = config_->at(1);
		try {
			encoder_ = std::make_unique<H264Encoder>(
				YuvFormat{ live.size.width, live.size.height, live.stride },
				unsigned(std::lround(settings_.fps)), settings_.bitrate, settings_.idrFrames,
				[this](void *cookie) { requeue(static_cast<Request *>(cookie)); }, videoOut_);
		} catch (const std::exception &e) {
			lastError_ = std::string("H.264 encoder: ") + e.what();
			LOG_ERR(lastError_);
		}
	} else if (!want && encoder_) {
		encoder_.reset();
	}
}

// Any thread, with or without mutex_ (see running_).
void CameraService::requeue(Request *req)
{
	if (!running_ || !req)
		return;
	req->reuse(Request::ReuseBuffers);
	{
		std::lock_guard<std::mutex> lock(controlsMutex_);
		if (!pendingControls_.empty()) {
			req->controls().merge(pendingControls_, ControlList::MergePolicy::OverwriteExisting);
			pendingControls_.clear();
			if (markNext_) {
				marked_ = req;
				markNext_ = false;
			}
		}
	}
	cam_->queueRequest(req);
}

// libcamera's thread: hand the request over and return immediately.
void CameraService::onRequestCompleted(Request *req)
{
	if (req->status() == Request::RequestCancelled) {
		cancelled_++;
		return;
	}
	completed_++;
	{
		std::lock_guard<std::mutex> lock(queueMutex_);
		frameQueue_.push_back(req);
	}
	frameCv_.notify_one();
}

void CameraService::frameLoop()
{
	for (;;) {
		{
			std::unique_lock<std::mutex> q(queueMutex_);
			frameCv_.wait(q, [this] { return quit_ || !frameQueue_.empty(); });
			if (quit_)
				return;
		}
		// mutex_ before queueMutex_: stop() clears the queue while holding
		// mutex_, so a request popped here is never stale.
		std::lock_guard<std::mutex> lock(mutex_);
		Request *req;
		{
			std::lock_guard<std::mutex> q(queueMutex_);
			if (frameQueue_.empty())
				continue;
			req = frameQueue_.front();
			frameQueue_.pop_front();
		}
		processed_++;
		processFrame(req);
	}
}

// Called with mutex_ held.
void CameraService::processFrame(Request *req)
{
	const ControlList &md = req->metadata();
	readFrameMeta(md, hasFocusMotor_, meta_);
	framesSinceStart_++;
	lastFrameAt_ = Clock::now();
	if (auto ae = md.get(controls::AeState))
		convergedFrames_ = *ae == controls::AeStateConverged ? convergedFrames_ + 1 : 0;
	else
		convergedFrames_ = -1;
	if (switch_ == Switch::SeedQueued || switch_ == Switch::SettingsQueued) {
		bool marked;
		{
			std::lock_guard<std::mutex> lock(controlsMutex_);
			marked = req == marked_;
			if (marked)
				marked_ = nullptr;
		}
		if (marked && switch_ == Switch::SeedQueued) {
			switch_ = Switch::Seeding; // the seed reached the camera: hold it as a start does
			seedFramesLeft_ = 2;
		} else if (marked) {
			switch_ = Switch::None; // the new settings are in force: converge from here
			framesSinceStart_ = 0;  // and give the ISP a few frames to apply them all
			convergedFrames_ = 0;
			recentExposure_.clear();
		}
	}
	if (seedFramesLeft_ > 0 && --seedFramesLeft_ == 0) {
		// Seeded start (or switch) done: back to the configured (auto) modes.
		if (switch_ == Switch::Seeding) {
			queueControlsLocked(buildControls(settings_, cam_->controls(), hasFocusMotor_), true);
			switch_ = Switch::SettingsQueued;
		} else {
			applySettingsLocked();
		}
		convergedFrames_ = 0;
	} else if (convergedFrames_ >= 2 && seedFramesLeft_ == 0 && switch_ == Switch::None) {
		seed_.record(meta_);
	}
	recentExposure_.push_back(double(meta_.exposureUs) * meta_.gain);
	if (recentExposure_.size() > 4)
		recentExposure_.pop_front();

	if (req == stillRequest_.get()) {
		// Encoding a still takes a while: hand it to the still thread.
		StillFrame f{ req, config_->at(0), config_->at(1), stillJob_, focusQueued_, focus_.spot() };
		{
			std::lock_guard<std::mutex> q(queueMutex_);
			stillFrames_.push_back(f);
		}
		stillCv_.notify_one();
		return;
	}

	FrameBuffer *buf = req->findBuffer(liveStream_);
	bool sent = false;
	if (encoder_ && buf) {
		const StreamConfiguration &live = config_->at(1);
		int64_t ts = md.get(controls::SensorTimestamp).value_or(0) / 1000;
		stamp_.draw(buf, live, settings_.stamp, settings_.stampText);
		sent = encoder_->encode(buf->planes()[0].fd.get(), live.frameSize, ts, req);
	}
	// Nobody watching live, and a full-resolution frame wanted (focus assist
	// or a photo): fewer live requests in flight, so that frame isn't queued
	// behind four others. Focus assist keeps one (its wait drops from ~5
	// frames to ~2); a photo keeps two, so auto exposure still sees every
	// frame while it settles. The others wait here until they're needed.
	const bool lean = viewers_ == 0 && (focusActive_ || stillPending_);
	const size_t keep = focusActive_ ? 1 : 2;
	if (!sent) {
		if (lean && parked_.size() + keep < liveRequests_.size())
			parked_.push_back(req);
		else
			requeue(req);
	}
	if (!lean && !parked_.empty()) {
		for (Request *r : parked_)
			requeue(r);
		parked_.clear();
	}

	auto now = Clock::now();
	if (focusActive_ && !stillPending_ && !focusQueued_ && now - lastFocusQueued_ >= kFocusInterval) {
		focusQueued_ = true;
		lastFocusQueued_ = now;
		requeue(stillRequest_.get());
	} else if (stillPending_ && !stillQueued_ && !focusQueued_ && settled()) {
		stillQueued_ = true;
		LOG_INFO("photo: exposure settled after " << framesSinceStart_ << " frames, "
			 << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - stillStarted_).count()
			 << " ms");
		requeue(stillRequest_.get());
	}
}

// True once auto exposure has stopped moving (or exposure is fixed), so a
// photo taken now matches what the camera is converging to.
bool CameraService::settled() const
{
	if (framesSinceStart_ >= kMaxSettleFrames)
		return true;
	if (seedFramesLeft_ > 0 || switch_ != Switch::None)
		return false; // new settings or a profile's seed not in force yet
	if (settings_.shutterUs > 0 && settings_.gain > 0)
		return framesSinceStart_ >= 4; // controls take a few frames to reach the sensor
	if (hasFocusMotor_ && settings_.af != "manual" && meta_.afState == controls::AfStateScanning)
		return false;
	if (convergedFrames_ >= 0) // the IPA reports convergence: trust it
		return framesSinceStart_ >= 3 && convergedFrames_ >= 2;
	if (framesSinceStart_ < 8 || recentExposure_.size() < 4)
		return false;
	auto [lo, hi] = std::minmax_element(recentExposure_.begin(), recentExposure_.end());
	return *lo > 0 && *hi / *lo < 1.04;
}

void CameraService::stillLoop()
{
	for (;;) {
		StillFrame f;
		{
			std::unique_lock<std::mutex> q(queueMutex_);
			if (!stillCv_.wait_for(q, 5s, [this] { return quit_ || !stillFrames_.empty(); })) {
				q.unlock();
				FocusAssist::releaseEncoders(); // idle: give the encoders' memory back
				continue;
			}
			if (quit_)
				return;
			f = stillFrames_.front();
			stillFrames_.pop_front();
		}
		if (f.focus) {
			processFocus(f);
			std::lock_guard<std::mutex> lock(mutex_);
			focusQueued_ = false;
			if (stillRequest_)
				stillRequest_->reuse(Request::ReuseBuffers);
			continue;
		}
		processStill(f);
	}
}

// Still thread, no locks held on entry.
void CameraService::processStill(const StillFrame &f)
{
	StillResult r;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		r.meta = meta_;
	}
	auto t0 = Clock::now();
	YuvImage liveCopy;
	{
		std::lock_guard<std::mutex> buffers(buffersMutex_);
		FrameBuffer *stillBuf = f.req->findBuffer(stillStream_);
		FrameBuffer *liveBuf = f.req->findBuffer(liveStream_);
		if (!stillBuf || !liveBuf)
			r.error = "still request lost its buffers";
		else
			encodeStill(stillBuf, liveBuf, f.still, f.live, f.job, r, liveCopy);
	}
	if (r.ok)
		writeSmallCopies(liveCopy, f.job, r);
	r.elapsedMs = int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - stillStarted_).count());
	std::ostringstream stillMsg;
	stillMsg << "still " << (r.ok ? "saved " + f.job.jpegPath : "failed: " + r.error) << " ("
		 << (r.hardwareJpeg ? "hw" : "sw") << " jpeg "
		 << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count() << " ms, total "
		 << r.elapsedMs << " ms)";
	if (r.ok)
		LOG_INFO(stillMsg.str());
	else
		LOG_ERR(stillMsg.str());
	finishStill(r);
}

// Still thread, no locks held on entry: a full-resolution crop around the
// focus spot (re-centred on the subject if the camera moved), its sharpness,
// and the crop plus an overview of the frame as JPEGs.
void CameraService::processFocus(const StillFrame &f)
{
	FocusAssist::Measurement m;
	bool overview;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!focus_.begin(f.spot, m))
			return; // the spot changed while this frame was in flight
		// The overview (a JPEG of the whole frame) is what the dashboard shows
		// while live video is off; with live video on nobody needs it. Encoding
		// it is the costliest step, so at most once per kFocusOverviewInterval.
		const auto now = Clock::now();
		overview = viewers_ == 0 && now - lastOverview_ >= kFocusOverviewInterval;
		if (overview)
			lastOverview_ = now;
	}
	{
		std::lock_guard<std::mutex> buffers(buffersMutex_);
		FrameBuffer *buf = f.req->findBuffer(stillStream_);
		if (!buf || !FocusAssist::extract(m, buf, f.still, overview ? f.req->findBuffer(liveStream_) : nullptr, f.live))
			return;
	}
	FocusAssist::analyse(m);
	std::lock_guard<std::mutex> lock(mutex_);
	focus_.finish(m);
}

void CameraService::wake()
{
	std::lock_guard<std::mutex> lock(mutex_);
	idleSince_ = Clock::now();
	if (!running_)
		start();
}

FocusResult CameraService::focus(float x, float y, float w, float h)
{
	std::lock_guard<std::mutex> lock(mutex_);
	focus_.request(x, y, w, h);
	if (!focusActive_)
		focus_.restart(); // a new session (the last one's lease ran out)
	focusActive_ = true;
	focusLease_ = Clock::now() + kFocusLease;
	if (!running_)
		start();
	return focus_.result();
}

void CameraService::finishStill(const StillResult &r)
{
	StillDone done;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		done = std::move(stillDone_);
		stillDone_ = nullptr;
		stillPending_ = false;
		stillQueued_ = false;
		stillRequest_->reuse(Request::ReuseBuffers);
		idleSince_ = Clock::now();
	}
	if (done)
		done(r);
}

// Called with mutex_ held.
void CameraService::failStillLocked(const std::string &why)
{
	if (!stillPending_)
		return;
	StillResult r;
	r.error = why;
	StillDone done = std::move(stillDone_);
	stillDone_ = nullptr;
	stillPending_ = false;
	stillQueued_ = false;
	if (done)
		std::thread([done, r] { done(r); }).detach(); // never call back with mutex_ held
}

void CameraService::requestStill(const StillJob &job, StillDone done)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (stillPending_) {
		StillResult r;
		r.error = "a photo is already being taken";
		std::thread([done, r] { done(r); }).detach();
		return;
	}
	stillPending_ = true;
	stillQueued_ = false;
	stillJob_ = job;
	stillDone_ = std::move(done);
	stillStarted_ = Clock::now();
	if (hasFocusMotor_ && settings_.af == "auto") {
		std::lock_guard<std::mutex> c(controlsMutex_);
		pendingControls_.set(controls::AfTrigger, int32_t(controls::AfTriggerStart));
	}
	if (!running_)
		start();
	if (!running_)
		failStillLocked(lastError_.empty() ? "camera failed to start" : lastError_);
}

void CameraService::addViewer()
{
	std::lock_guard<std::mutex> lock(mutex_);
	viewers_++;
	if (!running_)
		start();
	updateEncoderLocked();
	if (encoder_)
		encoder_->forceKeyframe();
}

void CameraService::removeViewer()
{
	std::lock_guard<std::mutex> lock(mutex_);
	viewers_ = std::max(0, viewers_ - 1);
	if (viewers_ == 0)
		idleSince_ = Clock::now();
	updateEncoderLocked();
}

void CameraService::requestKeyframe()
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (encoder_)
		encoder_->forceKeyframe();
}

void CameraService::triggerAutofocus()
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!hasFocusMotor_)
		return;
	std::lock_guard<std::mutex> c(controlsMutex_);
	pendingControls_.set(controls::AfTrigger, int32_t(controls::AfTriggerStart));
}

void CameraService::tick()
{
	std::lock_guard<std::mutex> lock(mutex_);
	auto now = Clock::now();
	if (stillPending_ && now - stillStarted_ > kStillTimeout) {
		lastError_ = "photo timed out: the camera is not delivering frames (check the ribbon cable)";
		LOG_ERR(lastError_);
		failStillLocked(lastError_);
		stop(); // a fresh start is the best recovery
		return;
	}
	if (running_ && now - lastFrameAt_ > kFrameTimeout) {
		lastError_ = "camera stopped delivering frames (check the ribbon cable)";
		LOG_ERR(lastError_ << " [completed " << completed_ << ", cancelled " << cancelled_ << ", processed "
				   << processed_ << ", queued-to-us " << frameQueue_.size() << "]");
		failStillLocked(lastError_);
		stop();
		return;
	}
	if (focusActive_ && now > focusLease_) {
		focusActive_ = false;
		idleSince_ = now;
	}
	if (running_ && viewers_ == 0 && !stillPending_ && !focusActive_ && now - idleSince_ > kIdleStop)
		stop();
}

std::vector<std::string> CameraService::set(const std::vector<std::pair<std::string, std::string>> &settings)
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<std::string> errs(settings.size());
	// The profile first, so a restart for another setting already uses its
	// seed; switching a running camera to it waits for the other settings.
	std::string profile = seed_.profile();
	for (size_t i = 0; i < settings.size(); i++)
		if (settings[i].first == "profile") {
			if (validProfileName(settings[i].second))
				profile = settings[i].second;
			else
				errs[i] = "profile must be 1 to 24 letters, digits, _ or -";
		}
	bool switched = profile != seed_.profile();
	seed_.select(profile);
	unsigned starts = starts_;
	for (size_t i = 0; i < settings.size(); i++)
		if (settings[i].first != "profile")
			errs[i] = setLocked(settings[i].first, settings[i].second);
	if (switched && running_ && starts_ == starts) {
		switchProfileLocked();
	} else if (running_ && starts_ == starts && (switch_ == Switch::None || switch_ == Switch::SettingsQueued) &&
		   std::any_of(errs.begin(), errs.end(), [](const std::string &e) { return e.empty(); })) {
		// A photo must not use frames from before this change (ocellus #4):
		// mark the request carrying the new controls; settled() waits until it
		// has completed and auto exposure has converged from there.
		queueControlsLocked(buildControls(settings_, cam_->controls(), hasFocusMotor_), true);
		switch_ = Switch::SettingsQueued;
		framesSinceStart_ = 0; // settled() counts from here
		convergedFrames_ = 0;
		recentExposure_.clear();
	}
	return errs;
}

// Called with mutex_ held.
std::string CameraService::setLocked(const std::string &key, const std::string &value)
{
	SettingEffect effect;
	std::string err = parseSetting(settings_, key, value, effect);
	if (!err.empty())
		return err;

	if (effect == SettingEffect::Bitrate) {
		if (encoder_)
			encoder_->setBitrate(settings_.bitrate);
	} else if (effect == SettingEffect::Reconfigure) {
		if (stillPending_)
			return "busy taking a photo, try again";
		bool wasRunning = running_;
		stop();
		std::string cerr;
		if (!configure(cerr)) {
			lastError_ = cerr;
			return cerr;
		}
		if (wasRunning && viewers_ > 0)
			start();
	} else if (running_) {
		applySettingsLocked();
	}
	return "";
}

// Called with mutex_ held, the camera running and seed_ on the new profile.
// Starts auto exposure over from the profile's seed, as a start does, but
// through requests: the seed in one request, held for two frames, then the
// configured modes. Without a seed (or with fixed exposure) only the
// settings. Photos wait until the request with the settings has completed
// and exposure has converged again (settled()).
void CameraService::switchProfileLocked()
{
	ControlList c = buildControls(settings_, cam_->controls(), hasFocusMotor_);
	bool autoExposure = settings_.shutterUs <= 0 || settings_.gain <= 0;
	seedFramesLeft_ = 0;
	if (seed_.valid() && autoExposure) {
		seed_.apply(c, settings_.awbGains[0] <= 0);
		switch_ = Switch::SeedQueued;
	} else {
		switch_ = Switch::SettingsQueued;
	}
	queueControlsLocked(c, true);
	framesSinceStart_ = 0; // settled() counts from here
	convergedFrames_ = 0;
	recentExposure_.clear();
	LOG_INFO("profile " << seed_.profile() << (switch_ == Switch::SeedQueued ? ": seeding exposure" : ""));
}

std::string CameraService::status()
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::ostringstream o;
	o << "model=" << model_ << " running=" << (running_ ? 1 : 0) << " viewers=" << viewers_
	  << " photo=" << (stillPending_ ? 1 : 0) << " autofocus=" << (hasFocusMotor_ ? 1 : 0)
	  << " profile=" << seed_.profile() << " stamptext=" << percentEncode(settings_.stampText) << " " << focusLimitsStatus();
	if (configured_)
		o << " still=" << config_->at(0).size.toString() << " live=" << config_->at(1).size.toString();
	o << " exposure=" << meta_.exposureUs << " gain=" << meta_.gain << " colourgains=" << meta_.colourGains[0]
	  << "," << meta_.colourGains[1] << " colourtemp=" << meta_.colourTemp << " lux=" << meta_.lux
	  << " focusfom=" << meta_.focusFom << " lens=" << meta_.lensPosition << " afstate=" << meta_.afState;
	if (!lastError_.empty()) {
		std::string e = lastError_;
		std::replace(e.begin(), e.end(), ' ', '_');
		o << " error=" << e;
	}
	return o.str();
}
