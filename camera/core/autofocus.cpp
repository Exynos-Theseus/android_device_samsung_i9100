// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/autofocus.h"

namespace theseus::camera {

void AutoFocus::stopScan() {
    if (mDriverScan && mCamera != nullptr) mCamera->cancelAutoFocus();
    mDriverScan = false;
}

void AutoFocus::reset() {
    stopScan();
    mState = AfState::Inactive;
}

AfState AutoFocus::update(AfMode mode, AfTrigger trigger, uint64_t nowMs) {
    if (mCamera == nullptr || !mCamera->hasAutoFocus()) {
        // Fixed focus.  Only AF_MODE_OFF is offered; a request for AUTO anyway gets the AOSP
        // external HAL behaviour, so an application waiting for a lock does not wait forever.
        if (mode != AfMode::Auto) {
            mState = AfState::Inactive;
        } else if (trigger == AfTrigger::Start) {
            mState = AfState::FocusedLocked;
        } else if (trigger == AfTrigger::Cancel) {
            mState = AfState::Inactive;
        }
        return mState;
    }

    if (mode != AfMode::Auto) {
        // AF_MODE_OFF: always INACTIVE; a scan still running from AUTO is stopped.
        reset();
        return mState;
    }

    if (trigger == AfTrigger::Cancel) {
        reset();
    } else if (trigger == AfTrigger::Start) {
        stopScan();   // a new trigger restarts a scan that is still running
        if (mCamera->startAutoFocus() == 0) {
            mState = AfState::ActiveScan;
            mDriverScan = true;
            mSawBusy = false;
            mStartMs = nowMs;
        } else {
            mState = AfState::NotFocusedLocked;
        }
    }

    if (mState != AfState::ActiveScan || !mDriverScan) return mState;

    const uint64_t elapsed = nowMs >= mStartMs ? nowMs - mStartMs : 0;
    const bool settled = mSawBusy || elapsed >= kSettleMs;
    switch (mCamera->focusState()) {
        case FocusState::Busy:
            mSawBusy = true;
            break;
        case FocusState::Reached:
            if (settled) {
                mState = AfState::FocusedLocked;
                mDriverScan = false;   // finished: the lens stays where it focused
                return mState;
            }
            break;
        case FocusState::Failed:
            if (settled) {
                mState = AfState::NotFocusedLocked;
                mDriverScan = false;
                return mState;
            }
            break;
        case FocusState::Idle:
            break;
        case FocusState::Unsupported:
            stopScan();
            mState = AfState::NotFocusedLocked;
            return mState;
    }
    if (elapsed >= kScanTimeoutMs) {
        stopScan();
        mState = AfState::NotFocusedLocked;
    }
    return mState;
}

}  // namespace theseus::camera
