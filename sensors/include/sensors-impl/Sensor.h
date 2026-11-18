// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2021 The Android Open Source Project
 * Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
 *
 * Exynos Theseus: GT-I9100 sensors HAL, based on the AOSP example HAL
 * (hardware/interfaces/sensors/aidl/default, android-17.0.0_r1); the example
 * sensors are replaced by sensors read from Linux IIO devices.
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
 */

#include <string>
#include <thread>
#include <vector>

#include <aidl/android/hardware/sensors/BnSensors.h>

namespace aidl {
namespace android {
namespace hardware {
namespace sensors {

class ISensorsEventCallback {
  public:
    using Event = ::aidl::android::hardware::sensors::Event;

    virtual ~ISensorsEventCallback(){};
    virtual void postEvents(const std::vector<Event>& events, bool wakeup) = 0;
};

class Sensor {
  public:
    using OperationMode = ::aidl::android::hardware::sensors::ISensors::OperationMode;
    using Event = ::aidl::android::hardware::sensors::Event;
    using EventPayload = ::aidl::android::hardware::sensors::Event::EventPayload;
    using SensorInfo = ::aidl::android::hardware::sensors::SensorInfo;
    using SensorType = ::aidl::android::hardware::sensors::SensorType;
    using MetaDataEventType =
            ::aidl::android::hardware::sensors::Event::EventPayload::MetaData::MetaDataEventType;

    Sensor(ISensorsEventCallback* callback);
    virtual ~Sensor();

    const SensorInfo& getSensorInfo() const;
    void batch(int64_t samplingPeriodNs);
    virtual void activate(bool enable);
    ndk::ScopedAStatus flush();

    void setOperationMode(OperationMode mode);
    bool supportsDataInjection() const;
    ndk::ScopedAStatus injectEvent(const Event& event);

  protected:
    void run();
    virtual std::vector<Event> readEvents();
    virtual void readEventPayload(EventPayload&) = 0;
    static void startThread(Sensor* sensor);

    bool isWakeUpSensor();

    bool mIsEnabled;
    int64_t mSamplingPeriodNs;
    int64_t mLastSampleTimeNs;
    SensorInfo mSensorInfo;

    std::atomic_bool mStopThread;
    std::condition_variable mWaitCV;
    std::mutex mRunMutex;
    std::thread mRunThread;

    ISensorsEventCallback* mCallback;

    OperationMode mMode;
};

class OnChangeSensor : public Sensor {
  public:
    OnChangeSensor(ISensorsEventCallback* callback);

    virtual void activate(bool enable) override;

  protected:
    virtual std::vector<Event> readEvents() override;

  protected:
    Event mPreviousEvent;
    bool mPreviousEventSet;
};

// Exynos Theseus: a sensor read from the sysfs files of a Linux IIO device.  Polled: on the
// GT-I9100 the sensors have no interrupt lines in the device tree, so there is no IIO trigger.
// The value is raw * scale per axis, rotated by the device tree mount matrix and converted to
// the Android unit.
struct IioKind {
    const char* channel;    // IIO channel type: "accel", "magn", "anglvel"
    SensorType type;
    const char* typeName;   // appended to the IIO device name for SensorInfo.name
    float unit;             // IIO unit -> Android unit (Gauss -> uT for the magnetometer)
    float defaultMaxRange;  // used when the channel's bit width is not readable
    int32_t minDelayUs;
    float powerMa;
};

class IioSensor : public Sensor {
  public:
    static const std::vector<IioKind>& kinds();

    IioSensor(int32_t sensorHandle, ISensorsEventCallback* callback, const std::string& dir,
              const std::string& iioName, const IioKind& kind);

  protected:
    virtual void readEventPayload(EventPayload& payload) override;

  private:
    std::string mDir;
    std::string mChannel;
    float mUnit;
    float mScale[3];
    float mMatrix[9];
    EventPayload::Vec3 mLast;
};

}  // namespace sensors
}  // namespace hardware
}  // namespace android
}  // namespace aidl
