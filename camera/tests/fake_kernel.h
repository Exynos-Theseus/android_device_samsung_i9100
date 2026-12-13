// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// A model of the GT-I9100 camera devices as the 6.12 kernel shows them
// (media-ctl -p, v4l2-ctl --list-formats): s5p-fimc-md in sub-dev
// mode, M5MOLS -> CSIS0 -> FIMC0 and S5K5BAF -> CSIS1 -> FIMC1, multi-planar
// FIMC capture nodes that deliver YUYV and reject YU12 from a camera.
// STREAMON checks the pipeline like the kernel (EPIPE when the pad sizes
// disagree), so the tests catch a missing step.

#pragma once

#include <errno.h>
#include <linux/media.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "theseus/camera/io.h"

namespace fake {

struct Entity {
    uint32_t id;
    std::string name;
    uint32_t function;
    uint16_t pads;
    std::string node;   // "" = no device node
    uint32_t minor;
};

struct Link {
    uint32_t src;
    uint16_t srcPad;
    uint32_t sink;
    uint16_t sinkPad;
    uint32_t flags;
};

struct PadFmt {
    uint32_t w = 0, h = 0, code = 0;
};

class Kernel : public theseus::camera::Io {
  public:
    // knobs
    bool mplane = true;
    bool afControls = true;
    bool afStop = true;
    uint32_t afStatus = V4L2_AUTO_FOCUS_STATUS_IDLE;
    // Still capture (M-5MOLS capture mode): JPEG_1X8 on the bus, V4L2_PIX_FMT_JPEG on the node,
    // buffer size from the sensor's frame descriptor (fimc-capture.c fimc_get_sensor_frame_desc).
    uint32_t jpegSizeImage = 5u << 20;
    uint32_t lastReqbufs = 0;   // the last nonzero REQBUFS count
    int afStartError = 0;    // S_CTRL AUTO_FOCUS_START answers this (e.g. -EBUSY)
    int afStatusError = 0;   // G_CTRL AUTO_FOCUS_STATUS answers this
    int failIoctlAt = -1;       // the Nth ioctl (0-based) fails with -EIO
    // STREAMON fails like the FIMC when the sensor's s_stream fails: the
    // error, then -EBUSY for every later STREAMON (until reboot).
    int streamOnError = 0;
    bool fimcStuck = false;
    int streamOnCalls = 0;
    bool m5molsClamp = true;    // M5MOLS adjusts sizes it does not have
    bool secondMedia = true;    // a second media device (another driver) comes first
    std::string driver = "s5p-fimc-md";

    std::vector<Entity> entities;
    std::vector<Link> links;
    std::map<std::pair<uint32_t, uint16_t>, PadFmt> fmts;
    std::map<std::pair<uint32_t, uint16_t>, PadFmt> compose;
    std::vector<std::string> log;
    int ioctlCount = 0;
    uint32_t reqbufsZeroAnswer = 0;   // a driver that answers REQBUFS 0 with a nonzero count
    std::map<int, std::string> open_;
    int nextFd = 10;
    int closes = 0;

    // per video node
    struct Video {
        uint32_t fourcc = V4L2_PIX_FMT_YUYV, w = 640, h = 480;
        uint32_t nbuf = 0;
        bool streaming = false;
        std::deque<uint32_t> queued;
        std::vector<bool> isQueued;
        uint64_t frame = 0;
    };
    std::map<std::string, Video> video;
    std::map<uint32_t, int32_t> ctrls;   // M5MOLS controls set

