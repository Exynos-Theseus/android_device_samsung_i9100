// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus: Galaxy S II (GT-I9100) vibrator HAL (AIDL android.hardware.vibrator V4).
//
// The kernel's max8997_haptic driver registers the LRA motor as a force-feedback input device
// ("max8997-haptic", FF_RUMBLE, memless: the kernel stops the effect after replay.length).
// on() uploads a rumble effect lasting timeoutMs and plays it; off() stops it.  Only on/off:
// no amplitude control, effects or compositions, so the framework falls back to on/off
// patterns for haptic feedback.  The magnitude is 99 %, the duty cycle the stock driver used
// (37641 of 38022 ns).

#define LOG_TAG "vibrator-i9100"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>

#include <aidl/android/hardware/vibrator/BnVibrator.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

namespace aidl::android::hardware::vibrator {
namespace {

constexpr char kInputDir[] = "/dev/input";
constexpr char kDeviceName[] = "max8997-haptic";
constexpr uint16_t kMagnitude = 0xffff / 100 * 99;

bool hasRumble(int fd) {
    unsigned long bits[(FF_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))] = {};
    if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(bits)), bits) < 0) return false;
    constexpr size_t kBitsPerLong = 8 * sizeof(unsigned long);
    return bits[FF_RUMBLE / kBitsPerLong] & (1UL << (FF_RUMBLE % kBitsPerLong));
}

::android::base::unique_fd openHaptic() {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(kInputDir), closedir);
    if (!dir) return {};
    while (struct dirent* entry = readdir(dir.get())) {
        if (strncmp(entry->d_name, "event", 5) != 0) continue;
        std::string path = std::string(kInputDir) + "/" + entry->d_name;
        ::android::base::unique_fd fd(open(path.c_str(), O_RDWR | O_CLOEXEC));
        if (fd < 0) continue;
        char name[64] = {};
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) continue;
        if (strcmp(name, kDeviceName) == 0 && hasRumble(fd)) {
            LOG(INFO) << "using " << path;
            return fd;
        }
    }
    LOG(ERROR) << "no " << kDeviceName << " input device";
    return {};
}

ndk::ScopedAStatus unsupported() {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

class Vibrator : public BnVibrator {
  public:
    Vibrator() : mFd(openHaptic()) {}

    ndk::ScopedAStatus getCapabilities(int32_t* caps) override {
        *caps = 0;
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus off() override {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mFd < 0 || mEffectId < 0) return ndk::ScopedAStatus::ok();
        if (!play(false)) return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus on(int32_t timeoutMs,
                          const std::shared_ptr<IVibratorCallback>& /* callback */) override {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mFd < 0) return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        if (timeoutMs <= 0) return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        struct ff_effect effect = {};
        effect.type = FF_RUMBLE;
        effect.id = mEffectId;  // -1 uploads a new effect, otherwise updates ours
        effect.u.rumble.strong_magnitude = kMagnitude;
        effect.replay.length = static_cast<uint16_t>(std::min(timeoutMs, 0xffff));
        if (ioctl(mFd, EVIOCSFF, &effect) < 0) {
            PLOG(ERROR) << "EVIOCSFF";
            return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
        }
        mEffectId = effect.id;
        if (!play(true)) return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus perform(Effect, EffectStrength, const std::shared_ptr<IVibratorCallback>&,
                               int32_t*) override {
        return unsupported();
    }
    ndk::ScopedAStatus performVendorEffect(const VendorEffect&,
                                           const std::shared_ptr<IVibratorCallback>&) override {
        return unsupported();
    }
    ndk::ScopedAStatus getSupportedEffects(std::vector<Effect>* effects) override {
        effects->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setAmplitude(float) override { return unsupported(); }
    ndk::ScopedAStatus setExternalControl(bool) override { return unsupported(); }
    ndk::ScopedAStatus getCompositionDelayMax(int32_t*) override { return unsupported(); }
    ndk::ScopedAStatus getCompositionSizeMax(int32_t*) override { return unsupported(); }
    ndk::ScopedAStatus getSupportedPrimitives(std::vector<CompositePrimitive>* p) override {
        p->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getPrimitiveDuration(CompositePrimitive, int32_t*) override {
        return unsupported();
    }
    ndk::ScopedAStatus compose(const std::vector<CompositeEffect>&,
                               const std::shared_ptr<IVibratorCallback>&) override {
        return unsupported();
    }
    ndk::ScopedAStatus getSupportedAlwaysOnEffects(std::vector<Effect>* effects) override {
        effects->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus alwaysOnEnable(int32_t, Effect, EffectStrength) override {
        return unsupported();
    }
    ndk::ScopedAStatus alwaysOnDisable(int32_t) override { return unsupported(); }
    ndk::ScopedAStatus getResonantFrequency(float*) override { return unsupported(); }
    ndk::ScopedAStatus getQFactor(float*) override { return unsupported(); }
    ndk::ScopedAStatus getFrequencyResolution(float*) override { return unsupported(); }
    ndk::ScopedAStatus getFrequencyMinimum(float*) override { return unsupported(); }
    ndk::ScopedAStatus getBandwidthAmplitudeMap(std::vector<float>*) override {
        return unsupported();
    }
    ndk::ScopedAStatus getPwlePrimitiveDurationMax(int32_t*) override { return unsupported(); }
    ndk::ScopedAStatus getPwleCompositionSizeMax(int32_t*) override { return unsupported(); }
    ndk::ScopedAStatus getSupportedBraking(std::vector<Braking>* braking) override {
        braking->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus composePwle(const std::vector<PrimitivePwle>&,
                                   const std::shared_ptr<IVibratorCallback>&) override {
        return unsupported();
    }
    ndk::ScopedAStatus getFrequencyToOutputAccelerationMap(
            std::vector<FrequencyAccelerationMapEntry>*) override {
        return unsupported();
    }
    ndk::ScopedAStatus getPwleV2PrimitiveDurationMaxMillis(int32_t*) override {
        return unsupported();
    }
    ndk::ScopedAStatus getPwleV2PrimitiveDurationMinMillis(int32_t*) override {
        return unsupported();
    }
    ndk::ScopedAStatus getPwleV2CompositionSizeMax(int32_t*) override { return unsupported(); }
    ndk::ScopedAStatus composePwleV2(const CompositePwleV2&,
                                     const std::shared_ptr<IVibratorCallback>&) override {
        return unsupported();
    }

  private:
    bool play(bool start) {
        struct input_event ev = {};
        ev.type = EV_FF;
        ev.code = static_cast<uint16_t>(mEffectId);
        ev.value = start ? 1 : 0;
        if (write(mFd, &ev, sizeof(ev)) != sizeof(ev)) {
            PLOG(ERROR) << "play " << start;
            return false;
        }
        return true;
    }

    std::mutex mMutex;
    ::android::base::unique_fd mFd;
    int16_t mEffectId = -1;
};

}  // namespace
}  // namespace aidl::android::hardware::vibrator

int main() {
    using aidl::android::hardware::vibrator::Vibrator;
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    auto vibrator = ndk::SharedRefBase::make<Vibrator>();
    const std::string instance = std::string(Vibrator::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(vibrator->asBinder().get(), instance.c_str()), STATUS_OK);
    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // not reached
}
