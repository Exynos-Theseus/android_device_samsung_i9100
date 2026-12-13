// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus: android.control.afState for one camera, driven by the per-request AF mode and
// trigger and by the sensor's V4L2 auto focus status (Camera::startAutoFocus / focusState).
// Follows the camera2 state machine for AF_MODE_OFF and AF_MODE_AUTO (the only modes the HAL
// offers): a locked state changes only on a trigger; a scan that never finishes is ended.

#pragma once

#include <cstdint>

#include "theseus/camera/camera.h"

namespace theseus::camera {

// Values are those of android.control.afMode / afTrigger / afState (camera_metadata_tags.h).
enum class AfMode : uint8_t { Off = 0, Auto = 1 };
enum class AfTrigger : uint8_t { Idle = 0, Start = 1, Cancel = 2 };
enum class AfState : uint8_t {
    Inactive = 0,
    ActiveScan = 3,
    FocusedLocked = 4,
    NotFocusedLocked = 5,
};

class AutoFocus {
  public:
    // A scan that has not reached or failed after scanTimeoutMs is stopped and reported as not
    // focused.  "Reached" read before settleMs, and before the sensor reported busy, is the
    // previous scan's result still in the register and is not trusted.
    static constexpr uint64_t kScanTimeoutMs = 5000;
    static constexpr uint64_t kSettleMs = 300;

    explicit AutoFocus(Camera* camera) : mCamera(camera) {}

    // One capture request: its AF mode and trigger, at time nowMs (monotonic).  Returns the
    // state to report in that request's result.
    AfState update(AfMode mode, AfTrigger trigger, uint64_t nowMs);

    // Stops a running scan (the session is closing or reconfiguring).
    void reset();

    AfState state() const { return mState; }
    bool scanning() const { return mState == AfState::ActiveScan && mDriverScan; }

  private:
    void stopScan();

    Camera* mCamera;
    AfState mState = AfState::Inactive;
    bool mDriverScan = false;   // the sensor's auto focus was started and not stopped
    bool mSawBusy = false;
    uint64_t mStartMs = 0;
};

}  // namespace theseus::camera
