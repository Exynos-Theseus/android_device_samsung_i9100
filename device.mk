# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: Galaxy S II (GT-I9100) device configuration (LineageOS 24.0)

PRODUCT_USE_DYNAMIC_PARTITIONS := true

# ---------------------------------------------------------------- proprietary files (vendor/samsung/i9100)
$(call inherit-product, vendor/samsung/i9100/i9100-vendor.mk)

# ---------------------------------------------------------------- kernel
# TARGET_PREBUILT_KERNEL in BoardConfig.mk (Lineage's kernel.mk installs it)

# ---------------------------------------------------------------- first-stage mount, init
# Android 17 reads the first-stage fstab only from the ramdisk; with boot header v4 it
# lives in the vendor ramdisk.  The same file is installed on /vendor for second stage.
PRODUCT_COPY_FILES += \
    device/samsung/i9100/rootdir/etc/fstab.i9100:$(TARGET_COPY_OUT_VENDOR_RAMDISK)/first_stage_ramdisk/fstab.i9100 \
    device/samsung/i9100/rootdir/etc/fstab.i9100:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.i9100 \
    device/samsung/i9100/rootdir/etc/init.i9100.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.i9100.rc \
    device/samsung/i9100/rootdir/etc/init.i9100.usb.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.i9100.usb.rc \
    device/samsung/i9100/rootdir/etc/init.i9100.radio.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.i9100.radio.rc \
    device/samsung/i9100/rootdir/etc/ueventd.i9100.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# modprobe for the second-stage module list (init.i9100.rc)
PRODUCT_PACKAGES += \
    toybox_vendor

# ---------------------------------------------------------------- A/B (physical; BoardConfig.mk)
# update_engine applies an OTA to the inactive slot (from Android, or update_engine_sideload from
# recovery); update_verifier marks the running slot successful after boot, otherwise the
# bootloader gives up on it after 7 tries.  Both talk to misc through the boot HAL: AOSP's default
# implementation (hardware/interfaces/boot/aidl/default, libboot_control), whose bootloader_control
# struct at misc + 2048 (magic 0x42414342, version 1, CRC-32) is the one U-Boot's android_ab reads
# and writes.  The _recovery binary is the same HAL for recovery.
PRODUCT_PACKAGES += \
    update_engine \
    update_engine_sideload \
    update_verifier \
    com.android.hardware.boot \
    android.hardware.boot-service.default_recovery
PRODUCT_PACKAGES_DEBUG += \
    update_engine_client

# First install: after Odin's Re-Partition super has no liblp table and update_engine_sideload
# cannot install into it.  Recovery writes an empty table first (superinit/theseus_superinit.cpp,
# only on the 18-entry Theseus layout with the eMMC erase guard active), so the install is
# Odin -> recovery -> Format data -> adb sideload, with no fastboot step.
PRODUCT_PACKAGES += \
    theseus_superinit
PRODUCT_COPY_FILES += \
    device/samsung/i9100/rootdir/etc/init.recovery.i9100.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.i9100.rc

# Postinstall after an OTA: otapreopt_script compiles the new slot's apps before the reboot.
# Optional (the OTA succeeds when it fails); with everything dexpreopted at build time it has
# little to do.  Must be set here, not in BoardConfig.mk: Lineage's common.mk (inherited after
# this file, lineage_i9100.mk) checks it to install its A/B backuptool scripts.
AB_OTA_POSTINSTALL_CONFIG += \
    RUN_POSTINSTALL_system=true \
    POSTINSTALL_PATH_system=system/bin/otapreopt_script \
    FILESYSTEM_TYPE_system=erofs \
    POSTINSTALL_OPTIONAL_system=true
PRODUCT_PACKAGES += \
    otapreopt_script

# ---------------------------------------------------------------- KeyMint, Gatekeeper (software)
# keystore2 is a critical service and requires a TRUSTED_ENVIRONMENT KeyMint (IKeyMintDevice/default):
# without one it panics, and four crashes before boot completes make init reboot
# ("critical process 'keystore2' exited 4 times").  The i9100 has no usable TEE,
# so use AOSP's software implementations, the same APEXes Cuttlefish ships.  Keys are not
# hardware-protected (acceptable for this project; not CDD-compliant).
# Their file_contexts use the standard hal_keymint_default / hal_gatekeeper_default types.
PRODUCT_PACKAGES += \
    com.android.hardware.keymint.rust_nonsecure \
    com.android.hardware.gatekeeper.nonsecure