    Kernel() {
        // ids and names as on the phone
        entities = {
                {1, "FIMC.0", MEDIA_ENT_F_PROC_VIDEO_SCALER, 3, "/dev/v4l-subdev0", 128},
                {5, "fimc.0.capture", MEDIA_ENT_F_IO_V4L, 1, "/dev/video1", 1},
                {9, "FIMC.1", MEDIA_ENT_F_PROC_VIDEO_SCALER, 3, "/dev/v4l-subdev1", 129},
                {13, "fimc.1.capture", MEDIA_ENT_F_IO_V4L, 1, "/dev/video3", 3},
                {17, "s5p-mipi-csis.0", MEDIA_ENT_F_VID_IF_BRIDGE, 2, "/dev/v4l-subdev2", 130},
                {20, "s5p-mipi-csis.1", MEDIA_ENT_F_VID_IF_BRIDGE, 2, "/dev/v4l-subdev3", 131},
                {23, "S5K5BAF-ISP 10-002d", MEDIA_ENT_F_PROC_VIDEO_ISP, 2, "/dev/v4l-subdev5", 133},
                {26, "S5K5BAF-CIS 10-002d", MEDIA_ENT_F_CAM_SENSOR, 1, "/dev/v4l-subdev4", 132},
                {30, "M5MOLS", MEDIA_ENT_F_CAM_SENSOR, 1, "/dev/v4l-subdev6", 134},
        };
        const uint32_t EN = MEDIA_LNK_FL_ENABLED, IM = MEDIA_LNK_FL_IMMUTABLE;
        links = {
                {1, 2, 5, 0, EN | IM},   {9, 2, 13, 0, EN | IM},  {17, 1, 1, 0, EN},
                {17, 1, 9, 0, 0},        {20, 1, 1, 0, 0},        {20, 1, 9, 0, EN},
                {23, 1, 20, 0, EN | IM}, {26, 0, 23, 0, EN | IM}, {30, 0, 17, 0, EN | IM},
        };
        // power-on defaults seen with media-ctl
        fmts[{30, 0}] = {1920, 1080, 0x2007};
        fmts[{17, 0}] = {1920, 1080, 0x2007};
        fmts[{1, 0}] = {1600, 1200, 0x2007};
        fmts[{26, 0}] = {1600, 1200, 0x2007};
        fmts[{23, 1}] = {640, 480, 0x2007};
        compose[{23, 0}] = {1600, 1200, 0};
        fmts[{20, 0}] = {1600, 1200, 0x2007};
        fmts[{9, 0}] = {1600, 1200, 0x2007};
        video["/dev/video1"];
        video["/dev/video3"];
    }

    Entity* byId(uint32_t id) {
        for (auto& e : entities)
            if (e.id == id) return &e;
        return nullptr;
    }
    Entity* byNode(const std::string& n) {
        for (auto& e : entities)
            if (e.node == n) return &e;
        return nullptr;
    }

    // ---------------------------------------------------------------- Io
    int open(const std::string& path, int) override {
        log.push_back("open " + path);
        bool known = path == "/dev/media0" || (secondMedia && path == "/dev/media1") ||
                     byNode(path) != nullptr;
        if (!known) return -ENOENT;
        int fd = nextFd++;
        open_[fd] = path;
        return fd;
    }
    int close(int fd) override {
        closes++;
        return open_.erase(fd) ? 0 : -EBADF;
    }
    bool stalled = false;   // the sensor stops delivering frames
    int pollIn(int fd, int timeoutMs) override {
        lastPollTimeout = timeoutMs;
        auto it = open_.find(fd);
        if (it == open_.end()) return -EBADF;
        auto v = video.find(it->second);
        if (v == video.end()) return -EINVAL;
        return v->second.streaming && !v->second.queued.empty() && !stalled ? 1 : 0;
    }
    int lastPollTimeout = -2;

