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

#define LOG_TAG "sensors-i9100"

#include "sensors-impl/Sensor.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <android-base/file.h>
#include <android-base/strings.h>

#include <log/log.h>
#include "utils/SystemClock.h"

#include <cmath>
#include <sched.h>

using ::ndk::ScopedAStatus;

namespace aidl {
namespace android {
namespace hardware {
namespace sensors {

static constexpr int32_t kDefaultMaxDelayUs = 10 * 1000 * 1000;

Sensor::Sensor(ISensorsEventCallback* callback)
    : mIsEnabled(false),
      mSamplingPeriodNs(0),
      mLastSampleTimeNs(0),
      mCallback(callback),
      mMode(OperationMode::NORMAL) {
    mRunThread = std::thread(startThread, this);
}

Sensor::~Sensor() {
    std::unique_lock<std::mutex> lock(mRunMutex);
    mStopThread = true;
    mIsEnabled = false;
    mWaitCV.notify_all();
    lock.release();
    mRunThread.join();
}

const SensorInfo& Sensor::getSensorInfo() const {
    return mSensorInfo;
}

void Sensor::batch(int64_t samplingPeriodNs) {
    if (samplingPeriodNs < mSensorInfo.minDelayUs * 1000LL) {
        samplingPeriodNs = mSensorInfo.minDelayUs * 1000LL;
    } else if (samplingPeriodNs > mSensorInfo.maxDelayUs * 1000LL) {
        samplingPeriodNs = mSensorInfo.maxDelayUs * 1000LL;
    }

    if (mSamplingPeriodNs != samplingPeriodNs) {
        mSamplingPeriodNs = samplingPeriodNs;
        // Wake up the 'run' thread to check if a new event should be generated now
        mWaitCV.notify_all();
    }
}

void Sensor::activate(bool enable) {
    if (mIsEnabled != enable) {
        std::unique_lock<std::mutex> lock(mRunMutex);
        mIsEnabled = enable;
        mWaitCV.notify_all();
    }
}

ScopedAStatus Sensor::flush() {
    // Only generate a flush complete event if the sensor is enabled and if the sensor is not a
    // one-shot sensor.
    if (!mIsEnabled ||
        (mSensorInfo.flags & static_cast<uint32_t>(SensorInfo::SENSOR_FLAG_BITS_ONE_SHOT_MODE))) {
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int32_t>(BnSensors::ERROR_BAD_VALUE));
    }

    // Note: If a sensor supports batching, write all of the currently batched events for the sensor
    // to the Event FMQ prior to writing the flush complete event.
    Event ev;
    ev.sensorHandle = mSensorInfo.sensorHandle;
    ev.sensorType = SensorType::META_DATA;
    EventPayload::MetaData meta = {
            .what = MetaDataEventType::META_DATA_FLUSH_COMPLETE,
    };
    ev.payload.set<EventPayload::Tag::meta>(meta);
    std::vector<Event> evs{ev};
    mCallback->postEvents(evs, isWakeUpSensor());

