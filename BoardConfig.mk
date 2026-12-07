# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: Samsung Galaxy S II (GT-I9100), Exynos 4210 (2x Cortex-A9), LineageOS 24.0 (Android 17)
#
# Boots from the internal eMMC (THESEUS_BOOT_DEVICE=emmc, the default) or the microSD card (=sd):
# first-stage init mounts super from that device.  Physical A/B: boot and vendor_boot have _a/_b
# partitions, super holds both slots of the logical partitions, and the bootloader picks the slot
# from misc.  No dtbo or vbmeta partition (the DTB is in vendor_boot; AVB is off).  Both builds
# carry LineageOS Recovery in vendor_boot.  No AVB, no FBE,
# SELinux permissive.  Graphics: Mesa lima (GPU) + drm_hwcomposer +
# minigbm (see the graphics section).
# Kernel: the source is synced to kernel/samsung/i9100 (android_kernel_samsung_i9100) as Lineage
# expects, but the build uses a prebuilt zImage with its modules and DTBs (THESEUS_KERNEL_DIR),
# built reproducibly from that source outside the Android build: that
# exact binary was verified on the phone (brick guard).  Building it inline with Lineage's clang
# is a later, separate step (one variable at a time).

DEVICE_PATH := device/samsung/i9100
THESEUS_KERNEL_DIR ?= device/samsung/i9100-kernel

# ---------------------------------------------------------------- boot device
#   emmc  the internal eMMC with the 18-entry Theseus PIT (partitions
#         boot_a/_b, vendor_boot_a/_b, misc, metadata, super, userdata after MODEM): the release
#   sd    the 32 GB microSD card (config/sd-card-gpt.txt); the internal eMMC is off limits
THESEUS_BOOT_DEVICE ?= emmc
ifeq ($(filter emmc sd,$(THESEUS_BOOT_DEVICE)),)
$(error THESEUS_BOOT_DEVICE must be emmc or sd, not "$(THESEUS_BOOT_DEVICE)")
endif
# The staged kernel's DTB must match: the sd DTB disables the eMMC controller, the emmc DTB keeps it
# (input.txt in the kernel directory records which one it holds: THESEUS_ANDROID_EMMC=on|off)
THESEUS_KERNEL_EMMC := $(strip $(shell sed -n 's/^THESEUS_ANDROID_EMMC=//p' $(THESEUS_KERNEL_DIR)/input.txt 2>/dev/null))
ifneq ($(THESEUS_KERNEL_EMMC),$(if $(filter emmc,$(THESEUS_BOOT_DEVICE)),on,off))
$(error THESEUS_BOOT_DEVICE=$(THESEUS_BOOT_DEVICE) needs a kernel staged with THESEUS_ANDROID_EMMC=$(if $(filter emmc,$(THESEUS_BOOT_DEVICE)),on,off); $(THESEUS_KERNEL_DIR) has "$(THESEUS_KERNEL_EMMC)")
endif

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
# Recovery: in vendor_boot (see the recovery section)

# ---------------------------------------------------------------- A/B (physical)
# Two copies of every image partition (boot, vendor_boot: _a/_b in the PIT and on the SD card) and
# of every logical partition (system_a/_b, ... inside super).  Not virtual A/B: that needs dm-user,
# which mainline Linux does not have, and snapuserd on 1 GB of RAM.
#
# The bootloader (Theseus U-Boot, CONFIG_ANDROID_AB) picks the slot from the bootloader_control
# struct at offset 2048 of misc, the format of AOSP's libboot_control (the boot HAL, device.mk),
# and passes androidboot.slot_suffix; in a normal boot also androidboot.force_normal_boot=1, which
# keeps first-stage init from starting the recovery in vendor_boot.  A slot that has not been
# marked successful (update_verifier, through the boot HAL) loses one try per boot; after 7 the
# bootloader falls back to the other slot.
#
# No dtbo and no vbmeta partition, on the eMMC or the SD card: the DTB is in vendor_boot (U-Boot's
# bootmeth_android never applies a dtbo), and AVB is off for good (nothing in Samsung's boot chain
# verifies U-Boot, so the state could only ever be orange).  Neither image is built.
AB_OTA_UPDATER := true
AB_OTA_PARTITIONS := \
    boot \
    vendor_boot \
    system \
    system_ext \
    product \
    vendor \
    odm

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

# Kernel command line.
#   - ttySAC2: the S II's UART (micro-USB jig); harmless without one
#   - boot_devices: the controller of the boot device, whose partitions appear in /dev/block/by-name:
#     sdhci_0 = soc/12510000.mmc (eMMC), sdhci_2 = soc/12530000.mmc (microSD slot)
#   - bpf_jit_enable: the kernel is built without BPF_JIT_ALWAYS_ON (arm32 JIT has no BPF_ATOMIC);
#     programs the JIT can translate still use it
# Not set: bootconfig (the 6.12 kernel has no BOOT_CONFIG; init also reads androidboot.* here)
BOARD_KERNEL_CMDLINE := console=ttySAC2,115200 loglevel=7 printk.devkmsg=on
BOARD_KERNEL_CMDLINE += androidboot.hardware=i9100
ifeq ($(THESEUS_BOOT_DEVICE),emmc)
BOARD_KERNEL_CMDLINE += androidboot.boot_devices=soc/12510000.mmc
else
BOARD_KERNEL_CMDLINE += androidboot.boot_devices=soc/12530000.mmc
endif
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
# A larger kernel log buffer: Android's boot fills the default one in a few minutes, and the
# eMMC erase guard's line (theseus-mmc) from early boot should stay readable with dmesg
BOARD_KERNEL_CMDLINE += log_buf_len=1M

