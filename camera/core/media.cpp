// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/media.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/media.h>

#include <algorithm>
#include <cstring>

namespace theseus::camera {

namespace {

// Entities without a pad are not part of any pipeline; anything above this is
// a corrupt answer (the FIMC entities have 3 pads).
constexpr uint16_t kMaxPads = 64;
constexpr uint16_t kMaxLinks = 256;

bool isNodeName(const std::string& n) {
    return n.rfind("media", 0) == 0 || n.rfind("video", 0) == 0 || n.rfind("v4l-subdev", 0) == 0;
}

}  // namespace

MediaDevice::MediaDevice(Io& io, std::string devDir) : mIo(io), mDevDir(std::move(devDir)) {}

MediaDevice::~MediaDevice() {
    close();
}

void MediaDevice::close() {
    if (mFd >= 0) mIo.close(mFd);
    mFd = -1;
    mPath.clear();
    mEntities.clear();
    mLinks.clear();
}

int MediaDevice::open(const std::string& driver) {
    close();
    std::vector<std::string> names;
    int r = mIo.listDir(mDevDir, &names);
    if (r < 0) return r;
    std::sort(names.begin(), names.end());
    for (const auto& n : names) {
        if (n.rfind("media", 0) != 0) continue;
        std::string path = mDevDir + "/" + n;
        int fd = mIo.open(path, O_RDWR);
        if (fd < 0) continue;
        struct media_device_info info;
        std::memset(&info, 0, sizeof(info));
        if (mIo.ioctl(fd, MEDIA_IOC_DEVICE_INFO, &info) == 0) {
            info.driver[sizeof(info.driver) - 1] = '\0';
            if (driver == info.driver) {
                mFd = fd;
                mPath = path;
                r = enumerate();
                if (r < 0) close();
                return r;
            }
        }
        mIo.close(fd);
    }
    return -ENODEV;
}

int MediaDevice::enumerate() {
    mEntities.clear();
    struct media_entity_desc desc;
    std::memset(&desc, 0, sizeof(desc));
    desc.id = MEDIA_ENT_ID_FLAG_NEXT;
    for (;;) {
        int r = mIo.ioctl(mFd, MEDIA_IOC_ENUM_ENTITIES, &desc);
        if (r == -EINVAL) break;    // no more entities
        if (r < 0) return r;
        if (desc.pads > kMaxPads || desc.links > kMaxLinks) return -EPROTO;
        MediaEntity e;
        e.id = desc.id;
        desc.name[sizeof(desc.name) - 1] = '\0';
        e.name = desc.name;
        e.function = desc.type;
        e.pads = desc.pads;
        e.links = desc.links;
        e.major = desc.dev.major;
        e.minor = desc.dev.minor;
        for (const auto& o : mEntities)
            if (o.id == e.id) return -EPROTO;   // the enumeration must advance
        mEntities.push_back(e);
        if (mEntities.size() > 256) return -EPROTO;
        uint32_t next = desc.id | MEDIA_ENT_ID_FLAG_NEXT;
        std::memset(&desc, 0, sizeof(desc));
        desc.id = next;
    }
    int r = enumerateLinks();
    if (r < 0) return r;
    findDevnodes();
    return 0;
}

int MediaDevice::refreshLinks() {
    if (mFd < 0) return -EBADF;
    return enumerateLinks();
}

int MediaDevice::enumerateLinks() {
    mLinks.clear();
    for (const auto& e : mEntities) {
        if (e.pads == 0) continue;
        std::vector<struct media_pad_desc> pads(e.pads);
        std::vector<struct media_link_desc> links(e.links > 0 ? e.links : 1);
        std::memset(pads.data(), 0, pads.size() * sizeof(pads[0]));
        std::memset(links.data(), 0, links.size() * sizeof(links[0]));
        struct media_links_enum le;
        std::memset(&le, 0, sizeof(le));
        le.entity = e.id;
        le.pads = pads.data();
        le.links = links.data();
        int r = mIo.ioctl(mFd, MEDIA_IOC_ENUM_LINKS, &le);
        if (r < 0) return r;
        // The kernel returns the links whose source is this entity (at most
        // e.links of them); unused slots stay zero.
        for (uint16_t i = 0; i < e.links; ++i) {
            const auto& l = links[i];
            if (l.source.entity != e.id) continue;
            if ((l.flags & MEDIA_LNK_FL_LINK_TYPE) != MEDIA_LNK_FL_DATA_LINK) continue;
            MediaLink ml;
            ml.sourceEntity = l.source.entity;
            ml.sourcePad = l.source.index;
            ml.sinkEntity = l.sink.entity;
            ml.sinkPad = l.sink.index;
            ml.flags = l.flags;
            mLinks.push_back(ml);
        }
    }
    return 0;
}

void MediaDevice::findDevnodes() {
    std::vector<std::string> names;
    if (mIo.listDir(mDevDir, &names) < 0) return;
    std::sort(names.begin(), names.end());
    for (auto& e : mEntities) {
        if (e.major == 0 && e.minor == 0) continue;
        for (const auto& n : names) {
            if (!isNodeName(n)) continue;
            uint32_t maj, min;
            std::string p = mDevDir + "/" + n;
            if (mIo.charDevice(p, &maj, &min) == 0 && maj == e.major && min == e.minor) {
                e.devnode = p;
                break;
            }
        }
    }
}

const MediaEntity* MediaDevice::find(const std::string& pattern) const {
    if (pattern.empty()) return nullptr;
    if (pattern.back() == '*') {
        std::string prefix = pattern.substr(0, pattern.size() - 1);
        if (prefix.empty()) return nullptr;
        const MediaEntity* found = nullptr;
        for (const auto& e : mEntities) {
            if (e.name.compare(0, prefix.size(), prefix) == 0) {
                if (found != nullptr) return nullptr;   // ambiguous
                found = &e;
            }
        }
        return found;
    }
    for (const auto& e : mEntities)
        if (e.name == pattern) return &e;
    return nullptr;
}

int MediaDevice::setupLink(const MediaLink& link, bool enable) {
    struct media_link_desc d;
    std::memset(&d, 0, sizeof(d));
    d.source.entity = link.sourceEntity;
    d.source.index = link.sourcePad;
    d.sink.entity = link.sinkEntity;
    d.sink.index = link.sinkPad;
    d.flags = (link.flags & ~MEDIA_LNK_FL_ENABLED) | (enable ? MEDIA_LNK_FL_ENABLED : 0);
    return mIo.ioctl(mFd, MEDIA_IOC_SETUP_LINK, &d);
}

int MediaDevice::enableLink(const PadRef& source, const PadRef& sink) {
    if (mFd < 0) return -EBADF;
    const MediaEntity* src = find(source.entity);
    const MediaEntity* snk = find(sink.entity);
    if (src == nullptr || snk == nullptr) return -ENOENT;
    const MediaLink* wanted = nullptr;
    for (const auto& l : mLinks) {
        if (l.sourceEntity == src->id && l.sourcePad == source.pad && l.sinkEntity == snk->id &&
            l.sinkPad == sink.pad)
            wanted = &l;
    }
    if (wanted == nullptr) return -ENOENT;
    // A sink pad takes one source: disable the others first.
    for (const auto& l : mLinks) {
        if (&l == wanted) continue;
        if (l.sinkEntity != snk->id || l.sinkPad != sink.pad) continue;
        if (!(l.flags & MEDIA_LNK_FL_ENABLED)) continue;
        if (l.flags & MEDIA_LNK_FL_IMMUTABLE) return -EBUSY;
        int r = setupLink(l, false);
        if (r < 0) return r;
    }
    if (!(wanted->flags & MEDIA_LNK_FL_ENABLED)) {
        if (wanted->flags & MEDIA_LNK_FL_IMMUTABLE) return -EBUSY;
        int r = setupLink(*wanted, true);
        if (r < 0) return r;
    }
    return enumerateLinks();
}

}  // namespace theseus::camera