    // ------------------------------------------------------------ mmap
    // Buffer i of a node lives at offset i * stride (16 MiB for JPEG, 1 MiB otherwise).
    static uint32_t bufStride(uint32_t fourcc) { return fourcc == V4L2_PIX_FMT_JPEG ? 0x1000000u : 0x100000u; }
    std::map<std::pair<std::string, uint32_t>, std::vector<uint8_t>> mem;
    int mapped = 0;
    bool mmapFails = false;
    const void* mmap(int fd, size_t length, uint32_t offset) override {
        auto it = open_.find(fd);
        if (mmapFails || it == open_.end()) return nullptr;
        auto v = video.find(it->second);
        if (v == video.end()) return nullptr;
        uint32_t stride = bufStride(v->second.fourcc);
        uint32_t index = offset / stride;
        if (offset % stride != 0 || index >= v->second.nbuf || length > bufSize(v->second)) return nullptr;
        auto& m = mem[{it->second, index}];
        m.resize(bufSize(v->second));
        ++mapped;
        return m.data();
    }
    int munmap(const void*, size_t) override {
        --mapped;
        return 0;
    }
    uint32_t bufSize(const struct Video& v) const {
        return v.fourcc == V4L2_PIX_FMT_JPEG ? jpegSizeImage : v.w * v.h * 2;
    }
    // What the ISP writes into a JPEG buffer: stillData at stillOffset, the rest 0; bytesused is
    // stillBytesUsed (0: stillOffset + stillData.size()).
    std::vector<uint8_t> stillData;
    uint32_t stillOffset = 0;
    uint32_t stillBytesUsed = 0;
    bool stillError = false;   // the buffer comes back with V4L2_BUF_FLAG_ERROR

    int listDir(const std::string& dir, std::vector<std::string>* names) override {
        if (dir != "/dev") return -ENOENT;
        *names = {"null", "video3", "media0", "v4l-subdev6", "video1", "v4l-subdev0",
                  "v4l-subdev1", "v4l-subdev2", "v4l-subdev3", "v4l-subdev4",
                  "v4l-subdev5", "video0", "zero"};
        if (secondMedia) names->push_back("media1");
        return 0;
    }
    int charDevice(const std::string& path, uint32_t* major, uint32_t* minor) override {
        if (path == "/dev/media0" || path == "/dev/media1") {
            *major = 238;
            *minor = path == "/dev/media0" ? 0 : 1;
            return 0;
        }
        if (path == "/dev/video0") {   // fimc.0.m2m: not a media entity here
            *major = 81;
            *minor = 0;
            return 0;
        }
        if (Entity* e = byNode(path)) {
            *major = 81;
            *minor = e->minor;
            return 0;
        }
        if (path == "/dev/null" || path == "/dev/zero") {
            *major = 1;
            *minor = path == "/dev/null" ? 3 : 5;
            return 0;
        }
        return -ENOENT;
    }

    int ioctl(int fd, unsigned long req, void* arg) override {
        int n = ioctlCount++;
        if (n == failIoctlAt) return -EIO;
        auto it = open_.find(fd);
        if (it == open_.end()) return -EBADF;
        const std::string& p = it->second;
        if (p == "/dev/media0" || p == "/dev/media1") return media(p, req, arg);
        if (p == "/dev/video1" || p == "/dev/video3") return videoIoctl(p, req, arg);
        if (Entity* e = byNode(p)) return subdev(*e, req, arg);
        return -ENOTTY;
    }

