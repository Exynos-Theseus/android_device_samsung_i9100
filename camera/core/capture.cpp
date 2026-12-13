// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/capture.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>

#include <cstring>

namespace theseus::camera {

namespace {
// More than this is a driver answer we do not trust (the HAL asks for 4-8).
constexpr uint32_t kMaxBuffers = 32;
}  // namespace

bool isCompressedFormat(uint32_t fourcc) {
    return fourcc == V4L2_PIX_FMT_JPEG || fourcc == V4L2_PIX_FMT_MJPEG;
}

uint32_t packedBytesPerPixel(uint32_t fourcc) {
    switch (fourcc) {
        case V4L2_PIX_FMT_YUYV:
        case V4L2_PIX_FMT_YVYU:
        case V4L2_PIX_FMT_UYVY:
        case V4L2_PIX_FMT_VYUY:
            return 2;
        default:
            return 0;
    }
}

Capture::Capture(Io& io) : mIo(io) {}

Capture::~Capture() {
    close();
}

void Capture::close() {
    if (mFd >= 0 && mOwnFd) mIo.close(mFd);
    mFd = -1;
    mOwnFd = false;
    mBuffers = 0;
    mFormat = StreamFormat();
}

int Capture::open(const std::string& path) {
    close();
    int fd = mIo.open(path, O_RDWR);
    if (fd < 0) return fd;
    int r = attach(fd);
    if (r < 0) {
        mIo.close(fd);
        return r;
    }
    mOwnFd = true;
    return 0;
}

int Capture::attach(int fd) {
    close();
    struct v4l2_capability cap;
    std::memset(&cap, 0, sizeof(cap));
    int r = mIo.ioctl(fd, VIDIOC_QUERYCAP, &cap);
    if (r < 0) return r;
    uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & V4L2_CAP_STREAMING)) return -ENODEV;
    if (caps & V4L2_CAP_VIDEO_CAPTURE_MPLANE) mMplane = true;
    else if (caps & V4L2_CAP_VIDEO_CAPTURE) mMplane = false;
    else return -ENODEV;
    mFd = fd;
    mOwnFd = false;
    return 0;
}

uint32_t Capture::bufType() const {
    return mMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
}

int Capture::setFormat(uint32_t fourcc, uint32_t width, uint32_t height, StreamFormat* out) {
    if (mFd < 0) return -EBADF;
    const bool compressed = isCompressedFormat(fourcc);
    uint32_t bpp = packedBytesPerPixel(fourcc);
    if ((bpp == 0 && !compressed) || width == 0 || height == 0) return -EINVAL;
    struct v4l2_format f;
    std::memset(&f, 0, sizeof(f));
    f.type = bufType();
    if (mMplane) {
        f.fmt.pix_mp.width = width;
        f.fmt.pix_mp.height = height;
        f.fmt.pix_mp.pixelformat = fourcc;
        f.fmt.pix_mp.field = V4L2_FIELD_NONE;
        f.fmt.pix_mp.num_planes = 1;
    } else {
        f.fmt.pix.width = width;
        f.fmt.pix.height = height;
        f.fmt.pix.pixelformat = fourcc;
        f.fmt.pix.field = V4L2_FIELD_NONE;
    }
    int r = mIo.ioctl(mFd, VIDIOC_S_FMT, &f);
    if (r < 0) return r;

    StreamFormat got;
    if (mMplane) {
        if (f.fmt.pix_mp.num_planes != 1) return -EINVAL;
        got.fourcc = f.fmt.pix_mp.pixelformat;
        got.width = f.fmt.pix_mp.width;
        got.height = f.fmt.pix_mp.height;
        got.bytesPerLine = f.fmt.pix_mp.plane_fmt[0].bytesperline;
        got.sizeImage = f.fmt.pix_mp.plane_fmt[0].sizeimage;
    } else {
        got.fourcc = f.fmt.pix.pixelformat;
        got.width = f.fmt.pix.width;
        got.height = f.fmt.pix.height;
        got.bytesPerLine = f.fmt.pix.bytesperline;
        got.sizeImage = f.fmt.pix.sizeimage;
    }
    if (got.fourcc != fourcc || got.width != width || got.height != height) return -EINVAL;
    if (compressed) {
        // The driver sizes the buffer (for JPEG from the sensor's frame descriptor).
        if (got.sizeImage == 0 || got.sizeImage > kMaxCompressedBytes) return -EINVAL;
        mFormat = got;
        if (out) *out = got;
        return 0;
    }
    if (got.bytesPerLine < width * bpp) return -EINVAL;
    if (static_cast<uint64_t>(got.sizeImage) <
        static_cast<uint64_t>(got.bytesPerLine) * height)
        return -EINVAL;
    mFormat = got;
    if (out) *out = got;
    return 0;
}

int Capture::setFrameRate(uint32_t fps) {
    if (mFd < 0) return -EBADF;
    if (fps == 0) return -EINVAL;
    struct v4l2_streamparm p;
    std::memset(&p, 0, sizeof(p));
    p.type = bufType();
    int r = mIo.ioctl(mFd, VIDIOC_G_PARM, &p);
    if (r == -ENOTTY || r == -EINVAL) return -EINVAL;
    if (r < 0) return r;
    if (!(p.parm.capture.capability & V4L2_CAP_TIMEPERFRAME)) return -EINVAL;
    p.parm.capture.timeperframe.numerator = 1;
    p.parm.capture.timeperframe.denominator = fps;
    r = mIo.ioctl(mFd, VIDIOC_S_PARM, &p);
    if (r == -ENOTTY) return -EINVAL;
    return r;
}

