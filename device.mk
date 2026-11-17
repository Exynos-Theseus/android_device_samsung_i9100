# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: Galaxy S II (GT-I9100) device configuration (LineageOS 24.0)

PRODUCT_USE_DYNAMIC_PARTITIONS := true

THESEUS_KERNEL_DIR ?= device/samsung/i9100-kernel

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
    device/samsung/i9100/rootdir/etc/ueventd.i9100.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# modprobe for the second-stage module list (init.i9100.rc)
PRODUCT_PACKAGES += \
    toybox_vendor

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
# (userdata is on the microSD card)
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
# BatteryService needs a health HAL; the AOSP example reads /sys/class/power_supply
# (max170xx_battery fuel gauge, max8997 charger)
PRODUCT_PACKAGES += \
    android.hardware.health-service.example

# ---------------------------------------------------------------- power
# Android 17's HintManagerService assumes a power HAL: without one, system_server dies in its
# constructor (SupportInfo is null).  The AOSP example HAL is enough for now.
PRODUCT_PACKAGES += \
    android.hardware.power-service.example

# ---------------------------------------------------------------- audio (placeholder)
# system_server blocks in StartAudioService until audioserver is up, and AudioFlinger crashes
# in onFirstRef() when there is no audio HAL at all.  The MC-1N2 codec has no mainline driver
# yet, so use the AOSP example AIDL HAL (APEX with the core and
# effect services; the policy config comes from the HAL) like Cuttlefish does, until a real
# HAL exists.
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

# ---------------------------------------------------------------- shared memory: memfd
# Mainline Linux has no ashmem driver (/dev/ashmem), and libcutils only picks memfd by itself
# when the kernel has the SELinux memfd_class policy capability (6.12 does not); otherwise it
# opens /dev/ashmem and system_server dies with "Failed to create ashmem".  sys.use_memfd forces
# memfd for every process (system/core/libcutils/ashmem-dev.cpp, android-17.0.0_r1).  Set from
# the system build.prop, which init loads with its own (init) context.
PRODUCT_SYSTEM_PROPERTIES += \
    sys.use_memfd=true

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
