# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: LineageOS 24.0 (android-17.0.0_r1) for the Samsung Galaxy S II (GT-I9100)
# 32-bit only, physical A/B, dynamic partitions, Android Go (1 GB RAM)

$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base_telephony.mk)
# 1 GB RAM: AOSP Go defaults (ro.config.low_ram, lmkd tuning, speed-profile, ...).
# Lineage's PRODUCT_TYPE := go (common_mini_go_phone.mk) only switches to the Go launcher.
$(call inherit-product, $(SRC_TARGET_DIR)/product/go_defaults.mk)
# Mainline modules from source (no prebuilt Google APEXes)
MODULE_BUILD_FROM_SOURCE ?= true

$(call inherit-product, device/samsung/i9100/device.mk)

# Development only: adb must work before the "Allow USB debugging?" dialog can be answered on
# the phone.  Lineage's common.mk otherwise sets ro.adb.secure=1 and, for userdebug,
# PRODUCT_NOT_DEBUGGABLE_IN_USERDEBUG (ro.debuggable=0, no adb root).  Must precede the
# common_mini_go_phone.mk inherit below, which evaluates it.
WITH_ADB_INSECURE := true

# LineageOS: minimal phone (fewer apps on 1 GB RAM and a microSD-card system)
$(call inherit-product, vendor/lineage/config/common_mini_go_phone.mk)

# Boot animation size
TARGET_SCREEN_HEIGHT := 800
TARGET_SCREEN_WIDTH := 480

PRODUCT_NAME := lineage_i9100
PRODUCT_DEVICE := i9100
PRODUCT_BRAND := samsung
PRODUCT_MANUFACTURER := samsung
PRODUCT_MODEL := GT-I9100
