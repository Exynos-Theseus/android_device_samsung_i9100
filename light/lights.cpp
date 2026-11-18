// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus: Galaxy S II (GT-I9100) lights HAL (AIDL android.hardware.light V2).
//
//   BACKLIGHT  the LD9040 AMOLED panel's backlight device (the panel driver registers it;
//              the first entry in /sys/class/backlight, 0..max_brightness)
//   BUTTONS    the Menu/Back touch key LEDs (tm2-touchkey, on/off only)
//
// Without a lights HAL nothing ever turned the touch key LEDs off: the driver switches them on
// at probe (tm2-touchkey.c: brightness = LED_ON) and Android did not know they exist.
// Write access to the sysfs files is granted to the system user by ueventd.i9100.rc.

#include <dirent.h>
#include <unistd.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <aidl/android/hardware/light/BnLights.h>
#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

using aidl::android::hardware::light::BnLights;
using aidl::android::hardware::light::HwLight;
using aidl::android::hardware::light::HwLightState;
using aidl::android::hardware::light::LightType;

namespace {

constexpr char kButtonsDir[] = "/sys/class/leds/tm2-touchkey";
constexpr int32_t kBacklightId = static_cast<int32_t>(LightType::BACKLIGHT);
constexpr int32_t kButtonsId = static_cast<int32_t>(LightType::BUTTONS);

int ReadInt(const std::string& path, int fallback) {
    std::string value;
    if (!android::base::ReadFileToString(path, &value)) return fallback;
    int parsed = fallback;
    return android::base::ParseInt(android::base::Trim(value), &parsed) ? parsed : fallback;
}

bool WriteInt(const std::string& path, int value) {
    if (android::base::WriteStringToFile(std::to_string(value), path)) return true;
    PLOG(ERROR) << "cannot write " << path;
    return false;
}

// The panel's backlight device: the only entry in /sys/class/backlight on this phone
std::string FindBacklightDir() {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir("/sys/class/backlight"), closedir);
    if (!dir) return "";
    while (struct dirent* entry = readdir(dir.get())) {
        if (entry->d_name[0] == '.') continue;
        return std::string("/sys/class/backlight/") + entry->d_name;
    }
    return "";
}

// ARGB color to 0..255, the usual luminance weights of AOSP lights HALs
int ColorToBrightness(int32_t color) {
    const int r = (color >> 16) & 0xff, g = (color >> 8) & 0xff, b = color & 0xff;
    return (77 * r + 150 * g + 29 * b) >> 8;
}

class Lights : public BnLights {
  public:
    Lights() : backlight_dir_(FindBacklightDir()) {
        if (!backlight_dir_.empty()) {
            backlight_max_ = ReadInt(backlight_dir_ + "/max_brightness", 0);
        }
        has_buttons_ = access((std::string(kButtonsDir) + "/brightness").c_str(), F_OK) == 0;
        LOG(INFO) << "backlight " << (backlight_dir_.empty() ? "(none)" : backlight_dir_)
                  << " max " << backlight_max_ << ", buttons " << (has_buttons_ ? "yes" : "no");
    }

    ndk::ScopedAStatus setLightState(int32_t id, const HwLightState& state) override {
        std::lock_guard<std::mutex> lock(mutex_);
        const int level = ColorToBrightness(state.color);
        if (id == kBacklightId && backlight_max_ > 0) {
            // Scale to the panel's range; keep any non-zero request visible
            int value = (level * backlight_max_ + 127) / 255;
            if (level > 0 && value == 0) value = 1;
            WriteInt(backlight_dir_ + "/brightness", value);
            return ndk::ScopedAStatus::ok();
        }
        if (id == kButtonsId && has_buttons_) {
            WriteInt(std::string(kButtonsDir) + "/brightness", level > 0 ? 1 : 0);
            return ndk::ScopedAStatus::ok();
        }
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    ndk::ScopedAStatus getLights(std::vector<HwLight>* lights) override {
        if (backlight_max_ > 0) {
            lights->push_back({.id = kBacklightId, .ordinal = 0, .type = LightType::BACKLIGHT});
        }
        if (has_buttons_) {
            lights->push_back({.id = kButtonsId, .ordinal = 0, .type = LightType::BUTTONS});
        }
        return ndk::ScopedAStatus::ok();
    }

  private:
    std::mutex mutex_;
    std::string backlight_dir_;
    int backlight_max_ = 0;
    bool has_buttons_ = false;
};

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    auto lights = ndk::SharedRefBase::make<Lights>();
    const std::string instance = std::string(Lights::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(lights->asBinder().get(), instance.c_str()), STATUS_OK);
    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // not reached
}
