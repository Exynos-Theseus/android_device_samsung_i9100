// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: a media controller device (/dev/mediaN), its
// entities and data links, and the device nodes of the entities.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "theseus/camera/config.h"
#include "theseus/camera/io.h"

namespace theseus::camera {

struct MediaEntity {
    uint32_t id = 0;
    std::string name;
    uint32_t function = 0;
    uint16_t pads = 0;
    uint16_t links = 0;
    uint32_t major = 0;
    uint32_t minor = 0;
    std::string devnode;    // "" if the entity has no node or none was found in /dev
};

struct MediaLink {
    uint32_t sourceEntity = 0;
    uint16_t sourcePad = 0;
    uint32_t sinkEntity = 0;
    uint16_t sinkPad = 0;
    uint32_t flags = 0;     // MEDIA_LNK_FL_*
};

class MediaDevice {
  public:
    explicit MediaDevice(Io& io, std::string devDir = "/dev");
    ~MediaDevice();
    MediaDevice(const MediaDevice&) = delete;
    MediaDevice& operator=(const MediaDevice&) = delete;

    // Opens the /dev/mediaN whose driver name is `driver`, enumerates the
    // entities and links and finds the entities' device nodes.  0 or -errno
    // (-ENODEV: no such media device).
    int open(const std::string& driver);
    void close();
    // Re-reads the links (their enabled state).
    int refreshLinks();

    const std::string& path() const { return mPath; }
    const std::vector<MediaEntity>& entities() const { return mEntities; }
    const std::vector<MediaLink>& links() const { return mLinks; }

    // Finds an entity by name; a pattern ending in '*' matches by prefix and
    // must match exactly one entity.
    const MediaEntity* find(const std::string& pattern) const;

    // Enables the data link source -> sink and disables the other enabled,
    // mutable links into the same sink pad.  0, -ENOENT (no such entity or
    // link) or -errno.
    int enableLink(const PadRef& source, const PadRef& sink);

  private:
    int enumerate();
    int enumerateLinks();
    int setupLink(const MediaLink& link, bool enable);
    void findDevnodes();

    Io& mIo;
    std::string mDevDir;
    std::string mPath;
    int mFd = -1;
    std::vector<MediaEntity> mEntities;
    std::vector<MediaLink> mLinks;
};

}  // namespace theseus::camera