# ---------------------------------------------------------------- memory (1 GB RAM)
# 1 GB dalvik heap template (heapgrowthlimit 96m, heapsize 256m)
$(call inherit-product, frameworks/native/build/phone-xhdpi-1024-dalvik-heap.mk)
PRODUCT_VENDOR_PROPERTIES += \
    ro.config.low_ram=true \
    dalvik.vm.dex2oat-threads=2 \
    dalvik.vm.boot-dex2oat-threads=2

# Compile everything at build time: first boot must not spend an hour in dex2oat on /data
# (slow storage: an eMMC from 2011 or a microSD card)
WITH_DEXPREOPT := true
DONT_DEXPREOPT_PREBUILTS := false

# ---------------------------------------------------------------- display
# 480x800, 4.3 inch (about 217 dpi -> hdpi)
PRODUCT_AAPT_CONFIG := normal
PRODUCT_AAPT_PREF_CONFIG := hdpi
PRODUCT_VENDOR_PROPERTIES += \
    ro.sf.lcd_density=240

# ---------------------------------------------------------------- graphics
# GLES: Mesa lima (BoardConfig.mk).  GLES 2.0 is the Mali-400's ceiling (not CDD-compliant).
# Allocator/mapper: minigbm with the exynos dumb backend (external/minigbm needs two patches: the
# dumb backend for exynos-drm, and dropping DRM master after opening the card node).
# Composer: drm_hwcomposer on exynos-drm (FIMD + LD9040).  No vendor.hwc.drm.device: the card
# numbering of exynos-drm and lima depends on probe order, and drm_hwcomposer skips cards
# without display resources (lima is render-only).
PRODUCT_PACKAGES += \
    libEGL_mesa \
    libGLESv1_CM_mesa \
    libGLESv2_mesa \
    libgallium_dri \
    android.hardware.graphics.allocator-service.minigbm \
    mapper.minigbm \
    com.android.hardware.graphics.composer.drm_hwcomposer

PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=mesa \
    ro.opengles.version=131072

# ---------------------------------------------------------------- health
# BatteryService needs a health HAL.  The AOSP example could not tell that the phone is charging
# (the max8997 charger registers as a battery, the fuel gauge's status is Unknown), so the
# device has its own, built on the example (health/health.cpp).  It also has the off-mode charger.
PRODUCT_PACKAGES += \
    android.hardware.health-service.i9100

# ---------------------------------------------------------------- lights
# Panel backlight and the touch key LEDs (light/lights.cpp).  Without it the touch key LEDs stayed
# on forever (the driver turns them on at probe).
PRODUCT_PACKAGES += \
    android.hardware.light-service.i9100

# ---------------------------------------------------------------- sensors
# Accelerometer (LIS3DH), gyroscope (K3G) and magnetometer (AK8975) through Linux IIO, polled
# (sensors/, based on the AOSP example HAL)
PRODUCT_PACKAGES += \
    android.hardware.sensors-service.i9100
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.sensor.accelerometer.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.accelerometer.xml \
    frameworks/native/data/etc/android.hardware.sensor.compass.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.compass.xml \
    frameworks/native/data/etc/android.hardware.sensor.gyroscope.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.gyroscope.xml

# ---------------------------------------------------------------- camera
# Rear M-5MOLS and front S5K5BAF through the exynos4-is media device (camera/: the AOSP external
# camera HAL adapted to the built-in cameras, provider "internal/0")
# Aperture: LineageOS's camera app (the product configuration this device inherits does not add one)
PRODUCT_PACKAGES += \
    android.hardware.camera.provider-theseus-service \
    theseus_camera.conf \
    theseus_camera_hal.xml \
    Aperture
PRODUCT_PACKAGES_DEBUG += \
    theseus_camtest
