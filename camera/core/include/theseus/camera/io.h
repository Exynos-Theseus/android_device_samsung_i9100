// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: the system calls the core makes, behind an
// interface so the unit tests can replace the kernel with a model.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace theseus::camera {

class Io {
  public:
    virtual ~Io() = default;
    // Returns a file descriptor, or -errno.
    virtual int open(const std::string& path, int flags) = 0;
    virtual int close(int fd) = 0;
    // Returns 0, or -errno.  EINTR is retried by the implementation.
    virtual int ioctl(int fd, unsigned long request, void* arg) = 0;
    // Names in a directory (without "." and ".."); 0 or -errno.
    virtual int listDir(const std::string& dir, std::vector<std::string>* names) = 0;
    // Waits until fd is readable: 1, 0 on timeout, or -errno.
    virtual int pollIn(int fd, int timeoutMs) = 0;
    // The device number of a character device node; 0, -ENOTTY (not a
    // character device) or -errno.
    virtual int charDevice(const std::string& path, uint32_t* major, uint32_t* minor) = 0;
    // Maps a capture buffer read-only (MAP_SHARED): the address, or nullptr.
    virtual const void* mmap(int fd, size_t length, uint32_t offset) = 0;
    virtual int munmap(const void* addr, size_t length) = 0;
};

// The real system calls.
Io& systemIo();

}  // namespace theseus::camera
