// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus: give an empty super partition an empty logical partition table (recovery only).
//
// After the first install (Odin with the Theseus PIT and Re-Partition) super holds no liblp
// metadata, and update_engine cannot install an A/B package into it ("No metadata at A").  On
// other devices `fastboot wipe-super super_empty.img` writes that table; this program writes the
// same table from recovery, so the install is Odin -> recovery -> Format data -> adb sideload.
//
// It writes only when every check passes:
//   - /dev/block/by-name/super is mmcblk0p<N> with the start and size of the 18-entry Theseus PIT,
//     on a 16 GB eMMC (30777344 sectors);
//   - the eMMC erase guard of the Theseus kernel is active (discard and write-zeroes limits 0);
//   - neither the primary nor the backup liblp geometry of super is valid.
// The table is written with liblp's FlashPartitionTable (plain writes of the geometry and the
// metadata slots at the start of super; no erase, no discard).  Partition contents are not touched.

#include <fcntl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <string>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>
#include <liblp/builder.h>
#include <liblp/liblp.h>

using android::base::ReadFileToString;
using android::base::Trim;
using android::base::unique_fd;
using namespace android::fs_mgr;

namespace {

// Must match BoardConfig.mk (checked there) and the 18-entry Theseus PIT.
constexpr uint64_t kSuperSize = 4294967296;        // BOARD_SUPER_PARTITION_SIZE
constexpr uint64_t kGroupSize = 2145386496;        // BOARD_THESEUS_DYNAMIC_PARTITIONS_SIZE
constexpr const char* kGroup = "theseus_dynamic_partitions";
constexpr const char* kPartitions[] = {"system", "system_ext", "product", "vendor", "odm"};
constexpr uint32_t kMetadataSize = 65536;          // as built (lpdump: max size 65536)
constexpr uint32_t kMetadataSlots = 3;             // as built (lpdump: slot count 3)
constexpr uint64_t kSuperStartSector = 778240;     // 18-entry PIT: super at 380 MiB
constexpr uint64_t kSuperSectors = kSuperSize / 512;
constexpr uint64_t kEmmcSectors = 30777344;        // GT-I9100 16 GB eMMC

constexpr const char* kSuperLink = "/dev/block/by-name/super";

std::string ReadSysfs(const std::string& path) {
    std::string s;
    if (!ReadFileToString(path, &s)) return "";
    return Trim(s);
}

bool Check(bool ok, const std::string& what) {
    if (!ok) LOG(INFO) << "theseus_superinit: not writing: " << what;
    return ok;
}

bool LayoutIsTheseus() {
    std::string dev;
    if (!android::base::Realpath(kSuperLink, &dev)) return Check(false, "no " + std::string(kSuperLink));
    // /dev/block/mmcblk0p<N>
    const std::string prefix = "/dev/block/mmcblk0p";
    if (!Check(android::base::StartsWith(dev, prefix), "super is " + dev + ", not on mmcblk0")) return false;
    const std::string part = dev.substr(std::string("/dev/block/").size());
    const std::string sys = "/sys/class/block/" + part;
    if (!Check(ReadSysfs(sys + "/start") == std::to_string(kSuperStartSector), "super does not start at sector " + std::to_string(kSuperStartSector))) return false;
    if (!Check(ReadSysfs(sys + "/size") == std::to_string(kSuperSectors), "super is not " + std::to_string(kSuperSectors) + " sectors")) return false;
    if (!Check(ReadSysfs("/sys/block/mmcblk0/size") == std::to_string(kEmmcSectors), "the eMMC is not the 16 GB size")) return false;
    // The Theseus kernel's erase guard: no discard, no write-zeroes on the eMMC
    if (!Check(ReadSysfs("/sys/block/mmcblk0/queue/discard_max_bytes") == "0", "eMMC discard is not disabled")) return false;
    if (!Check(ReadSysfs("/sys/block/mmcblk0/queue/write_zeroes_max_bytes") == "0", "eMMC write-zeroes is not disabled")) return false;

    unique_fd fd(open(kSuperLink, O_RDONLY | O_CLOEXEC));
    uint64_t size = 0;
    if (!Check(fd >= 0 && ioctl(fd.get(), BLKGETSIZE64, &size) == 0, "cannot read the size of super")) return false;
    return Check(size == kSuperSize, "super is " + std::to_string(size) + " bytes");
}

}  // namespace

int main(int /* argc */, char** argv) {
    android::base::InitLogging(argv, android::base::KernelLogger);

    if (!LayoutIsTheseus()) return 0;

    // ReadMetadata checks the primary and the backup geometry (and their checksums)
    if (ReadMetadata(kSuperLink, 0) != nullptr) {
        LOG(INFO) << "theseus_superinit: super already has a partition table";
        return 0;
    }

    auto builder = MetadataBuilder::New(BlockDeviceInfo(LP_METADATA_DEFAULT_PARTITION_NAME, kSuperSize, 0, 0, 4096),
                                        kMetadataSize, kMetadataSlots);
    if (!builder) {
        LOG(ERROR) << "theseus_superinit: MetadataBuilder::New failed";
        return 1;
    }
    for (const char* suffix : {"_a", "_b"}) {
        const std::string group = std::string(kGroup) + suffix;
        if (!builder->AddGroup(group, kGroupSize)) {
            LOG(ERROR) << "theseus_superinit: AddGroup " << group << " failed";
            return 1;
        }
        for (const char* name : kPartitions) {
            if (!builder->AddPartition(std::string(name) + suffix, group, LP_PARTITION_ATTR_READONLY)) {
                LOG(ERROR) << "theseus_superinit: AddPartition " << name << suffix << " failed";
                return 1;
            }
        }
    }
    auto metadata = builder->Export();
    if (!metadata) {
        LOG(ERROR) << "theseus_superinit: Export failed";
        return 1;
    }

    LOG(INFO) << "theseus_superinit: super has no partition table; writing an empty one";
    if (!FlashPartitionTable(kSuperLink, *metadata)) {
        LOG(ERROR) << "theseus_superinit: FlashPartitionTable failed";
        return 1;
    }
    if (ReadMetadata(kSuperLink, 0) == nullptr) {
        LOG(ERROR) << "theseus_superinit: the table does not read back";
        return 1;
    }
    LOG(INFO) << "theseus_superinit: empty partition table written";
    return 0;
}
