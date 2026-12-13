/*
 * Copyright (C) 2022 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
 *
 * Exynos Theseus: changed for the GT-I9100 built-in cameras, which the
 * camera core (camera/core) drives.
 */

#define LOG_TAG "TheseusCamPrvdr"
// #define LOG_NDEBUG 0

#include "ExternalCameraProvider.h"

#include <ExternalCameraDevice.h>
#include <aidl/android/hardware/camera/common/Status.h>
#include <android-base/file.h>
#include <convert.h>
#include <log/log.h>
#include <theseus/camera/camera.h>
#include <algorithm>
#include <cstdlib>
#include <regex>

namespace android {
namespace hardware {
namespace camera {
namespace provider {
namespace implementation {

using ::aidl::android::hardware::camera::common::Status;
using ::android::hardware::camera::device::implementation::ExternalCameraDevice;
using ::android::hardware::camera::device::implementation::fromStatus;
using ::android::hardware::camera::external::common::ExternalCameraConfig;

namespace {
// "device@<version>/internal/<id>"
const std::regex kDeviceNameRE("device@([0-9]+\\.[0-9]+)/internal/([0-9]+)");
constexpr auto kProbeInterval = std::chrono::seconds(2);
}  // namespace

ExternalCameraProvider::ExternalCameraProvider() {
    std::string text;
    ::theseus::camera::Config config;
    std::string error;
    if (!android::base::ReadFileToString(kConfigPath, &text)) {
        ALOGE("%s: cannot read %s", __FUNCTION__, kConfigPath);
    } else if (!::theseus::camera::parseConfig(text, &config, &error)) {
        ALOGE("%s: %s: %s", __FUNCTION__, kConfigPath, error.c_str());
    }
    mConfig = config;
    const ExternalCameraConfig base = ExternalCameraConfig::loadFromCfg(kHalConfigPath);
    for (const auto& spec : config.cameras) {
        Entry e{spec, base, ExternalCameraDevice::deviceNameFor(spec.id)};
        e.cfg.orientation = spec.orientation;
        mCameras.push_back(e);
    }
    ALOGI("%s: %zu camera(s) configured", __FUNCTION__, mCameras.size());
    mProbeThread = std::thread([this] { probeLoop(); });
}

ExternalCameraProvider::~ExternalCameraProvider() {
    {
        std::lock_guard<std::mutex> lk(mThreadLock);
        mExit = true;
    }
    mThreadCv.notify_all();
    if (mProbeThread.joinable()) mProbeThread.join();
}

std::vector<std::string> ExternalCameraProvider::probeMissingLocked() {
    std::vector<std::string> found;
    for (auto& e : mCameras) {
        if (e.present) continue;
        ::theseus::camera::Camera camera(::theseus::camera::systemIo(), e.spec);
        int r = camera.probe();
        if (r == 0) {
            e.present = true;
            found.push_back(e.deviceName);
            ALOGI("%s: camera %d present", __FUNCTION__, e.spec.id);
        } else {
            ALOGV("%s: camera %d not present yet: %s", __FUNCTION__, e.spec.id, strerror(-r));
        }
    }
    return found;
}

void ExternalCameraProvider::probeLoop() {
    std::unique_lock<std::mutex> lk(mThreadLock);
    while (!mExit) {
        mThreadCv.wait_for(lk, kProbeInterval, [this] { return mExit; });
        if (mExit) break;
        std::shared_ptr<ICameraProviderCallback> cb;
        std::vector<std::string> found;
        bool all = true;
        {
            Mutex::Autolock _l(mLock);
            if (!mListed) continue;  // getCameraIdList will report whatever is present
            found = probeMissingLocked();
            for (const auto& e : mCameras) all = all && e.present;
            cb = mCallback;
        }
        if (cb != nullptr) {
            for (const auto& name : found) {
                cb->cameraDeviceStatusChange(name, CameraDeviceStatus::PRESENT);
            }
        }
        if (all) break;  // built-in cameras do not go away
    }
}

ndk::ScopedAStatus ExternalCameraProvider::setCallback(
        const std::shared_ptr<ICameraProviderCallback>& in_callback) {
    if (in_callback == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    // No replay of the present cameras: cameraserver takes them from getCameraIdList, and a
    // camera reported both ways is rejected as a duplicate.
    Mutex::Autolock _l(mLock);
    mCallback = in_callback;
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus ExternalCameraProvider::getVendorTags(
        std::vector<VendorTagSection>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    *_aidl_return = {};
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus ExternalCameraProvider::getCameraIdList(std::vector<std::string>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    Mutex::Autolock _l(mLock);
    probeMissingLocked();
    _aidl_return->clear();
    for (const auto& e : mCameras) {
        if (e.present) _aidl_return->push_back(e.deviceName);
    }
    mListed = true;
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus ExternalCameraProvider::getCameraDeviceInterface(
        const std::string& in_cameraDeviceName, std::shared_ptr<ICameraDevice>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    *_aidl_return = nullptr;
    std::smatch sm;
    if (!std::regex_match(in_cameraDeviceName, sm, kDeviceNameRE) ||
        sm[1] != ExternalCameraDevice::kDeviceVersion) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    const Entry* entry = nullptr;
    {
        Mutex::Autolock _l(mLock);
        for (const auto& e : mCameras) {
            if (e.deviceName == in_cameraDeviceName && e.present) entry = &e;
        }
    }
    if (entry == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }

    // mCameras is not resized after the constructor, so entry stays valid (the device keeps a
    // reference to entry->cfg).
    std::shared_ptr<ExternalCameraDevice> deviceImpl =
            ndk::SharedRefBase::make<ExternalCameraDevice>(entry->spec, entry->cfg);
    if (deviceImpl == nullptr || deviceImpl->isInitFailed()) {
        ALOGE("%s: camera device %s init failed!", __FUNCTION__, in_cameraDeviceName.c_str());
        return fromStatus(Status::INTERNAL_ERROR);
    }
    *_aidl_return = deviceImpl;
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus ExternalCameraProvider::notifyDeviceStateChange(int64_t) {
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus ExternalCameraProvider::getConcurrentCameraIds(
        std::vector<ConcurrentCameraIdCombination>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    // The sets of present cameras that do not conflict (theseus_camera.conf "conflict").
    _aidl_return->clear();
    Mutex::Autolock _l(mLock);
    for (const auto& ids : ::theseus::camera::concurrentCombinations(mConfig)) {
        ConcurrentCameraIdCombination combo;
        bool present = true;
        for (int id : ids) {
            const Entry* e = findLocked(id);
            present = present && e != nullptr && e->present;
            combo.combination.push_back(std::to_string(id));
        }
        if (present) _aidl_return->push_back(combo);
    }
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus ExternalCameraProvider::isConcurrentStreamCombinationSupported(
        const std::vector<CameraIdAndStreamCombination>& in_configs, bool* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    *_aidl_return = false;
    // Supported when the cameras form (a subset of) a concurrent combination and each camera
    // supports its own streams.
    std::vector<int> ids;
    for (const auto& c : in_configs) {
        char* end = nullptr;
        long id = std::strtol(c.cameraId.c_str(), &end, 10);
        if (c.cameraId.empty() || end == nullptr || *end != '\0' || id < 0 || id > 99) {
            return fromStatus(Status::OK);
        }
        for (int x : ids)
            if (x == id) return fromStatus(Status::OK);
        ids.push_back(static_cast<int>(id));
    }
    if (ids.size() < 2) return fromStatus(Status::OK);
    bool inCombination = false;
    for (const auto& combo : ::theseus::camera::concurrentCombinations(mConfig)) {
        bool all = true;
        for (int id : ids) all = all && std::find(combo.begin(), combo.end(), id) != combo.end();
        inCombination = inCombination || all;
    }
    if (!inCombination) return fromStatus(Status::OK);
    for (const auto& c : in_configs) {
        std::shared_ptr<ExternalCameraDevice> device;
        {
            Mutex::Autolock _l(mLock);
            const Entry* e = findLocked(std::stoi(c.cameraId));
            if (e == nullptr || !e->present) return fromStatus(Status::OK);
            device = ndk::SharedRefBase::make<ExternalCameraDevice>(e->spec, e->cfg);
        }
        bool supported = false;
        if (!device->isStreamCombinationSupported(c.streamConfiguration, &supported).isOk() ||
            !supported) {
            return fromStatus(Status::OK);
        }
    }
    *_aidl_return = true;
    return fromStatus(Status::OK);
}

const ExternalCameraProvider::Entry* ExternalCameraProvider::findLocked(int id) const {
    for (const auto& e : mCameras)
        if (e.spec.id == id) return &e;
    return nullptr;
}

}  // namespace implementation
}  // namespace provider
}  // namespace camera
}  // namespace hardware
}  // namespace android
