// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus: Galaxy S II (GT-I9100) health HAL.
//
// The AOSP example HAL (hardware/interfaces/health/aidl/default, android-17.0.0_r1) with two
// board-specific changes, because of how the mainline 6.12 drivers describe this phone:
//
//   max8997_pmic      the charger (drivers/power/supply/max8997_charger.c).  It registers as
//                     POWER_SUPPLY_TYPE_BATTERY, so BatteryMonitor never treats it as a charger:
//                     Android showed "not plugged" while it was charging.  Its status
//                     (Charging/Full/Discharging) and online are correct.
//   max170xx_battery  the fuel gauge (max17042_battery.c).  Capacity, voltage, temperature are
//                     correct, but status is Unknown: nothing links it to the charger
//                     (power_supply_am_i_supplied() has no supplier, and the charger's
//                     power_supply has no DT node a "power-supplies" phandle could point at).
//
// So: battery values come from the fuel gauge, the battery status from the charger, and the
// charger's "online" is reported as USB or AC.  max8997_pmic is excluded from BatteryMonitor's
// scan so it cannot be picked as "the battery".  USB vs AC comes from the MUIC (extcon-max8997):
// the charger driver itself sets 450 mA for SDP (a computer) and 650 mA for DCP (a wall charger).
//
// "--charger" starts the off-mode charging UI, unchanged from the example.  Off-mode charging
// also needs U-Boot to pass androidboot.mode=charger (not implemented yet).

#include <dirent.h>

#include <memory>
#include <string>
#include <string_view>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>
#include <android/binder_interface_utils.h>
#include <health-impl/ChargerUtils.h>
#include <health-impl/Health.h>
#include <health/utils.h>

using aidl::android::hardware::health::BatteryStatus;
using aidl::android::hardware::health::HalHealthLoop;
using aidl::android::hardware::health::Health;
using aidl::android::hardware::health::HealthInfo;
using aidl::android::hardware::health::charger::ChargerCallback;
using aidl::android::hardware::health::charger::ChargerModeMain;

namespace {

constexpr char kInstanceName[] = "default";
constexpr std::string_view kChargerArg{"--charger"};

constexpr char kChargerName[] = "max8997_pmic";
constexpr char kChargerDir[] = "/sys/class/power_supply/max8997_pmic";
constexpr char kGaugeDir[] = "/sys/class/power_supply/max170xx_battery";
constexpr char kMuicName[] = "max8997-muic";

std::string ReadTrimmed(const std::string& path) {
    std::string value;
    if (!android::base::ReadFileToString(path, &value)) return "";
    return android::base::Trim(value);
}

// True if extcon-max8997 reports a dedicated (wall) charger.  The state file has one
// "<cable>=<0|1>" line per cable (drivers/extcon/extcon.c names: SDP, DCP, CDP, FAST-CHARGER,
// SLOW-CHARGER, ...).  Anything else that is online counts as USB.
bool WallChargerAttached() {
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir("/sys/class/extcon"), closedir);
    if (!dir) return false;
    while (struct dirent* entry = readdir(dir.get())) {
        if (entry->d_name[0] == '.') continue;
        const std::string base = std::string("/sys/class/extcon/") + entry->d_name;
        if (ReadTrimmed(base + "/name") != kMuicName) continue;
        for (const auto& line : android::base::Split(ReadTrimmed(base + "/state"), "\n")) {
            if (line == "DCP=1" || line == "FAST-CHARGER=1" || line == "SLOW-CHARGER=1") {
                return true;
            }
        }
    }
    return false;
}

class HealthI9100 : public Health {
  public:
    using Health::Health;

  protected:
    void UpdateHealthInfo(HealthInfo* health_info) override {
        const bool online = ReadTrimmed(std::string(kChargerDir) + "/online") == "1";
        if (!online) {
            if (health_info->batteryStatus == BatteryStatus::CHARGING) {
                health_info->batteryStatus = BatteryStatus::DISCHARGING;
            }
            return;
        }
        if (WallChargerAttached()) {
            health_info->chargerAcOnline = true;
        } else {
            health_info->chargerUsbOnline = true;
        }
    }
};

android::String8 SysfsPath(const char* dir, const char* file) {
    return android::String8((std::string(dir) + "/" + file).c_str());
}

void InitI9100Config(healthd_config* config) {
    ::android::hardware::health::InitHealthdConfig(config);
    // Battery status from the charger, everything else from the fuel gauge (see above)
    config->batteryStatusPath = SysfsPath(kChargerDir, "status");
    config->batteryCapacityPath = SysfsPath(kGaugeDir, "capacity");
    config->batteryVoltagePath = SysfsPath(kGaugeDir, "voltage_now");
    config->batteryTemperaturePath = SysfsPath(kGaugeDir, "temp");
    config->batteryPresentPath = SysfsPath(kGaugeDir, "present");
    config->batteryTechnologyPath = SysfsPath(kGaugeDir, "technology");
    config->ignorePowerSupplyNames.push_back(android::String8(kChargerName));
}

}  // namespace

int main(int argc, char** argv) {
#ifdef __ANDROID_RECOVERY__
    android::base::InitLogging(argv, android::base::KernelLogger);
#endif
    auto config = std::make_unique<healthd_config>();
    InitI9100Config(config.get());
    auto binder = ndk::SharedRefBase::make<HealthI9100>(kInstanceName, std::move(config));

    if (argc >= 2 && argv[1] == kChargerArg) {
        LOG(INFO) << "Starting charger mode.";
        return ChargerModeMain(binder, std::make_shared<ChargerCallback>(binder));
    }

    LOG(INFO) << "Starting health HAL.";
    auto hal_health_loop = std::make_shared<HalHealthLoop>(binder, binder);
    return hal_health_loop->StartLoop();
}
