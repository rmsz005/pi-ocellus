// ocellus: owns the camera and serves it over a local Unix socket: the poll loop,
// client connections and the fan-out of video frames to STREAM clients. The
// command protocol itself is in protocol.h.

#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

#include "camera.h"
#include "camera_wait.h"
#include "log.h"
#include "protocol.h"
#include "still_path.h"
#include "tuning_file.h"

namespace {

constexpr const char *kSocketPath = "/run/ocellus/ocellus.sock";
constexpr size_t kMaxLine = 4096;
constexpr size_t kMaxVideoBacklog = 2 << 20; // drop frames for a viewer this far behind

struct Client {
	int fd;
	uint64_t id;
	std::string in, out;
	bool video = false;
	bool waitKeyframe = true;
};

struct Event {
	uint64_t clientId = 0; // 0 = video frame for all stream clients
	std::string line;
	std::shared_ptr<std::string> frame;
	bool keyframe = false;
};

std::mutex eventsMutex;
std::deque<Event> events;
int eventFd = -1;

void postEvent(Event e)
{
	{
		std::lock_guard<std::mutex> lock(eventsMutex);
		events.push_back(std::move(e));
	}
	uint64_t one = 1;
	(void)!write(eventFd, &one, sizeof(one));
}

int listenSocket()
{
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	sockaddr_un addr{};
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, kSocketPath, sizeof(addr.sun_path) - 1);
	unlink(kSocketPath);
	if (fd < 0 || bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) || listen(fd, 8)) {
		LOG_ERR("cannot listen on " << kSocketPath << ": " << strerror(errno));
		return -1;
	}
	chmod(kSocketPath, 0660);
	return fd;
}

} // namespace

int main(int argc, char **argv)
{
	if (argc > 1 && (std::string(argv[1]) == "-version" || std::string(argv[1]) == "--version")) {
		printf("%s (protocol %d)\n", kOcellusVersion, kProtocolVersion);
		return 0;
	}
	signal(SIGPIPE, SIG_IGN);
	sigset_t mask;
	sigemptyset(&mask);
	sigaddset(&mask, SIGTERM);
	sigaddset(&mask, SIGINT);
	sigprocmask(SIG_BLOCK, &mask, nullptr);
	int sigFd = signalfd(-1, &mask, SFD_CLOEXEC);
	eventFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);

	// The colour profile a client picked: libcamera reads it from the
	// environment when its CameraManager starts (in camera.init below).
	const TuningChoice tuning = tuningFromSetting(getenv("OCELLUS_TUNING_FILE"), kTuningDir);
	if (tuning.status == TuningStatus::Accepted) {
		setenv("LIBCAMERA_RPI_TUNING_FILE", tuning.path.c_str(), 1);
		LOG_INFO("colour profile " << tuning.path);
	} else if (tuning.status == TuningStatus::Refused) {
		LOG_WARN("colour profile setting ignored, using the default: " << tuning.reason);
	}

	CameraService camera([](const uint8_t *data, size_t len, int64_t tsUs, bool key) {
		Event e;
		e.frame = videoPacket(data, len, tsUs, key);
		e.keyframe = key;
		postEvent(std::move(e));
	});
	std::string err;
	// A SIGTERM/SIGINT while waiting for the camera ends the program at once.
	bool stoppedWhileWaiting = false;
	auto sleepOrStop = [sigFd, &stoppedWhileWaiting](int ms) {
		pollfd p{ sigFd, POLLIN, 0 };
		stoppedWhileWaiting = poll(&p, 1, ms) > 0 && (p.revents & POLLIN);
		return stoppedWhileWaiting;
	};
	if (!camera.init(err, cameraWaitSeconds(getenv("OCELLUS_CAMERA_WAIT")), sleepOrStop)) {
		if (stoppedWhileWaiting)
			return 0; // told to stop while waiting
		LOG_ERR(err);
		return 1; // systemd restarts us; a missing camera is reported by tintype
	}
	int listenFd = listenSocket();
	if (listenFd < 0)
		return 1;
	LOG_INFO("listening on " << kSocketPath << "; photos only inside " << stillDir());

	std::map<int, Client> clients;
	uint64_t nextId = 1;

	auto closeClient = [&](int fd) {
		auto it = clients.find(fd);
		if (it == clients.end())
			return;
		if (it->second.video)
			camera.removeViewer();
		close(fd);
		clients.erase(it);
	};

	auto handleLine = [&](Client &c, const std::string &line) {
		uint64_t id = c.id;
		CommandResult r = runCommand(camera, line, [id](std::string reply) {
			Event e;
			e.clientId = id;
			e.line = std::move(reply);
			postEvent(std::move(e));
		});
		c.out += r.reply;
		if (r.startStream) {
			c.video = true;
			c.waitKeyframe = true;
			camera.addViewer();
		}
	};

	bool quit = false;
	while (!quit) {
		std::vector<pollfd> fds{ { listenFd, POLLIN, 0 }, { eventFd, POLLIN, 0 }, { sigFd, POLLIN, 0 } };
		for (auto &[fd, c] : clients)
			fds.push_back({ fd, short(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0 });
		if (poll(fds.data(), fds.size(), 1000) < 0 && errno != EINTR)
			break;
		camera.tick();

		if (fds[2].revents & POLLIN)
			quit = true;

		if (fds[0].revents & POLLIN) {
			int fd;
			while ((fd = accept4(listenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0)
				clients[fd] = Client{ fd, nextId++, {}, {} };
		}

		if (fds[1].revents & POLLIN) {
			uint64_t n;
			(void)!read(eventFd, &n, sizeof(n));
			std::deque<Event> batch;
			{
				std::lock_guard<std::mutex> lock(eventsMutex);
				batch.swap(events);
			}
			for (Event &e : batch) {
				for (auto &[fd, c] : clients) {
					if (e.frame && c.video) {
						if (c.waitKeyframe && !e.keyframe)
							continue;
						if (c.out.size() > kMaxVideoBacklog) {
							c.waitKeyframe = true; // too slow: skip to the next keyframe
							camera.requestKeyframe();
							continue;
						}
						c.waitKeyframe = false;
						c.out += *e.frame;
					} else if (!e.frame && c.id == e.clientId) {
						c.out += e.line + "\n";
					}
				}
			}
		}

		std::vector<int> dead;
		for (size_t i = 3; i < fds.size(); i++) {
			auto it = clients.find(fds[i].fd);
			if (it == clients.end())
				continue;
			Client &c = it->second;
			if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
				dead.push_back(c.fd);
				continue;
			}
			if (fds[i].revents & POLLIN) {
				char buf[1024];
				ssize_t n = read(c.fd, buf, sizeof(buf));
				if (n <= 0) {
					dead.push_back(c.fd);
					continue;
				}
				if (!c.video) {
					c.in.append(buf, n);
					size_t nl;
					while ((nl = c.in.find('\n')) != std::string::npos) {
						std::string line = c.in.substr(0, nl);
						c.in.erase(0, nl + 1);
						if (!line.empty() && line.back() == '\r')
							line.pop_back();
						handleLine(c, line);
					}
					if (c.in.size() > kMaxLine)
						dead.push_back(c.fd);
				}
			}
			if (!c.out.empty()) {
				ssize_t n = write(c.fd, c.out.data(), c.out.size());
				if (n > 0)
					c.out.erase(0, n);
				else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
					dead.push_back(c.fd);
			}
		}
		for (int fd : dead)
			closeClient(fd);
	}

	LOG_INFO("shutting down");
	for (auto &[fd, c] : clients)
		close(fd);
	close(listenFd);
	unlink(kSocketPath);
	return 0;
}
