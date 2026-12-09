#include "frame_io.h"

#include <cstdio>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

DmaMapping::DmaMapping(int fd, size_t len) : fd_(fd), len_(len)
{
	ptr_ = mmap(nullptr, len, PROT_READ, MAP_SHARED, fd, 0);
	if (ptr_ == MAP_FAILED) {
		ptr_ = nullptr;
		return;
	}
	dma_buf_sync s{ DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
	ioctl(fd_, DMA_BUF_IOCTL_SYNC, &s);
}

DmaMapping::~DmaMapping()
{
	if (!ptr_)
		return;
	dma_buf_sync s{ DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ };
	ioctl(fd_, DMA_BUF_IOCTL_SYNC, &s);
	munmap(ptr_, len_);
}

// Written to a temporary file, flushed to the storage, renamed into place,
// and the directory flushed too: after a power cut or a hard reset the file
// is either the old one or the whole new one, never empty (a photo taken a
// minute before a watchdog reset was left empty without this).
bool writeFileAtomic(const std::string &path, const std::vector<uint8_t> &data)
{
	const std::string tmp = path + ".tmp";
	// O_NOFOLLOW: a symlink planted at the temporary name is not written through.
	int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (fd < 0)
		return false;
	size_t done = 0;
	while (done < data.size()) {
		ssize_t n = write(fd, data.data() + done, data.size() - done);
		if (n <= 0) {
			close(fd);
			unlink(tmp.c_str());
			return false;
		}
		done += size_t(n);
	}
	if (fsync(fd) != 0) {
		close(fd);
		unlink(tmp.c_str());
		return false;
	}
	close(fd);
	if (rename(tmp.c_str(), path.c_str()) != 0) {
		unlink(tmp.c_str());
		return false;
	}
	const size_t slash = path.rfind('/');
	const std::string dir = slash == std::string::npos ? "." : slash == 0 ? "/" : path.substr(0, slash);
	int dfd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd >= 0) {
		fsync(dfd);
		close(dfd);
	}
	return true;
}
