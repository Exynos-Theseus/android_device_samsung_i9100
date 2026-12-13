// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/camera.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>

#include <cstring>

namespace theseus::camera {

Camera::Camera(Io& io, const CameraSpec& spec, std::string devDir)
    : mIo(io), mSpec(spec), mDevDir(devDir), mMedia(io, std::move(devDir)) {}

Camera::~Camera() {
    release();
}

void Camera::closeSubdevs() {
    for (auto& n : mSubdevs) mIo.close(n.fd);
    mSubdevs.clear();
}

void Camera::release() {
    closeSubdevs();
    mMedia.close();
    mPrepared = false;
    mVideoPath.clear();
    mAfSupport = -1;
}

// Every entity the spec names must exist (and a prefix must be unambiguous).
int Camera::check() {
    const MediaEntity* video = mMedia.find(mSpec.video);
    if (video == nullptr || video->devnode.empty()) return -ENOENT;
    for (const auto& l : mSpec.links)
        if (!mMedia.find(l.first.entity) || !mMedia.find(l.second.entity)) return -ENOENT;
    for (const auto& s : mSpec.steps) {
        const MediaEntity* e = mMedia.find(s.pad.entity);
        if (e == nullptr || e->devnode.empty() || s.pad.pad >= e->pads) return -ENOENT;
    }
    if (!mSpec.focus.empty()) {
        const MediaEntity* e = mMedia.find(mSpec.focus);
        if (e == nullptr || e->devnode.empty()) return -ENOENT;
    }
    return 0;
}

int Camera::probe() {
    release();
    int r = mMedia.open(mSpec.mediaDriver);
    if (r == 0) r = check();
    release();
    return r;
}

int Camera::prepare() {
    release();
    int r = mMedia.open(mSpec.mediaDriver);
    if (r < 0) return r;
    r = check();   // before anything is changed
    if (r < 0) {
        release();
        return r;
    }
    const MediaEntity* video = mMedia.find(mSpec.video);

    for (const auto& l : mSpec.links) {
        r = mMedia.enableLink(l.first, l.second);
        if (r < 0) {
            release();
            return r;
        }
    }
    mVideoPath = video->devnode;
    mPrepared = true;
    return 0;
}

const Mode* Camera::findMode(uint32_t width, uint32_t height) const {
    for (const auto& m : mSpec.modes)
        if (m.width == width && m.height == height) return &m;
    return nullptr;
}

int Camera::subdevFd(const PadRef& pad, int* fd) {
    const MediaEntity* e = mMedia.find(pad.entity);
    if (e == nullptr || e->devnode.empty()) return -ENOENT;
    for (const auto& n : mSubdevs) {
        if (n.path == e->devnode) {
            *fd = n.fd;
            return 0;
        }
    }
    int f = mIo.open(e->devnode, O_RDWR);
    if (f < 0) return f;
    mSubdevs.push_back({e->devnode, f});
    *fd = f;
    return 0;
}

int Camera::setPadFormat(int fd, uint16_t pad, uint32_t w, uint32_t h, uint32_t code) {
    struct v4l2_subdev_format f;
    std::memset(&f, 0, sizeof(f));
    f.which = V4L2_SUBDEV_FORMAT_ACTIVE;
    f.pad = pad;
    f.format.width = w;
    f.format.height = h;
    f.format.code = code;
    f.format.field = V4L2_FIELD_NONE;
    int r = mIo.ioctl(fd, VIDIOC_SUBDEV_S_FMT, &f);
    if (r < 0) return r;
    // Drivers adjust instead of failing: an answer other than the request
    // means the pipeline cannot run this mode.
    if (f.format.width != w || f.format.height != h || f.format.code != code)
        return -EINVAL;
    return 0;
}

int Camera::setPadSelection(int fd, uint16_t pad, uint32_t target, uint32_t w, uint32_t h) {
    struct v4l2_subdev_selection s;
    std::memset(&s, 0, sizeof(s));
    s.which = V4L2_SUBDEV_FORMAT_ACTIVE;
    s.pad = pad;
    s.target = target;
    s.r.left = 0;
    s.r.top = 0;
    s.r.width = w;
    s.r.height = h;
    int r = mIo.ioctl(fd, VIDIOC_SUBDEV_S_SELECTION, &s);
    if (r < 0) return r;
    if (s.r.width != w || s.r.height != h || s.r.left != 0 || s.r.top != 0) return -EINVAL;
    return 0;
}

int Camera::configure(const Mode& mode) {
    if (!mPrepared) return -EBADF;
    if (findMode(mode.width, mode.height) == nullptr) return -EINVAL;
    return runSteps(mode.sensorWidth, mode.sensorHeight, mode.width, mode.height, mSpec.mbusCode);
}

const StillSize* Camera::findStill(uint32_t width, uint32_t height) const {
    for (const auto& st : mSpec.stills)
        if (st.width == width && st.height == height) return &st;
    return nullptr;
}

int Camera::configureStill(uint32_t width, uint32_t height) {
    if (!mPrepared) return -EBADF;
    if (findStill(width, height) == nullptr) return -EINVAL;
    return runSteps(width, height, width, height, mSpec.stillMbusCode);
}

int Camera::runSteps(uint32_t sensorW, uint32_t sensorH, uint32_t outW, uint32_t outH,
                     uint32_t code) {
    for (const auto& s : mSpec.steps) {
        uint32_t w = s.size == Step::Size::Sensor ? sensorW : outW;
        uint32_t h = s.size == Step::Size::Sensor ? sensorH : outH;
        int fd;
        int r = subdevFd(s.pad, &fd);
        if (r < 0) return r;
        if (s.kind == Step::Kind::Format)
            r = setPadFormat(fd, s.pad.pad, w, h, code);
        else
            r = setPadSelection(fd, s.pad.pad,
                                s.kind == Step::Kind::Compose ? V4L2_SEL_TGT_COMPOSE
                                                              : V4L2_SEL_TGT_CROP,
                                w, h);
        if (r < 0) return r;
    }
    return 0;
}

int Camera::focusFd() {
    if (!mPrepared || mSpec.focus.empty()) return -ENOTSUP;
    int fd;
    int r = subdevFd(PadRef{mSpec.focus, 0}, &fd);
    return r < 0 ? r : fd;
}

bool Camera::hasAutoFocus() {
    if (mAfSupport >= 0) return mAfSupport == 1;
    int fd = focusFd();
    if (fd < 0) {
        mAfSupport = 0;
        return false;
    }
    bool ok = true;
    const uint32_t ids[] = {V4L2_CID_AUTO_FOCUS_START, V4L2_CID_AUTO_FOCUS_STATUS};
    for (uint32_t id : ids) {
        struct v4l2_queryctrl q;
        std::memset(&q, 0, sizeof(q));
        q.id = id;
        if (mIo.ioctl(fd, VIDIOC_QUERYCTRL, &q) < 0 || (q.flags & V4L2_CTRL_FLAG_DISABLED)) {
            ok = false;
            break;
        }
    }
    // A driver without these controls is a fixed focus camera for the HAL.
    mAfSupport = ok ? 1 : 0;
    return ok;
}

int Camera::setButton(uint32_t id) {
    if (!hasAutoFocus()) return -ENOTSUP;
    int fd = focusFd();
    if (fd < 0) return fd;
    struct v4l2_control c;
    std::memset(&c, 0, sizeof(c));
    c.id = id;
    c.value = 1;
    return mIo.ioctl(fd, VIDIOC_S_CTRL, &c);
}

int Camera::startAutoFocus() {
    return setButton(V4L2_CID_AUTO_FOCUS_START);
}

int Camera::cancelAutoFocus() {
    if (!hasAutoFocus()) return -ENOTSUP;
    // STOP is optional in the V4L2 API; without it the driver's scan just ends.
    struct v4l2_queryctrl q;
    std::memset(&q, 0, sizeof(q));
    q.id = V4L2_CID_AUTO_FOCUS_STOP;
    int fd = focusFd();
    if (fd < 0) return fd;
    if (mIo.ioctl(fd, VIDIOC_QUERYCTRL, &q) < 0 || (q.flags & V4L2_CTRL_FLAG_DISABLED)) return 0;
    return setButton(V4L2_CID_AUTO_FOCUS_STOP);
}

FocusState Camera::focusState() {
    if (!hasAutoFocus()) return FocusState::Unsupported;
    int fd = focusFd();
    if (fd < 0) return FocusState::Unsupported;
    struct v4l2_control c;
    std::memset(&c, 0, sizeof(c));
    c.id = V4L2_CID_AUTO_FOCUS_STATUS;
    if (mIo.ioctl(fd, VIDIOC_G_CTRL, &c) < 0) return FocusState::Failed;
    uint32_t v = static_cast<uint32_t>(c.value);
    if (v & V4L2_AUTO_FOCUS_STATUS_BUSY) return FocusState::Busy;
    if (v & V4L2_AUTO_FOCUS_STATUS_FAILED) return FocusState::Failed;
    if (v & V4L2_AUTO_FOCUS_STATUS_REACHED) return FocusState::Reached;
    return FocusState::Idle;
}

}  // namespace theseus::camera
