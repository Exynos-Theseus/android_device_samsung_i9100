# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: Samsung Galaxy S II (GT-I9100), Exynos 4210 (2x Cortex-A9), LineageOS 24.0 (Android 17)
#
# Boots from the microSD card: first-stage init mounts super from the card.  No AVB, no FBE,
# SELinux permissive, no recovery image yet.  Graphics: Mesa lima (GPU) + drm_hwcomposer + minigbm
# (see the graphics section).
# Kernel: the source is synced to kernel/samsung/i9100 (android_kernel_samsung_i9100) as Lineage
# expects, but the build uses a prebuilt zImage with its modules and DTBs (THESEUS_KERNEL_DIR),
# built reproducibly from that source outside the Android build: that
# exact binary was verified on the phone (brick guard).  Building it inline with Lineage's clang
# is a later, separate step (one variable at a time).

DEVICE_PATH := device/samsung/i9100
THESEUS_KERNEL_DIR ?= device/samsung/i9100-kernel

# ---------------------------------------------------------------- CPU (32-bit only)
TARGET_ARCH := arm
TARGET_ARCH_VARIANT := armv7-a-neon
TARGET_CPU_ABI := armeabi-v7a
TARGET_CPU_ABI2 := armeabi
TARGET_CPU_VARIANT := cortex-a9

TARGET_BOARD_PLATFORM := exynos4
TARGET_BOOTLOADER_BOARD_NAME := i9100
TARGET_NO_BOOTLOADER := true
TARGET_NO_RADIOIMAGE := true
# No recovery image yet
TARGET_NO_RECOVERY := true
# Non-A/B (A/B makes little sense in 16 GB).  Must be explicit: Android 17's
# build/make/core/board_config.mk defaults an unset AB_OTA_UPDATER to true, and the first build
# then failed check_partition_sizes (group size must be < BOARD_SUPER_PARTITION_SIZE / 2 slots).
AB_OTA_UPDATER := false

# ---------------------------------------------------------------- kernel
TARGET_KERNEL_SOURCE := kernel/samsung/i9100
TARGET_KERNEL_CONFIG := theseus_i9100_defconfig
BOARD_KERNEL_IMAGE_NAME := zImage
TARGET_FORCE_PREBUILT_KERNEL := true
TARGET_PREBUILT_KERNEL := $(THESEUS_KERNEL_DIR)/zImage

# Boot image v4 + vendor_boot, the format U-Boot's bootmeth_android loads.  For now the same
# kernel + ramdisks boot through U-Boot's extlinux path instead
# (an extlinux.conf entry on the card's FAT partition), so U-Boot does not need to change.
BOARD_BOOT_HEADER_VERSION := 4
BOARD_KERNEL_BASE := 0x40000000
BOARD_KERNEL_PAGESIZE := 4096
BOARD_KERNEL_OFFSET := 0x00008000
BOARD_RAMDISK_OFFSET := 0x06000000
BOARD_KERNEL_TAGS_OFFSET := 0x00000100
BOARD_MKBOOTIMG_ARGS += --header_version $(BOARD_BOOT_HEADER_VERSION)
BOARD_MKBOOTIMG_ARGS += --kernel_offset $(BOARD_KERNEL_OFFSET) --ramdisk_offset $(BOARD_RAMDISK_OFFSET)
BOARD_MKBOOTIMG_ARGS += --tags_offset $(BOARD_KERNEL_TAGS_OFFSET)
BOARD_INCLUDE_DTB_IN_BOOTIMG := true
BOARD_PREBUILT_DTBIMAGE_DIR := $(THESEUS_KERNEL_DIR)/dtb

# Kernel command line.  Everything that differs between SD card and eMMC is meant to come from
# U-Boot's environment later (androidboot.boot_part_uuid); for now it names the SD controller.
#   - ttySAC2: the S II's UART (micro-USB jig); harmless without one
#   - boot_devices: sdhci_2 = the microSD slot; the eMMC is soc/12510000.mmc and must never match
#   - bpf_jit_enable: the kernel is built without BPF_JIT_ALWAYS_ON (arm32 JIT has no BPF_ATOMIC);
#     programs the JIT can translate still use it
# Not set: bootconfig (the 6.12 kernel has no BOOT_CONFIG; init also reads androidboot.* here)
BOARD_KERNEL_CMDLINE := console=ttySAC2,115200 loglevel=7 printk.devkmsg=on
BOARD_KERNEL_CMDLINE += androidboot.hardware=i9100
BOARD_KERNEL_CMDLINE += androidboot.boot_devices=soc/12530000.mmc
BOARD_KERNEL_CMDLINE += androidboot.selinux=permissive
BOARD_KERNEL_CMDLINE += sysctl.net.core.bpf_jit_enable=1
# Fixed, made-up serial number (never the eMMC CID or the PSN).  With extlinux nothing passes
# androidboot.serialno, ro.serialno is empty, the USB gadget has an empty serial string, and
# adb on macOS (libusb backend) ignores such a device ("received empty serial").  Move to U-Boot
# when it boots the Android images.
BOARD_KERNEL_CMDLINE += androidboot.serialno=THESEUS9100
# Wi-Fi/BT firmware lives in /vendor/firmware/brcm (vendor repo).  The kernel's direct loader only
# looks in /lib/firmware and friends, and the user-helper fallback is not built in, so brcmfmac
# failed with "Direct firmware load ... failed with error -2".
BOARD_KERNEL_CMDLINE += firmware_class.path=/vendor/firmware
# System suspend: suspend-to-idle.  Resuming from deep sleep oopses while the second CPU comes
# back up (NULL pointer in perf_trace_buf_alloc called from cpu_init); s2idle keeps the CPUs
# powered and does not take that path.  The devices still suspend (Wi-Fi stays powered,
# keep-power-in-suspend in the kernel DTS).
BOARD_KERNEL_CMDLINE += mem_sleep_default=s2idle