    // ---------------------------------------------------------------- media
    int media(const std::string& p, unsigned long req, void* arg) {
        if (req == MEDIA_IOC_DEVICE_INFO) {
            auto* i = static_cast<media_device_info*>(arg);
            std::memset(i, 0, sizeof(*i));
            std::strncpy(i->driver, p == "/dev/media0" ? driver.c_str() : "vimc",
                         sizeof(i->driver) - 1);
            return 0;
        }
        if (p != "/dev/media0") return -ENOTTY;
        if (req == MEDIA_IOC_ENUM_ENTITIES) {
            auto* d = static_cast<media_entity_desc*>(arg);
            bool next = d->id & MEDIA_ENT_ID_FLAG_NEXT;
            uint32_t id = d->id & ~MEDIA_ENT_ID_FLAG_NEXT;
            const Entity* found = nullptr;
            for (const auto& e : entities) {
                if (next ? e.id > id : e.id == id) {
                    if (!found || e.id < found->id) found = &e;
                }
            }
            if (!found) return -EINVAL;
            std::memset(d, 0, sizeof(*d));
            d->id = found->id;
            std::strncpy(d->name, found->name.c_str(), sizeof(d->name) - 1);
            d->type = found->function;
            d->pads = found->pads;
            uint16_t nl = 0;
            for (const auto& l : links)
                if (l.src == found->id || l.sink == found->id) nl++;
            d->links = nl;
            if (!found->node.empty()) {
                d->dev.major = 81;
                d->dev.minor = found->minor;
            }
            return 0;
        }
        if (req == MEDIA_IOC_ENUM_LINKS) {
            auto* le = static_cast<media_links_enum*>(arg);
            const Entity* e = byId(le->entity);
            if (!e) return -EINVAL;
            for (uint16_t i = 0; i < e->pads; ++i) {
                le->pads[i].entity = e->id;
                le->pads[i].index = i;
            }
            size_t k = 0;
            for (const auto& l : links) {
                if (l.src != e->id) continue;
                le->links[k].source.entity = l.src;
                le->links[k].source.index = l.srcPad;
                le->links[k].sink.entity = l.sink;
                le->links[k].sink.index = l.sinkPad;
                le->links[k].flags = l.flags;
                k++;
            }
            return 0;
        }
        if (req == MEDIA_IOC_SETUP_LINK) {
            auto* d = static_cast<media_link_desc*>(arg);
            for (auto& l : links) {
                if (l.src == d->source.entity && l.srcPad == d->source.index &&
                    l.sink == d->sink.entity && l.sinkPad == d->sink.index) {
                    bool en = d->flags & MEDIA_LNK_FL_ENABLED;
                    if (l.flags & MEDIA_LNK_FL_IMMUTABLE) return en ? 0 : -EINVAL;
                    if (en) {
                        for (const auto& o : links)
                            if (&o != &l && o.sink == l.sink && o.sinkPad == l.sinkPad &&
                                (o.flags & MEDIA_LNK_FL_ENABLED))
                                return -EBUSY;
                    }
                    for (auto& v : video)
                        if (v.second.streaming) return -EBUSY;
                    l.flags = en ? (l.flags | MEDIA_LNK_FL_ENABLED)
                                 : (l.flags & ~MEDIA_LNK_FL_ENABLED);
                    log.push_back("link " + std::to_string(l.src) + ":" +
                                  std::to_string(l.srcPad) + "->" + std::to_string(l.sink) +
                                  ":" + std::to_string(l.sinkPad) + (en ? " on" : " off"));
                    return 0;
                }
            }
            return -EINVAL;
        }
        return -ENOTTY;
    }