PRODUCT_COPY_FILES += \
    device/samsung/i9100/camera/config/media_profiles_V1_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_profiles_V1_0.xml \
    frameworks/native/data/etc/android.hardware.camera.autofocus.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.autofocus.xml \
    frameworks/native/data/etc/android.hardware.camera.front.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.front.xml

# ---------------------------------------------------------------- vibrator
# MAX8997 haptic LRA through the kernel's force-feedback input device (vibrator/)
PRODUCT_PACKAGES += \
    android.hardware.vibrator-service.i9100

# ---------------------------------------------------------------- Bluetooth (BCM4330, hci_bcm)
# The kernel brings up hci0 (hci_uart + btbcm, BCM4330B1.hcd from /vendor/firmware); the AOSP
# default HAL takes it over through an HCI user channel socket
# (hardware/interfaces/bluetooth/aidl/default, net_bluetooth_mgmt.cpp)
PRODUCT_PACKAGES += \
    android.hardware.bluetooth-service.default
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml

# ---------------------------------------------------------------- input
# Home is KEY_OK in the mainline DT (Generic.kl would make it DPAD_CENTER)
PRODUCT_COPY_FILES += \
    device/samsung/i9100/rootdir/usr/keylayout/gpio-keys.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/gpio-keys.kl \
    device/samsung/i9100/rootdir/usr/keylayout/tm2-touchkey.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/tm2-touchkey.kl

# ---------------------------------------------------------------- Wi-Fi (BCM4330, brcmfmac)
# No vendor Wi-Fi HAL (BoardConfig.mk): wificond and wpa_supplicant over nl80211 on wlan0.
# No Wi-Fi Direct feature: the BCM4330's P2P device does not come up on mainline brcmfmac.
PRODUCT_PACKAGES += \
    wpa_supplicant
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    device/samsung/i9100/rootdir/etc/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf
PRODUCT_VENDOR_PROPERTIES += \
    wifi.interface=wlan0

# ---------------------------------------------------------------- debug builds
# adb root without the developer options toggle (rootdir/etc/init.theseus-debug.rc)
ifneq (,$(filter userdebug eng,$(TARGET_BUILD_VARIANT)))
PRODUCT_COPY_FILES += \
    device/samsung/i9100/rootdir/etc/init.theseus-debug.rc:$(TARGET_COPY_OUT_SYSTEM_EXT)/etc/init/theseus-debug.rc
endif

# ---------------------------------------------------------------- power
# Android 17's HintManagerService assumes a power HAL: without one, system_server dies in its
# constructor (SupportInfo is null).  The AOSP example HAL is enough for now.
PRODUCT_PACKAGES += \
    android.hardware.power-service.example

# ---------------------------------------------------------------- audio
# system_server blocks in StartAudioService until audioserver is up, and AudioFlinger crashes
# in onFirstRef() when there is no audio HAL at all.  Use the AOSP example AIDL HAL (APEX with
# the core and effect services; the policy config comes from the HAL) like Cuttlefish does.
# Its primary output is an ALSA stream on card 0, device 0, which is the GT-I9100 card of the
# kernel (YMU823/MC-1N2 codec).  The HAL does no routing; the kernel's card driver sets the
# initial route (speaker, main microphone) and switches between speaker and headphones on the
# jack detection GPIO.  Android is not told about the jack (config_useDevInputEventForAudioJack
# stays off), so it always sees the speaker.  The codec's controls are named so that the HAL's
# mixer code, which looks for "Master Playback Volume" and the like, leaves them alone.
PRODUCT_PACKAGES += \
    com.android.hardware.audio
$(call inherit-product, hardware/interfaces/audio/aidl/default/audio_effects.mk)
# The example HAL only registers the modules listed in audio_policy_configuration.xml (none
# without the file: audioserver then waits forever for IModule/default).  The included r_submix,
# volume and volume-table files are the AOSP ones (frameworks/av/services/audiopolicy/config).
# The plain modules there sit in their own soong_namespace; the installable ones are the aosp_*
# wrappers in frameworks/av/services/audiopolicy/Android.bp, each enabled by a soong_config bool
# (the three from audio_policy_config_vendor_1.mk that we need, not its effects/USB/surround files).
$(call soong_config_set_bool,frameworks_av,use_aosp_r_submix_audio_policy_configuration,true)
$(call soong_config_set_bool,frameworks_av,use_aosp_audio_policy_volumes,true)
$(call soong_config_set_bool,frameworks_av,use_aosp_default_volume_tables,true)
PRODUCT_PACKAGES += \
    aosp_r_submix_audio_policy_configuration.xml \
    aosp_audio_policy_volumes.xml \
    aosp_default_volume_tables.xml