# Modules: staged and dependency-closed by stage-kernel.sh (uncompressed .ko files)
# First stage (vendor ramdisk): the panel's SPI-GPIO bus, so the display can probe early.
# In recovery mode the first stage loads only the recovery list (modules.load.recovery): panel,
# keys, touchscreen; their files are in the vendor ramdisk too (vendor-ramdisk-modules.list).
BOARD_VENDOR_RAMDISK_KERNEL_MODULES := \
    $(addprefix $(THESEUS_KERNEL_DIR)/modules/,$(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-ramdisk-modules.list 2>/dev/null)))
BOARD_VENDOR_RAMDISK_KERNEL_MODULES_LOAD := $(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-ramdisk-modules.load 2>/dev/null))
BOARD_VENDOR_RAMDISK_RECOVERY_KERNEL_MODULES_LOAD := $(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-ramdisk-recovery-modules.load 2>/dev/null))
# Second stage (/vendor/lib/modules, loaded by init.i9100.rc).  brcmfmac-wcc must be listed
# explicitly: with STATIC_USERMODEHELPER the kernel cannot request_module() it by itself
BOARD_VENDOR_KERNEL_MODULES := \
    $(addprefix $(THESEUS_KERNEL_DIR)/modules/,$(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-modules.list 2>/dev/null)))
BOARD_VENDOR_KERNEL_MODULES_LOAD := $(strip $(shell cat $(THESEUS_KERNEL_DIR)/vendor-modules.load 2>/dev/null))

# ---------------------------------------------------------------- partitions
# eMMC: the 18-entry Theseus A/B PIT; microSD: config/sd-card-gpt.txt.  Both use
# the same names and sizes (the sizes below are per slot); only the device differs.  Everything
# finds a partition by its GPT name (/dev/block/by-name), never by its unique GUID: the SBL builds
# that GUID from only the first 8 characters of the name, so vendor_boot_a and vendor_boot_b share
# one.  No root=PARTUUID, no by-partuuid.
BOARD_FLASH_BLOCK_SIZE := 131072
BOARD_BOOTIMAGE_PARTITION_SIZE := 33554432          # 32 MiB (boot_a, boot_b)
BOARD_VENDOR_BOOTIMAGE_PARTITION_SIZE := 67108864   # 64 MiB (vendor_boot_a/_b, holds the recovery ramdisk)
BOARD_SUPER_PARTITION_SIZE := 4294967296            # 4096 MiB
# One group per slot in super: each must stay below super / 2 (check_partition_sizes.py).
# (4096 MiB - 4 MiB for the LP metadata) / 2 = 2046 MiB.  The current system needs about 1006 MiB.
BOARD_THESEUS_DYNAMIC_PARTITIONS_SIZE := 2145386496 # 2046 MiB
BOARD_SUPER_PARTITION_GROUPS := theseus_dynamic_partitions
BOARD_THESEUS_DYNAMIC_PARTITIONS_PARTITION_LIST := system system_ext product vendor odm
# superinit/theseus_superinit.cpp writes this layout into an empty super (recovery): keep it in step
ifneq ($(BOARD_SUPER_PARTITION_SIZE) $(BOARD_THESEUS_DYNAMIC_PARTITIONS_SIZE) $(BOARD_THESEUS_DYNAMIC_PARTITIONS_PARTITION_LIST),4294967296 2145386496 system system_ext product vendor odm)
$(error the super layout changed: update superinit/theseus_superinit.cpp too)
endif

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

# ---------------------------------------------------------------- recovery
# LineageOS Recovery in vendor_boot (boot header v4, no recovery partition: the vendor ramdisk
# gets a RECOVERY fragment).  Not BOARD_USES_RECOVERY_AS_BOOT (that puts recovery into boot; the
# build refuses both).  Every boot loads the recovery ramdisk too; first-stage init starts recovery
# unless the bootloader passes androidboot.force_normal_boot=1 (system/core/init/
# first_stage_init.cpp, ForceNormalBoot), which U-Boot does for a normal A/B boot.  Recovery is
# entered by the BCB in misc (adb reboot recovery) or the SBL's recovery key combo (bootmode=2).
# Both builds have it: the A/B tests on the SD card include recovery and sideloading.
BOARD_MOVE_RECOVERY_RESOURCES_TO_VENDOR_BOOT := true
BOARD_INCLUDE_RECOVERY_RAMDISK_IN_VENDOR_BOOT := true
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/rootdir/etc/fstab.i9100
# minui over DRM: BGRX_8888 = DRM_FORMAT_XRGB8888 (bootable/recovery/minui/graphics_drm.cpp),
# the format exynos-drm always supports
TARGET_RECOVERY_PIXEL_FORMAT := BGRX_8888
TARGET_OTA_ASSERT_DEVICE := i9100,GT-I9100,galaxys2

# ---------------------------------------------------------------- verified boot
# Off, with no vbmeta partition (decision of 2026-11-22 for every device): U-Boot's bootmeth_android
# (AVB_VERIFY off) passes androidboot.verifiedbootstate=orange without reading anything.
BOARD_AVB_ENABLE := false

-include vendor/samsung/i9100/BoardConfigVendor.mk

# ---------------------------------------------------------------- SELinux, VINTF
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor
# How the internal eMMC is labelled depends on the boot device (sepolicy/emmc, sepolicy/sd)
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/$(THESEUS_BOOT_DEVICE)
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
