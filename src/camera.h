// The camera pipeline. One libcamera session produces two outputs from the
// same sensor frames: a small "live" stream fed to the hardware H.264 encoder,
// and a full-resolution "still" stream that is only written when a photo is
// requested. Live view and photos therefore share one auto exposure, auto
// white balance and autofocus state, and a photo never interrupts live view.
//
// The camera runs only while it is needed (live viewers, focus assist or a
// pending photo) and stops after a short idle period.
//
// CameraService owns the camera, its configuration and buffers, the request
// lifecycle and the threads, and hands frames to the modules that do the work:
// controls.h (settings), exposure_seed.h, live_stamp.h, still.h (photos) and
// focus_assist.h. Those have no locks of their own; the locks are all here.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <libcamera/libcamera.h>

#include "controls.h"
#include "exposure_seed.h"
#include "focus_assist.h"
#include "live_stamp.h"
#include "m2m.h"
#include "still.h"

class CameraService {
public:
	using VideoOut = H264Encoder::Output;
	using StillDone = std::function<void(const StillResult &)>;

	explicit CameraService(VideoOut videoOut);
	~CameraService();

	// Opens the camera. If none is found yet, looks again (restarting the
	// libcamera manager) for up to waitSeconds; sleepOrStop(ms) sleeps and
	// returns true when a shutdown was requested.
	bool init(std::string &err, int waitSeconds = 0, std::function<bool(int)> sleepOrStop = nullptr);
	std::string model() const { return model_; }

	// Applies the settings of one SET line (key, value pairs, any order);
	// returns an error message per setting, "" for those applied. A profile=
	// takes effect after the other settings, so the order doesn't matter.
	std::vector<std::string> set(const std::vector<std::pair<std::string, std::string>> &settings);
	void addViewer();
	void removeViewer();
	void requestKeyframe();
	// Starts the camera if needed and calls done (on a worker thread) when the
	// photo is written or has failed.
	void requestStill(const StillJob &job, StillDone done);
	void triggerAutofocus();
	// Starts the camera (if it isn't running) and restarts the idle delay.
	void wake();
	// Starts or extends (a few-second lease) focus measuring in a box centred
	// on x, y with size w x h (all fractions of the frame; w, h = 0 for the
	// default size), and returns the latest result.
	FocusResult focus(float x, float y, float w, float h);
	// Periodic housekeeping from the main loop: idle shutdown and hang detection.
	void tick();
	std::string status();

private:
	using Clock = std::chrono::steady_clock;

	bool reacquire(std::string &err);

	bool configure(std::string &err);
	void start();
	void stop();
	void requeue(libcamera::Request *req);
	void onRequestCompleted(libcamera::Request *req);
	void frameLoop();
	void stillLoop();
	void processFrame(libcamera::Request *req);
	bool settled() const;
	void applySettingsLocked();
	void queueControlsLocked(const libcamera::ControlList &c, bool mark);
	std::string setLocked(const std::string &key, const std::string &value);
	void switchProfileLocked();
	void updateEncoderLocked();
	void finishStill(const StillResult &r);
	void failStillLocked(const std::string &why);
	struct StillFrame {
		libcamera::Request *req;
		libcamera::StreamConfiguration still, live;
		StillJob job;
		bool focus = false; // a focus measurement, not a photo
		FocusAssist::Spot spot;
	};
	void processFocus(const StillFrame &f);
	void processStill(const StillFrame &f);
	std::deque<StillFrame> stillFrames_;

	VideoOut videoOut_;
	std::unique_ptr<libcamera::CameraManager> manager_;
	std::shared_ptr<libcamera::Camera> cam_;
	std::unique_ptr<libcamera::CameraConfiguration> config_;
	std::unique_ptr<libcamera::FrameBufferAllocator> alloc_;
	libcamera::Stream *stillStream_ = nullptr, *liveStream_ = nullptr;
	std::vector<std::unique_ptr<libcamera::Request>> liveRequests_;
	std::vector<libcamera::Request *> parked_; // live requests held back during focus assist (see processFrame)
	std::unique_ptr<libcamera::Request> stillRequest_;
	// Live buffers mapped for writing the timestamp, unmapped before the
	// allocator frees them. Guarded by mutex_.
	LiveStamp stamp_;
	std::string model_;
	bool hasFocusMotor_ = false;

	// running_ is atomic and pending controls have their own lock so that
	// requeue() never needs mutex_: it is called from the encoder's thread,
	// including while mutex_ is held during encoder teardown.
	std::atomic<bool> running_{ false };
	std::mutex controlsMutex_;
	libcamera::ControlList pendingControls_;
	// A marked change of controls (queueControlsLocked) is tracked to the
	// request that carries it: markNext_ until the next requeue takes the
	// pending controls, then marked_ until that request completes.
	bool markNext_ = false;
	libcamera::Request *marked_ = nullptr;

	std::mutex mutex_; // guards everything below
	Settings settings_;
	bool configured_ = false, needReconfigure_ = false;
	int viewers_ = 0;
	Clock::time_point idleSince_ = Clock::now();
	Clock::time_point lastFrameAt_ = Clock::now();
	std::unique_ptr<H264Encoder> encoder_;
	FrameMeta meta_;
	int framesSinceStart_ = 0;
	int convergedFrames_ = 0; // consecutive frames with AeState == Converged (-1: not reported)
	// Last converged exposure and colour, used to seed the next start so auto
	// exposure begins near the answer instead of from scratch.
	ExposureSeed seed_;
	int seedFramesLeft_ = 0;
	unsigned starts_ = 0; // camera starts, to tell whether a SET restarted it
	// A profile switch while running (switchProfileLocked): the new profile's
	// seed in flight to the camera, then held for seedFramesLeft_ frames, then
	// the configured modes in flight. Photos wait until it's done.
	enum class Switch { None, SeedQueued, Seeding, SettingsQueued } switch_ = Switch::None;
	std::deque<double> recentExposure_;
	std::string lastError_;

	bool stillPending_ = false, stillQueued_ = false;

	// Focus assist: measuring while the lease lasts, one still request at a time.
	bool focusActive_ = false, focusQueued_ = false;
	Clock::time_point focusLease_, lastFocusQueued_, lastOverview_;
	FocusAssist focus_;

	// Held while the still thread reads a camera buffer, so a reconfigure
	// can't free buffers under it. Lock order: mutex_ before buffersMutex_
	// (configure); the still thread never holds both.
	std::mutex buffersMutex_;
	StillJob stillJob_;
	StillDone stillDone_;
	Clock::time_point stillStarted_;

	// Completed requests are handed from libcamera's thread to ours.
	// Lock order: mutex_ before queueMutex_.
	std::mutex queueMutex_;
	std::condition_variable frameCv_, stillCv_;
	std::deque<libcamera::Request *> frameQueue_;
	std::atomic<unsigned> completed_{ 0 }, cancelled_{ 0 }, processed_{ 0 };
	bool quit_ = false;
	std::thread frameThread_, stillThread_;
};