    return ScopedAStatus::ok();
}

void Sensor::startThread(Sensor* sensor) {
    sensor->run();
}

void Sensor::run() {
    std::unique_lock<std::mutex> runLock(mRunMutex);
    constexpr int64_t kNanosecondsInSeconds = 1000 * 1000 * 1000;

    struct sched_param params;
    // Set the thread to the lowest real-time priority.
    params.sched_priority = 1;
    if (sched_setscheduler(/*pid=*/0, SCHED_FIFO, &params)) {
        ALOGE("Unable to set SCHED_FIFO: error %s", strerror(errno));
    }
    while (!mStopThread) {
        if (!mIsEnabled || mMode == OperationMode::DATA_INJECTION) {
            mWaitCV.wait(runLock, [&] {
                return ((mIsEnabled && mMode == OperationMode::NORMAL) || mStopThread);
            });
        } else {
            timespec curTime;
            clock_gettime(CLOCK_BOOTTIME, &curTime);
            int64_t now = (curTime.tv_sec * kNanosecondsInSeconds) + curTime.tv_nsec;
            int64_t nextSampleTime = mLastSampleTimeNs + mSamplingPeriodNs;

            if (now >= nextSampleTime) {
                mLastSampleTimeNs = now;
                nextSampleTime = mLastSampleTimeNs + mSamplingPeriodNs;
                mCallback->postEvents(readEvents(), isWakeUpSensor());
            }

            mWaitCV.wait_for(runLock, std::chrono::nanoseconds(nextSampleTime - now));
        }
    }
}

bool Sensor::isWakeUpSensor() {
    return mSensorInfo.flags & static_cast<uint32_t>(SensorInfo::SENSOR_FLAG_BITS_WAKE_UP);
}

std::vector<Event> Sensor::readEvents() {
    std::vector<Event> events;
    Event event;
    event.sensorHandle = mSensorInfo.sensorHandle;
    event.sensorType = mSensorInfo.type;
    event.timestamp = ::android::elapsedRealtimeNano();
    memset(&event.payload, 0, sizeof(event.payload));
    readEventPayload(event.payload);
    events.push_back(event);
    return events;
}

void Sensor::setOperationMode(OperationMode mode) {
    if (mMode != mode) {
        std::unique_lock<std::mutex> lock(mRunMutex);
        mMode = mode;
        mWaitCV.notify_all();
    }
}

bool Sensor::supportsDataInjection() const {
    return mSensorInfo.flags & static_cast<uint32_t>(SensorInfo::SENSOR_FLAG_BITS_DATA_INJECTION);
}

ScopedAStatus Sensor::injectEvent(const Event& event) {
    if (event.sensorType == SensorType::ADDITIONAL_INFO) {
        return ScopedAStatus::ok();
        // When in OperationMode::NORMAL, SensorType::ADDITIONAL_INFO is used to push operation
        // environment data into the device.
    }

    if (!supportsDataInjection()) {
        return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    if (mMode == OperationMode::DATA_INJECTION) {
        mCallback->postEvents(std::vector<Event>{event}, isWakeUpSensor());
        return ScopedAStatus::ok();
    }

    return ScopedAStatus::fromServiceSpecificError(
            static_cast<int32_t>(BnSensors::ERROR_BAD_VALUE));
}

OnChangeSensor::OnChangeSensor(ISensorsEventCallback* callback)
    : Sensor(callback), mPreviousEventSet(false) {}

void OnChangeSensor::activate(bool enable) {
    Sensor::activate(enable);
    if (!enable) {
        mPreviousEventSet = false;
    }
}

std::vector<Event> OnChangeSensor::readEvents() {
    std::vector<Event> events = Sensor::readEvents();
    std::vector<Event> outputEvents;

    for (auto iter = events.begin(); iter != events.end(); ++iter) {
        Event ev = *iter;
        if (!mPreviousEventSet ||
            memcmp(&mPreviousEvent.payload, &ev.payload, sizeof(ev.payload)) != 0) {
            outputEvents.push_back(ev);
            mPreviousEvent = ev;
            mPreviousEventSet = true;
        }
    }
    return outputEvents;
}

// ---------------------------------------------------------------- Exynos Theseus: IIO sensors

namespace {

bool readFile(const std::string& path, std::string* out) {
    if (!::android::base::ReadFileToString(path, out)) return false;
    *out = ::android::base::Trim(*out);
    return !out->empty();
}

bool readFloat(const std::string& path, float* out) {
    std::string s;
    if (!readFile(path, &s)) return false;
    char* end = nullptr;
    errno = 0;
    float v = strtof(s.c_str(), &end);
    if (end == s.c_str() || errno != 0) return false;
    *out = v;
    return true;
}

// "0, -1, 0; 1, 0, 0; 0, 0, 1": rows of the matrix that maps the sensor frame to the device
// frame (Documentation/ABI/testing/sysfs-bus-iio, mount_matrix).  The device frame of a phone
// (x right, y up, z out of the screen) is the Android sensor frame.
bool readMountMatrix(const std::string& path, float* m) {
    std::string s;
    if (!readFile(path, &s)) return false;
    std::replace(s.begin(), s.end(), ';', ',');
    std::vector<std::string> parts = ::android::base::Split(s, ",");
    if (parts.size() != 9) return false;
    for (size_t i = 0; i < 9; i++) {
        m[i] = strtof(::android::base::Trim(parts[i]).c_str(), nullptr);
    }
    return true;
}

// scan_elements/in_accel_x_type, e.g. "le:s12/16>>4": 12 significant bits, signed
int readRealBits(const std::string& path) {
    std::string s;
    if (!readFile(path, &s)) return 0;
    size_t colon = s.find(':');
    if (colon == std::string::npos || colon + 2 >= s.size()) return 0;
    return atoi(s.c_str() + colon + 2);
}

// The st_sensors drivers power the chip up for each sysfs read and wait for one output data
// period, so a slow rate makes every read slow (2.5 s per axis at the LIS3DH's default 1 Hz).
// Pick the fastest rate up to 400 Hz.  ueventd.i9100.rc lets the system user write the file.
void setSamplingFrequency(const std::string& dir) {
    std::string avail;
    if (!readFile(dir + "/sampling_frequency_available", &avail)) return;
    float best = 0;
    for (const auto& token : ::android::base::Split(avail, " ")) {
        float f = strtof(token.c_str(), nullptr);
        if (f > best && f <= 400.0f) best = f;
    }
    if (best <= 0) return;
    std::string value = std::to_string(static_cast<int>(best));
    if (!::android::base::WriteStringToFile(value, dir + "/sampling_frequency")) {
        ALOGW("cannot set %s/sampling_frequency to %s: %s", dir.c_str(), value.c_str(),
              strerror(errno));
    }
}

}  // namespace

const std::vector<IioKind>& IioSensor::kinds() {
    static const std::vector<IioKind> kKinds = {
            {"accel", SensorType::ACCELEROMETER, "Accelerometer", 1.0f, 19.6133f, 20 * 1000,
             0.25f},
            {"anglvel", SensorType::GYROSCOPE, "Gyroscope", 1.0f, 34.9066f, 20 * 1000, 6.1f},
            {"magn", SensorType::MAGNETIC_FIELD, "Magnetometer", 100.0f, 1200.0f, 50 * 1000,
             0.35f},
    };
    return kKinds;
}

IioSensor::IioSensor(int32_t sensorHandle, ISensorsEventCallback* callback,
                     const std::string& dir, const std::string& iioName, const IioKind& kind)
    : Sensor(callback), mDir(dir), mChannel(kind.channel), mUnit(kind.unit), mLast{} {
    static const char kAxes[3] = {'x', 'y', 'z'};
    const std::string prefix = mDir + "/in_" + mChannel;
    for (int i = 0; i < 3; i++) {
        if (!readFloat(prefix + "_" + kAxes[i] + "_scale", &mScale[i]) &&
            !readFloat(prefix + "_scale", &mScale[i])) {
            ALOGW("%s: no scale for axis %c, using 1", mDir.c_str(), kAxes[i]);
            mScale[i] = 1.0f;
        }
    }
    if (!readMountMatrix(mDir + "/mount_matrix", mMatrix) &&
        !readMountMatrix(mDir + "/in_mount_matrix", mMatrix) &&
        !readMountMatrix(prefix + "_mount_matrix", mMatrix)) {
        static const float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        std::copy(kIdentity, kIdentity + 9, mMatrix);
    }
    setSamplingFrequency(mDir);

    float maxRange = kind.defaultMaxRange;
    int bits = readRealBits(mDir + "/scan_elements/in_" + mChannel + "_x_type");
    if (bits > 1 && bits <= 32) maxRange = mScale[0] * mUnit * static_cast<float>(1LL << (bits - 1));

    mSensorInfo.sensorHandle = sensorHandle;
    mSensorInfo.name = iioName + " " + kind.typeName;
    mSensorInfo.vendor = "Exynos Theseus (Linux IIO)";
    mSensorInfo.version = 1;
    mSensorInfo.type = kind.type;
    mSensorInfo.typeAsString = "";
    mSensorInfo.maxRange = maxRange;
    mSensorInfo.resolution = mScale[0] * mUnit;
    mSensorInfo.power = kind.powerMa;
    mSensorInfo.minDelayUs = kind.minDelayUs;
    mSensorInfo.maxDelayUs = kDefaultMaxDelayUs;
    mSensorInfo.fifoReservedEventCount = 0;
    mSensorInfo.fifoMaxEventCount = 0;
    mSensorInfo.requiredPermission = "";
    mSensorInfo.flags = 0;
    ALOGI("%s: %s, scale %g %g %g, max range %g", mDir.c_str(), mSensorInfo.name.c_str(),
          mScale[0], mScale[1], mScale[2], maxRange);
}

void IioSensor::readEventPayload(EventPayload& payload) {
    static const char kAxes[3] = {'x', 'y', 'z'};
    float v[3];
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
        float raw;
        ok = readFloat(mDir + "/in_" + mChannel + "_" + kAxes[i] + "_raw", &raw);
        v[i] = raw * mScale[i];
    }
    if (ok) {
        mLast.x = (mMatrix[0] * v[0] + mMatrix[1] * v[1] + mMatrix[2] * v[2]) * mUnit;
        mLast.y = (mMatrix[3] * v[0] + mMatrix[4] * v[1] + mMatrix[5] * v[2]) * mUnit;
        mLast.z = (mMatrix[6] * v[0] + mMatrix[7] * v[1] + mMatrix[8] * v[2]) * mUnit;
        // The magnetometer is not calibrated (no hard/soft iron correction)
        mLast.status = mSensorInfo.type == SensorType::MAGNETIC_FIELD
                               ? SensorStatus::ACCURACY_MEDIUM
                               : SensorStatus::ACCURACY_HIGH;
    } else {
        mLast.status = SensorStatus::UNRELIABLE;
    }
    payload.set<EventPayload::Tag::vec3>(mLast);
}

}  // namespace sensors
}  // namespace hardware
}  // namespace android
}  // namespace aidl