# The bluetooth module file has no installable module in frameworks/av (only a filegroup), so copy
# it the way Cuttlefish does (device/google/cuttlefish/shared/bluetooth/device_vendor.mk).  It is
# required: the HAL APEX declares IModule/bluetooth in VINTF and audioserver waits for it.
PRODUCT_COPY_FILES += \
    device/samsung/i9100/rootdir/etc/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/bluetooth_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration_7_0.xml

# ---------------------------------------------------------------- media codecs
# The i9100 has no hardware codec HAL, only the software codecs of the swcodec APEX.  That
# service is reachable over AIDL only (there is no hwservicemanager), but without this
# property the framework looks for codec stores over HIDL and finds none: the codec list is
# left with the single in-process AAC decoder, and ringtones, UI sounds and all other media
# playback fail ("Failed to create audio/vorbis decoder").
PRODUCT_VENDOR_PROPERTIES += \
    media.c2.hal.selection=aidl

# ---------------------------------------------------------------- shared memory: memfd
# Mainline Linux has no ashmem driver (/dev/ashmem), and libcutils only picks memfd by itself
# when the kernel has the SELinux memfd_class policy capability (6.12 does not); otherwise it
# opens /dev/ashmem and system_server dies with "Failed to create ashmem".  sys.use_memfd forces
# memfd for every process (system/core/libcutils/ashmem-dev.cpp, android-17.0.0_r1).  Set from
# the system build.prop, which init loads with its own (init) context.
PRODUCT_SYSTEM_PROPERTIES += \
    sys.use_memfd=true

# ---------------------------------------------------------------- modem (XMM6260)
# hardware/theseus/radio: the boot flow and supervisor (theseus_modemd, with theseus_nvcopy for
# the one-time NV working copy from EFS), the RFS service, the machine description, the link
# request_firmware() follows to the staged image, and the AIDL radio HAL (five services on
# AOSP's minimal radio library: config, data, modem, network, sim; no voice or messaging).
# Telephony features: only the data-only set (frameworks/native/data/etc/
# android.hardware.telephony.data.xml = telephony, radio.access, subscription, data). Not the
# GSM set, which adds calling, messaging and telecom: voice and SMS stay unregistered.
# Mobile data: the HAL makes rmnetN on wwan0 per data call (rtnetlink, NET_ADMIN in its rc);
# the base policy already allows that to hal_radio_default (hal_telephony_server, net_domain).
# theseus_radio_report: the tester's whitelisted report (run as root over adb).
PRODUCT_PACKAGES += \
    theseus_modemd \
    theseus_nvcopy \
    theseus_rfsd \
    modem-i9100.conf \
    theseus_modem_firmware_link \
    android.hardware.radio-service.theseus \
    theseus_radio_report

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.telephony.data.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.data.xml

# ---------------------------------------------------------------- USB (adb over configfs)
PRODUCT_VENDOR_PROPERTIES += \
    sys.usb.controller=12480000.usb \
    sys.usb.configfs=1 \
    persist.sys.usb.config=adb

# ---------------------------------------------------------------- shipping API level
# Not set yet: ro.product.first_api_level changes what Android enforces (encryption, VSR).
# Unset, build/make/core/product_config.mk defaults PRODUCT_SHIPPING_API_LEVEL to 10000 (the
# build has ro.product.first_api_level=10000).

# Build-time kernel VINTF check: off.  The check extracts the config from the kernel image with
# build/make/tools/extract_kernel.py, which only gets lz4 from the build; the Theseus zImage is
# XZ-compressed and xz is not an allowed host tool, so the extraction fails ("Cannot extract
# kernel configs").  The kernel's Android requirements are checked when the kernel is built
# instead.
PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS := false
