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

#ifndef HARDWARE_INTERFACES_CAMERA_PROVIDER_DEFAULT_EXTERNALCAMERAPROVIDER_H_
#define HARDWARE_INTERFACES_CAMERA_PROVIDER_DEFAULT_EXTERNALCAMERAPROVIDER_H_

#include <ExternalCameraUtils.h>
#include <SimpleThread.h>
#include <aidl/android/hardware/camera/common/CameraDeviceStatus.h>
#include <aidl/android/hardware/camera/common/VendorTagSection.h>
#include <aidl/android/hardware/camera/device/ICameraDevice.h>
#include <aidl/android/hardware/camera/provider/BnCameraProvider.h>
#include <aidl/android/hardware/camera/provider/CameraIdAndStreamCombination.h>
#include <aidl/android/hardware/camera/provider/ConcurrentCameraIdCombination.h>
#include <aidl/android/hardware/camera/provider/ICameraProviderCallback.h>
#include <theseus/camera/config.h>
#include <utils/Mutex.h>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace android {
namespace hardware {
namespace camera {
namespace provider {
namespace implementation {

using ::aidl::android::hardware::camera::common::CameraDeviceStatus;
using ::aidl::android::hardware::camera::common::VendorTagSection;
using ::aidl::android::hardware::camera::device::ICameraDevice;
using ::aidl::android::hardware::camera::provider::BnCameraProvider;
using ::aidl::android::hardware::camera::provider::CameraIdAndStreamCombination;
using ::aidl::android::hardware::camera::provider::ConcurrentCameraIdCombination;
using ::aidl::android::hardware::camera::provider::ICameraProviderCallback;
using ::android::hardware::camera::common::helper::SimpleThread;
using ::android::hardware::camera::external::common::ExternalCameraConfig;

// The provider of the built-in cameras ("internal/0").  The cameras come from
// /vendor/etc/theseus_camera.conf; a camera is reported when its media entities exist (the sensor
// modules may load after the HAL starts).
class ExternalCameraProvider : public BnCameraProvider {
  public:
    ExternalCameraProvider();
    ~ExternalCameraProvider() override;
    ndk::ScopedAStatus setCallback(
            const std::shared_ptr<ICameraProviderCallback>& in_callback) override;
    ndk::ScopedAStatus getVendorTags(std::vector<VendorTagSection>* _aidl_return) override;
    ndk::ScopedAStatus getCameraIdList(std::vector<std::string>* _aidl_return) override;
    ndk::ScopedAStatus getCameraDeviceInterface(
            const std::string& in_cameraDeviceName,
            std::shared_ptr<ICameraDevice>* _aidl_return) override;
    ndk::ScopedAStatus notifyDeviceStateChange(int64_t in_deviceState) override;
    ndk::ScopedAStatus getConcurrentCameraIds(
            std::vector<ConcurrentCameraIdCombination>* _aidl_return) override;
    ndk::ScopedAStatus isConcurrentStreamCombinationSupported(
            const std::vector<CameraIdAndStreamCombination>& in_configs,
            bool* _aidl_return) override;

    static constexpr char kProviderType[] = "internal";
    static constexpr char kConfigPath[] = "/vendor/etc/theseus_camera.conf";
    static constexpr char kHalConfigPath[] = "/vendor/etc/theseus_camera_hal.xml";

  private:
    struct Entry {
        ::theseus::camera::CameraSpec spec;
        ExternalCameraConfig cfg;  // the AOSP settings with this camera's orientation
        std::string deviceName;    // device@<version>/internal/<id>
        bool present = false;
    };

    // Probes the cameras not present yet (read-only) and marks the ones found.  Returns the
    // device names that became present.  mLock held.
    std::vector<std::string> probeMissingLocked();
    // The entry of camera <id>, or null.  mLock held.
    const Entry* findLocked(int id) const;
    // Re-probes missing cameras every few seconds until all are present; new ones are reported
    // through the callback (only after getCameraIdList, so no camera is reported twice).
    void probeLoop();

    Mutex mLock;
    std::shared_ptr<ICameraProviderCallback> mCallback = nullptr;
    std::vector<Entry> mCameras;  // never resized after the constructor
    ::theseus::camera::Config mConfig;   // as read in the constructor (conflicts, costs)
    bool mListed = false;         // getCameraIdList has answered

    std::mutex mThreadLock;
    std::condition_variable mThreadCv;
    bool mExit = false;
    std::thread mProbeThread;
};

}  // namespace implementation
}  // namespace provider
}  // namespace camera
}  // namespace hardware
}  // namespace android

#endif  // HARDWARE_INTERFACES_CAMERA_PROVIDER_DEFAULT_EXTERNALCAMERAPROVIDER_H_