int Capture::requestBuffers(uint32_t count, uint32_t* granted) {
    if (mFd < 0) return -EBADF;
    if (count > kMaxBuffers) return -EINVAL;
    struct v4l2_requestbuffers rb;
    std::memset(&rb, 0, sizeof(rb));
    rb.type = bufType();
    rb.memory = V4L2_MEMORY_MMAP;
    rb.count = count;
    int r = mIo.ioctl(mFd, VIDIOC_REQBUFS, &rb);
    if (r < 0) return r;
    if (rb.count > kMaxBuffers || (count > 0 && rb.count == 0)) {
        mBuffers = 0;
        return -ENOMEM;
    }
    mBuffers = count == 0 ? 0 : rb.count;
    if (granted) *granted = mBuffers;
    return 0;
}

int Capture::queryBuffer(uint32_t index, BufferInfo* out) {
    if (mFd < 0) return -EBADF;
    if (index >= mBuffers) return -EINVAL;
    struct v4l2_buffer b;
    struct v4l2_plane planes[VIDEO_MAX_PLANES];
    std::memset(&b, 0, sizeof(b));
    std::memset(planes, 0, sizeof(planes));
    b.type = bufType();
    b.memory = V4L2_MEMORY_MMAP;
    b.index = index;
    if (mMplane) {
        b.m.planes = planes;
        b.length = 1;
    }
    int r = mIo.ioctl(mFd, VIDIOC_QUERYBUF, &b);
    if (r < 0) return r;
    BufferInfo bi;
    bi.index = index;
    if (mMplane) {
        if (b.length != 1) return -EINVAL;
        bi.length = planes[0].length;
        bi.offset = planes[0].m.mem_offset;
    } else {
        bi.length = b.length;
        bi.offset = b.m.offset;
    }
    if (bi.length < mFormat.sizeImage) return -EINVAL;
    if (out) *out = bi;
    return 0;
}

int Capture::queue(uint32_t index) {
    if (mFd < 0) return -EBADF;
    if (index >= mBuffers) return -EINVAL;
    struct v4l2_buffer b;
    struct v4l2_plane planes[VIDEO_MAX_PLANES];
    std::memset(&b, 0, sizeof(b));
    std::memset(planes, 0, sizeof(planes));
    b.type = bufType();
    b.memory = V4L2_MEMORY_MMAP;
    b.index = index;
    if (mMplane) {
        b.m.planes = planes;
        b.length = 1;
    }
    return mIo.ioctl(mFd, VIDIOC_QBUF, &b);
}

int Capture::dequeue(Dequeued* out) {
    if (mFd < 0) return -EBADF;
    struct v4l2_buffer b;
    struct v4l2_plane planes[VIDEO_MAX_PLANES];
    std::memset(&b, 0, sizeof(b));
    std::memset(planes, 0, sizeof(planes));
    b.type = bufType();
    b.memory = V4L2_MEMORY_MMAP;
    if (mMplane) {
        b.m.planes = planes;
        b.length = 1;
    }
    int r = mIo.ioctl(mFd, VIDIOC_DQBUF, &b);
    if (r < 0) return r;
    if (b.index >= mBuffers) return -EPROTO;
    Dequeued d;
    d.index = b.index;
    if (mMplane) {
        if (b.length != 1) return -EPROTO;
        d.bytesUsed = planes[0].bytesused;
        d.offset = planes[0].m.mem_offset;
        d.length = planes[0].length;
    } else {
        d.bytesUsed = b.bytesused;
        d.offset = b.m.offset;
        d.length = b.length;
    }
    if (d.bytesUsed > d.length) return -EPROTO;
    d.error = (b.flags & V4L2_BUF_FLAG_ERROR) != 0;
    d.monotonic = (b.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) == V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
    d.timestampNs = static_cast<int64_t>(b.timestamp.tv_sec) * 1000000000LL +
                    static_cast<int64_t>(b.timestamp.tv_usec) * 1000LL;
    if (out) *out = d;
    return 0;
}

int Capture::start(uint32_t count, std::vector<BufferInfo>* buffers) {
    if (mFd < 0) return -EBADF;
    if (mFormat.sizeImage == 0) return -EINVAL;   // setFormat() first
    std::vector<BufferInfo> got;
    uint32_t n = 0;
    int r = requestBuffers(count, &n);
    if (r < 0) return r;
    for (uint32_t i = 0; i < n && r == 0; ++i) {
        BufferInfo bi;
        r = queryBuffer(i, &bi);
        if (r == 0) {
            got.push_back(bi);
            r = queue(i);
        }
    }
    if (r == 0) r = streamOn();
    if (r < 0) {
        streamOff();
        requestBuffers(0, nullptr);
        return r;
    }
    if (buffers) *buffers = got;
    return 0;
}

int Capture::stop() {
    if (mFd < 0) return -EBADF;
    int r = streamOff();
    int r2 = requestBuffers(0, nullptr);
    return r < 0 ? r : r2;
}

int Capture::dequeue(Dequeued* out, int timeoutMs) {
    if (mFd < 0) return -EBADF;
    int r = mIo.pollIn(mFd, timeoutMs);
    if (r < 0) return r;
    if (r == 0) return -ETIMEDOUT;
    return dequeue(out);
}

int Capture::streamOn() {
    if (mFd < 0) return -EBADF;
    int type = static_cast<int>(bufType());
    return mIo.ioctl(mFd, VIDIOC_STREAMON, &type);
}

int Capture::streamOff() {
    if (mFd < 0) return -EBADF;
    int type = static_cast<int>(bufType());
    return mIo.ioctl(mFd, VIDIOC_STREAMOFF, &type);
}

}  // namespace theseus::camera
