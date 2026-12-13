// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/io.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace theseus::camera {
namespace {

class SystemIo final : public Io {
  public:
    int open(const std::string& path, int flags) override {
        int fd;
        do {
            fd = ::open(path.c_str(), flags | O_CLOEXEC);
        } while (fd < 0 && errno == EINTR);
        return fd < 0 ? -errno : fd;
    }

    int close(int fd) override { return ::close(fd) < 0 ? -errno : 0; }

    int ioctl(int fd, unsigned long request, void* arg) override {
        int r;
        do {
#ifdef __GLIBC__
            r = ::ioctl(fd, request, arg);
#else
            // bionic and musl declare ioctl(int, int, ...); the kernel reads
            // the request as an unsigned 32-bit value either way.
            r = ::ioctl(fd, static_cast<int>(static_cast<uint32_t>(request)), arg);
#endif
        } while (r < 0 && errno == EINTR);
        return r < 0 ? -errno : 0;
    }

    const void* mmap(int fd, size_t length, uint32_t offset) override {
        void* p = ::mmap(nullptr, length, PROT_READ, MAP_SHARED, fd, static_cast<off_t>(offset));
        return p == MAP_FAILED ? nullptr : p;
    }
    int munmap(const void* addr, size_t length) override {
        return ::munmap(const_cast<void*>(addr), length) < 0 ? -errno : 0;
    }
    int pollIn(int fd, int timeoutMs) override {
        struct pollfd p = {fd, POLLIN, 0};
        int r;
        do {
            r = ::poll(&p, 1, timeoutMs);
        } while (r < 0 && errno == EINTR);
        if (r < 0) return -errno;
        if (r == 0) return 0;
        if (p.revents & (POLLERR | POLLNVAL)) return -EIO;
        return 1;
    }

    int listDir(const std::string& dir, std::vector<std::string>* names) override {
        DIR* d = ::opendir(dir.c_str());
        if (d == nullptr) return -errno;
        names->clear();
        while (struct dirent* de = ::readdir(d)) {
            std::string n(de->d_name);
            if (n != "." && n != "..") names->push_back(n);
        }
        ::closedir(d);
        return 0;
    }

    int charDevice(const std::string& path, uint32_t* major, uint32_t* minor) override {
        struct stat st;
        if (::stat(path.c_str(), &st) < 0) return -errno;
        if (!S_ISCHR(st.st_mode)) return -ENOTTY;
        *major = static_cast<uint32_t>(major_of(st.st_rdev));
        *minor = static_cast<uint32_t>(minor_of(st.st_rdev));
        return 0;
    }

  private:
    static unsigned major_of(dev_t d) { return major(d); }
    static unsigned minor_of(dev_t d) { return minor(d); }
};

}  // namespace

Io& systemIo() {
    static SystemIo io;
    return io;
}

}  // namespace theseus::camera
