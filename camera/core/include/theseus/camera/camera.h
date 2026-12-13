// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: one built-in camera.  prepare() finds the media
// device and routes the pipeline; configure() programs the pad formats for a
// mode (the Exynos 4 media device runs in "sub-dev" mode, so nothing
// propagates by itself: setting only the sensor leaves the FIMC sink at its
// old size and VIDIOC_STREAMON fails with EPIPE).  Auto focus uses the
// standard V4L2 controls on the focus entity when the driver has them.

#pragma once

#include <memory>
#include <string>

#include "theseus/camera/config.h"
#include "theseus/camera/io.h"
#include "theseus/camera/media.h"

namespace theseus::camera {

enum class FocusState { Unsupported, Idle, Busy, Reached, Failed };

class Camera {
  public:
    Camera(Io& io, const CameraSpec& spec, std::string devDir = "/dev");
    ~Camera();
    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;

    // Opens the media device, finds every entity the spec names and enables
    // the links.  0 or -errno (-ENOENT: an entity is missing).
    int prepare();
    // The checks of prepare() without changing anything (no link is touched):
    // 0 if the camera is usable now.  The media device is closed again.
    int probe();
    void release();
    bool prepared() const { return mPrepared; }

    const CameraSpec& spec() const { return mSpec; }
    // The capture node (/dev/videoN) of spec().video; "" before prepare().
    const std::string& videoPath() const { return mVideoPath; }

    // The mode whose output is exactly width x height, or nullptr.
    const Mode* findMode(uint32_t width, uint32_t height) const;
    // Runs the steps for the mode.  0 or -errno.
    int configure(const Mode& mode);
    // The still size width x height of the spec, or nullptr.
    const StillSize* findStill(uint32_t width, uint32_t height) const;
    // Runs the steps for a still capture: every pad gets width x height in the still media bus
    // code (the sensor switches to its capture mode).  0 or -errno (-EINVAL: not a still size).
    int configureStill(uint32_t width, uint32_t height);

    bool hasAutoFocus();
    int startAutoFocus();
    int cancelAutoFocus();
    FocusState focusState();

  private:
    int check();
    int subdevFd(const PadRef& pad, int* fd);
    int runSteps(uint32_t sensorW, uint32_t sensorH, uint32_t outW, uint32_t outH, uint32_t code);
    int setPadFormat(int fd, uint16_t pad, uint32_t w, uint32_t h, uint32_t code);
    int setPadSelection(int fd, uint16_t pad, uint32_t target, uint32_t w, uint32_t h);
    int focusFd();
    int setButton(uint32_t id);
    void closeSubdevs();

    Io& mIo;
    CameraSpec mSpec;
    std::string mDevDir;
    MediaDevice mMedia;
    bool mPrepared = false;
    std::string mVideoPath;
    struct OpenNode {
        std::string path;
        int fd;
    };
    std::vector<OpenNode> mSubdevs;
    int mAfSupport = -1;    // -1 unknown, 0 no, 1 yes
};

}  // namespace theseus::camera
