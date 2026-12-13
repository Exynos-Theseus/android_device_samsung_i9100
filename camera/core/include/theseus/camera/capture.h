// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: streaming from a V4L2 capture node with mmap
// buffers.  Handles both the single-planar and the multi-planar API (the
// Exynos 4 FIMC only offers the multi-planar one); only one-plane pixel
// formats are accepted.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "theseus/camera/io.h"

namespace theseus::camera {

struct StreamFormat {
    uint32_t fourcc = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bytesPerLine = 0;
    uint32_t sizeImage = 0;
};

struct BufferInfo {
    uint32_t index = 0;
    uint32_t length = 0;    // bytes to mmap
    uint32_t offset = 0;    // mmap offset on the video node
};

struct Dequeued {
    uint32_t index = 0;
    uint32_t bytesUsed = 0;
    uint32_t offset = 0;
    uint32_t length = 0;
    bool error = false;          // V4L2_BUF_FLAG_ERROR
    bool monotonic = false;      // the timestamp is CLOCK_MONOTONIC
    int64_t timestampNs = 0;
};

class Capture {
  public:
    explicit Capture(Io& io);
    ~Capture();
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    // Opens the node, or adopts an already open descriptor (not closed by
    // Capture).  Checks VIDIOC_QUERYCAP for capture + streaming.  0 or -errno
    // (-ENODEV: not a streaming capture node).
    int open(const std::string& path);
    int attach(int fd);
    void close();

    int fd() const { return mFd; }
    bool multiplanar() const { return mMplane; }

    // VIDIOC_S_FMT.  The driver's answer must be exactly what was asked for,
    // one plane, a line at least width * bytesPerPixel and an image at least
    // bytesPerLine * height; otherwise -EINVAL.
    int setFormat(uint32_t fourcc, uint32_t width, uint32_t height, StreamFormat* out);
    // VIDIOC_S_PARM.  0, -EINVAL if the node has no frame rate control, or -errno.
    int setFrameRate(uint32_t fps);
    // VIDIOC_REQBUFS (mmap).  count 0 frees the buffers.
    int requestBuffers(uint32_t count, uint32_t* granted);
    int queryBuffer(uint32_t index, BufferInfo* out);
    int queue(uint32_t index);
    int dequeue(Dequeued* out);
    // Waits at most timeoutMs for a frame, then dequeues it: -ETIMEDOUT if none came (a stalled
    // sensor must not block the caller forever).
    int dequeue(Dequeued* out, int timeoutMs);
    int streamOn();
    int streamOff();

    // REQBUFS + QUERYBUF + QBUF for every buffer + STREAMON, once.  On any
    // failure the queue is left empty (STREAMOFF, REQBUFS 0) and the error is
    // returned; nothing is retried: an exynos4-is FIMC whose STREAMON failed
    // in set_stream stays busy until reboot, so hammering it gains nothing.
    // On success *buffers has one entry per granted buffer.
    int start(uint32_t count, std::vector<BufferInfo>* buffers);
    // STREAMOFF + REQBUFS 0.  Returns the first error.
    int stop();

    uint32_t bufferCount() const { return mBuffers; }
    const StreamFormat& format() const { return mFormat; }

  private:
    uint32_t bufType() const;

    Io& mIo;
    int mFd = -1;
    bool mOwnFd = false;
    bool mMplane = false;
    uint32_t mBuffers = 0;
    StreamFormat mFormat;
};

// Bytes per pixel of the packed formats Capture accepts (YUYV family), 0 otherwise.
// JPEG / MJPEG: one plane whose size the driver chooses.
bool isCompressedFormat(uint32_t fourcc);
// The largest compressed frame setFormat() accepts (FIMC_MAX_JPEG_BUF_SIZE is 10 MiB).
constexpr uint32_t kMaxCompressedBytes = 16u << 20;

uint32_t packedBytesPerPixel(uint32_t fourcc);

}  // namespace theseus::camera