# Modules: staged and dependency-closed by stage-kernel.sh (uncompressed .ko files)
# First stage (vendor ramdisk): the panel's SPI-GPIO bus, so the display can probe early
BOARD_VENDOR_RAMDISK_KERNEL_MODULES := \
    $(addprefix $(THESEUS_KERNEL_DIR)/modules/,$(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-ramdisk-modules.list 2>/dev/null)))
BOARD_VENDOR_RAMDISK_KERNEL_MODULES_LOAD := $(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-ramdisk-modules.load 2>/dev/null))
# Second stage (/vendor/lib/modules, loaded by init.i9100.rc).  brcmfmac-wcc must be listed
# explicitly: with STATIC_USERMODEHELPER the kernel cannot request_module() it by itself
BOARD_VENDOR_KERNEL_MODULES := \
    $(addprefix $(THESEUS_KERNEL_DIR)/modules/,$(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-modules.list 2>/dev/null)))
BOARD_VENDOR_KERNEL_MODULES_LOAD := $(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-modules.load 2>/dev/null))

# ---------------------------------------------------------------- partitions (microSD card GPT)
# Same sizes as the planned eMMC layout
BOARD_FLASH_BLOCK_SIZE := 131072
BOARD_BOOTIMAGE_PARTITION_SIZE := 33554432          # 32 MiB
BOARD_VENDOR_BOOTIMAGE_PARTITION_SIZE := 33554432   # 32 MiB

BOARD_SUPER_PARTITION_SIZE := 4294967296            # 4096 MiB
BOARD_SUPER_PARTITION_GROUPS := theseus_dynamic_partitions
BOARD_THESEUS_DYNAMIC_PARTITIONS_SIZE := 4290772992 # super - 4 MiB (metadata)
BOARD_THESEUS_DYNAMIC_PARTITIONS_PARTITION_LIST := system system_ext product vendor odm

TARGET_COPY_OUT_SYSTEM_EXT := system_ext
TARGET_COPY_OUT_PRODUCT := product
TARGET_COPY_OUT_VENDOR := vendor
TARGET_COPY_OUT_ODM := odm

BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_SYSTEM_EXTIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := erofs
BOARD_ODMIMAGE_FILE_SYSTEM_TYPE := erofs
# LZ4HC: cheap to decompress on a Cortex-A9 (no LZMA)
BOARD_EROFS_COMPRESSOR := lz4hc

BOARD_USES_METADATA_PARTITION := true
# metadata stays ext4; userdata is f2fs: f2fs tools (make_f2fs, fsck.f2fs) go into the image
TARGET_USERIMAGES_USE_EXT4 := true
TARGET_USERIMAGES_USE_F2FS := true
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := f2fs
# userdata is formatted on the device at first boot (fstab "formattable"); the image is not flashed
BOARD_USERDATAIMAGE_PARTITION_SIZE := 1073741824

# ---------------------------------------------------------------- verified boot
# Off for now.  With AVB on, the extlinux path would also need androidboot.verifiedbootstate=orange
# and the vbmeta digest; that comes with U-Boot's bootmeth_android.
BOARD_AVB_ENABLE := false

-include vendor/samsung/i9100/BoardConfigVendor.mk

# ---------------------------------------------------------------- SELinux, VINTF
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor
DEVICE_MANIFEST_FILE += $(DEVICE_PATH)/vintf/manifest.xml

# ---------------------------------------------------------------- graphics: Mesa lima
# Upstream Mesa (external/mesa, pinned in the Theseus local manifest) built by its own
# android/Android.mk: meson with AOSP's clang, the path AOSP allowlists for Android.mk.
# The build host needs meson >= 1.4 and the Python mako module.
#   lima:     the Mali-400 MP4 (kmsro pairs it with exynos-drm for display)
#   softpipe: CPU renderer, only as the debug switch androidboot.theseus.softgl=1 (init.i9100.rc)
#             and as Mesa's automatic fallback when lima fails to initialize (eglapi.c), so always
#             check the renderer string (Mali400 vs softpipe) after boot
BOARD_MESA3D_USES_MESON_BUILD := true
BOARD_MESA3D_GALLIUM_DRIVERS := lima softpipe
BOARD_MESA3D_VULKAN_DRIVERS :=

# ---------------------------------------------------------------- Wi-Fi (BCM4330, mainline brcmfmac)
# No vendor Wi-Fi HAL: the framework's HAL-less path uses wlan0 from wifi.interface
# (packages/modules/Wifi WifiNative.handleIfaceCreationWhenVendorHalNotSupported, android-17.0.0_r1).
# wpa_supplicant over nl80211; no private driver library (brcmfmac has no Android driver commands),
# so the build uses its stub (external/wpa_supplicant_8/board_config_wpa_supplicant.mk).
# The unified rc entry installs aidl/android.hardware.wifi.supplicant-service.rc with the binary.
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
WPA_SUPPLICANT_VERSION := VER_0_8_X
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true