    // ---------------------------------------------------------------- subdevs
    int subdev(Entity& e, unsigned long req, void* arg) {
        if (req == VIDIOC_SUBDEV_S_FMT) {
            auto* f = static_cast<v4l2_subdev_format*>(arg);
            if (f->pad >= e.pads) return -EINVAL;
            PadFmt pf{f->format.width, f->format.height, f->format.code};
            if (e.id == 30 && m5molsClamp && pf.code == 0x4001) {   // capture mode
                // m5mols capture sizes (the kernel's capture table); nearest otherwise.
                static const uint32_t cap[][2] = {
                        {320, 240},   {400, 240},   {480, 360},   {640, 360},   {640, 480},
                        {800, 480},   {1280, 720},  {1280, 960},  {1600, 1200}, {1920, 1080},
                        {2048, 1152}, {2048, 1536}, {2560, 1440}, {2560, 1536}, {2560, 1920},
                        {3264, 1836}, {3264, 1960}, {3264, 2448}};
                bool found = false;
                for (auto& c : cap)
                    if (c[0] == pf.w && c[1] == pf.h) found = true;
                if (!found) pf = {3264, 2448, pf.code};
            } else if (e.id == 30 && m5molsClamp) {
                static const uint32_t ok[][2] = {{640, 480}, {800, 600}, {1280, 720},
                                                 {1920, 1080}};
                bool found = false;
                for (auto& s : ok)
                    if (s[0] == pf.w && s[1] == pf.h) found = true;
                if (!found) pf = {1920, 1080, pf.code};
                pf.code = 0x2007;
            }
            if (e.id == 23 && f->pad == 1) {   // ISP source follows the compose
                pf = fmts[{23, 1}];
            }
            if ((e.id == 17 || e.id == 20) && f->pad == 1) pf = fmts[{e.id, 0}];
            if (e.id == 1 || e.id == 9) compose[{e.id, 0}] = {pf.w, pf.h, 0};
            if (!(e.id == 23 && f->pad == 1)) fmts[{e.id, f->pad}] = pf;
            if (e.id == 17 || e.id == 20) fmts[{e.id, 1}] = pf;
            f->format.width = pf.w;
            f->format.height = pf.h;
            f->format.code = pf.code;
            log.push_back("fmt " + e.name + ":" + std::to_string(f->pad) + " " +
                          std::to_string(pf.w) + "x" + std::to_string(pf.h));
            return 0;
        }
        if (req == VIDIOC_SUBDEV_S_SELECTION) {
            // s5k5baf: compose on the sink pad bounds the source crop (it
            // never grows it); the source pad format is the source crop.
            auto* s = static_cast<v4l2_subdev_selection*>(arg);
            if (e.id != 23) return -EINVAL;
            bool comp = s->pad == 0 && s->target == V4L2_SEL_TGT_COMPOSE;
            bool crop = s->pad == 1 && s->target == V4L2_SEL_TGT_CROP;
            if (!comp && !crop) return -EINVAL;
            PadFmt bound = comp ? PadFmt{1600, 1200, 0} : compose[{23, 0}];
            uint32_t w = std::min(s->r.width, bound.w);
            uint32_t h = std::min(s->r.height, bound.h);
            s->r = {0, 0, w, h};
            PadFmt& src = fmts[{23, 1}];
            if (comp) {
                compose[{23, 0}] = {w, h, 0};
                src = {std::min(src.w, w), std::min(src.h, h), 0x2007};
            } else {
                src = {w, h, 0x2007};
            }
            log.push_back(std::string(comp ? "compose " : "crop ") + e.name + ":" +
                          std::to_string(s->pad) + " " + std::to_string(w) + "x" +
                          std::to_string(h));
            return 0;
        }
        if (e.id == 30) return controls(req, arg);
        return -ENOTTY;
    }

    int controls(unsigned long req, void* arg) {
        if (req == VIDIOC_QUERYCTRL) {
            auto* q = static_cast<v4l2_queryctrl*>(arg);
            if (!afControls) return -EINVAL;
            if (q->id == V4L2_CID_AUTO_FOCUS_STOP && !afStop) return -EINVAL;
            if (q->id == V4L2_CID_AUTO_FOCUS_START || q->id == V4L2_CID_AUTO_FOCUS_STATUS ||
                q->id == V4L2_CID_AUTO_FOCUS_STOP)
                return 0;
            return -EINVAL;
        }
        if (req == VIDIOC_S_CTRL) {
            auto* c = static_cast<v4l2_control*>(arg);
            if (!afControls) return -EINVAL;
            if (c->id == V4L2_CID_AUTO_FOCUS_START && afStartError) return afStartError;
            ctrls[c->id] = c->value;
            log.push_back("ctrl " + std::to_string(c->id - V4L2_CID_CAMERA_CLASS_BASE));
            return 0;
        }
        if (req == VIDIOC_G_CTRL) {
            auto* c = static_cast<v4l2_control*>(arg);
            if (!afControls || c->id != V4L2_CID_AUTO_FOCUS_STATUS) return -EINVAL;
            if (afStatusError) return afStatusError;
            c->value = static_cast<int32_t>(afStatus);
            return 0;
        }
        return -ENOTTY;
    }

