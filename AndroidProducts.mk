# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: Samsung Galaxy S II (GT-I9100), LineageOS 24.0 (Android 17), 32-bit ARMv7
PRODUCT_MAKEFILES := \
    $(LOCAL_DIR)/lineage_i9100.mk

# lineage-24.0: vendor/lineage/vars/aosp_target_release = cp2a
COMMON_LUNCH_CHOICES := \
    lineage_i9100-cp2a-userdebug \
    lineage_i9100-cp2a-eng