    // ---------------------------------------------------------------- video
    uint32_t type() const {
        return mplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
    }

    int videoIoctl(const std::string& p, unsigned long req, void* arg) {
        Video& v = video[p];
        uint32_t fimc = p == "/dev/video1" ? 1 : 9;
        if (req == VIDIOC_QUERYCAP) {
            auto* c = static_cast<v4l2_capability*>(arg);
            std::memset(c, 0, sizeof(*c));
            std::strcpy(reinterpret_cast<char*>(c->card), "FIMC");
            c->device_caps = V4L2_CAP_STREAMING |
                             (mplane ? V4L2_CAP_VIDEO_CAPTURE_MPLANE : V4L2_CAP_VIDEO_CAPTURE);
            c->capabilities = c->device_caps | V4L2_CAP_DEVICE_CAPS;
            return 0;
        }
        if (req == VIDIOC_S_FMT) {
            auto* f = static_cast<v4l2_format*>(arg);
            if (f->type != type()) return -EINVAL;
            if (v.nbuf) return -EBUSY;
            uint32_t w = mplane ? f->fmt.pix_mp.width : f->fmt.pix.width;
            uint32_t h = mplane ? f->fmt.pix_mp.height : f->fmt.pix.height;
            uint32_t want = mplane ? f->fmt.pix_mp.pixelformat : f->fmt.pix.pixelformat;
            if (want == V4L2_PIX_FMT_JPEG) {
                // Transparent transfer: no scaling, the size is the sensor's frame descriptor.
                v.fourcc = want;
                v.w = w;
                v.h = h;
                if (mplane) {
                    f->fmt.pix_mp.num_planes = 1;
                    f->fmt.pix_mp.plane_fmt[0].bytesperline = 0;
                    f->fmt.pix_mp.plane_fmt[0].sizeimage = jpegSizeImage;
                } else {
                    f->fmt.pix.bytesperline = 0;
                    f->fmt.pix.sizeimage = jpegSizeImage;
                }
                return 0;
            }
            v.fourcc = V4L2_PIX_FMT_YUYV;   // YU12/NV12 from a camera are refused
            v.w = w & ~15u;
            v.h = h & ~1u;
            if (mplane) {
                f->fmt.pix_mp.width = v.w;
                f->fmt.pix_mp.height = v.h;
                f->fmt.pix_mp.pixelformat = v.fourcc;
                f->fmt.pix_mp.num_planes = 1;
                f->fmt.pix_mp.plane_fmt[0].bytesperline = v.w * 2;
                f->fmt.pix_mp.plane_fmt[0].sizeimage = v.w * v.h * 2;
            } else {
                f->fmt.pix.width = v.w;
                f->fmt.pix.height = v.h;
                f->fmt.pix.pixelformat = v.fourcc;
                f->fmt.pix.bytesperline = v.w * 2;
                f->fmt.pix.sizeimage = v.w * v.h * 2;
            }
            return 0;
        }
        if (req == VIDIOC_G_PARM) return -ENOTTY;   // FIMC has no frame rate control
        if (req == VIDIOC_REQBUFS) {
            auto* r = static_cast<v4l2_requestbuffers*>(arg);
            if (r->type != type() || r->memory != V4L2_MEMORY_MMAP) return -EINVAL;
            if (v.streaming) return -EBUSY;
            if (r->count) lastReqbufs = r->count;
            v.nbuf = r->count;
            if (r->count == 0) r->count = reqbufsZeroAnswer;
            v.isQueued.assign(v.nbuf, false);
            v.queued.clear();
            return 0;
        }
        if (req == VIDIOC_QUERYBUF || req == VIDIOC_QBUF || req == VIDIOC_DQBUF) {
            auto* b = static_cast<v4l2_buffer*>(arg);
            if (b->type != type() || b->memory != V4L2_MEMORY_MMAP) return -EINVAL;
            if (mplane && (b->length < 1 || b->m.planes == nullptr)) return -EINVAL;
            uint32_t size = bufSize(v);
            uint32_t used = size;
            if (req == VIDIOC_DQBUF) {
                if (!v.streaming || v.queued.empty()) return -EIO;
                b->index = v.queued.front();
                v.queued.pop_front();
                v.isQueued[b->index] = false;
                v.frame++;
                b->flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
                b->timestamp.tv_sec = static_cast<time_t>(v.frame);
                b->timestamp.tv_usec = 5;
                if (v.fourcc == V4L2_PIX_FMT_JPEG) {
                    auto& m = mem[{p, b->index}];
                    m.assign(size, 0);
                    if (stillOffset + stillData.size() <= size)
                        std::copy(stillData.begin(), stillData.end(), m.begin() + stillOffset);
                    used = stillBytesUsed ? stillBytesUsed
                                          : stillOffset + static_cast<uint32_t>(stillData.size());
                    if (stillError) b->flags |= V4L2_BUF_FLAG_ERROR;
                }
            } else if (b->index >= v.nbuf) {
                return -EINVAL;
            }
            uint32_t off = b->index * bufStride(v.fourcc);
            if (mplane) {
                b->length = 1;
                b->m.planes[0].length = size;
                b->m.planes[0].m.mem_offset = off;
                b->m.planes[0].bytesused = req == VIDIOC_DQBUF ? used : 0;
            } else {
                b->length = size;
                b->m.offset = off;
                b->bytesused = req == VIDIOC_DQBUF ? used : 0;
            }
            if (req == VIDIOC_QBUF) {
                if (v.isQueued[b->index]) return -EINVAL;
                v.isQueued[b->index] = true;
                v.queued.push_back(b->index);
            }
            return 0;
        }
        if (req == VIDIOC_STREAMON) {
            streamOnCalls++;
            if (*static_cast<int*>(arg) != static_cast<int>(type())) return -EINVAL;
            if (fimcStuck) return -EBUSY;
            if (streamOnError) {
                fimcStuck = true;
                return streamOnError;
            }
            if (v.nbuf == 0) return -EINVAL;
            // pipeline validation (the sensor feeding this FIMC through the enabled link)
            uint32_t csis = 0;
            for (const auto& l : links)
                if (l.sink == fimc && l.sinkPad == 0 && (l.flags & MEDIA_LNK_FL_ENABLED))
                    csis = l.src;
            if (csis == 0) return -EPIPE;
            PadFmt sensor = csis == 17 ? fmts[{30, 0}] : fmts[{23, 1}];
            PadFmt c = fmts[{csis, 0}];
            PadFmt fs = fmts[{fimc, 0}];
            if (sensor.w != c.w || sensor.h != c.h || sensor.code != c.code) return -EPIPE;
            if (c.w != fs.w || c.h != fs.h || c.code != fs.code) return -EPIPE;
            if (v.w != fs.w || v.h != fs.h) return -EPIPE;   // no FIMC scaling in this model
            // JPEG only end to end: the FIMC cannot convert it to or from pixels.
            if ((fs.code == 0x4001) != (v.fourcc == V4L2_PIX_FMT_JPEG)) return -EPIPE;
            v.streaming = true;
            log.push_back("streamon " + p);
            return 0;
        }
        if (req == VIDIOC_STREAMOFF) {
            v.streaming = false;
            v.queued.clear();
            v.isQueued.assign(v.nbuf, false);
            log.push_back("streamoff " + p);
            return 0;
        }
        return -ENOTTY;
    }

    bool logHas(const std::string& s) const {
        for (const auto& l : log)
            if (l == s) return true;
        return false;
    }
    int logIndex(const std::string& s) const {
        for (size_t i = 0; i < log.size(); ++i)
            if (log[i] == s) return static_cast<int>(i);
        return -1;
    }
};

}  // namespace fake
