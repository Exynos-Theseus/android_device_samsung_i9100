// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Configuration grammar (one directive per line, '#' starts a comment):
//
//   camera <id>                 starts a camera; ends with "end"
//   facing back|front
//   orientation 0|90|180|270
//   level limited|external
//   media <driver>              media_device_info.driver of the media device
//   video <entity>              capture video node
//   pixel <fourcc>              pixel format on the video node (YUYV)
//   mbus <code>                 media bus code for "fmt" steps
//   link <src:pad> <sink:pad>   link to enable (other links into the sink pad are disabled)
//   fmt <entity:pad> sensor|output        VIDIOC_SUBDEV_S_FMT
//   compose <entity:pad> sensor|output    VIDIOC_SUBDEV_S_SELECTION (compose target)
//   crop <entity:pad> sensor|output       VIDIOC_SUBDEV_S_SELECTION (crop target)
//   mode <W>x<H> sensor <W>x<H> fps <N>
//   focus <entity>              entity with V4L2_CID_AUTO_FOCUS_START/STATUS
//   min_focus <diopters>
//   model <text...>
//   end

#include "theseus/camera/config.h"

#include <cerrno>
#include <cstdlib>
#include <sstream>

namespace theseus::camera {
namespace {

bool parseUint(const std::string& s, uint32_t max, uint32_t* out) {
    if (s.empty() || s.size() > 10) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    unsigned long long v = std::strtoull(s.c_str(), nullptr, 10);
    if (v > max) return false;
    *out = static_cast<uint32_t>(v);
    return true;
}

bool parseSize(const std::string& s, uint32_t* w, uint32_t* h) {
    size_t x = s.find('x');
    if (x == std::string::npos) return false;
    if (!parseUint(s.substr(0, x), 16384, w) || !parseUint(s.substr(x + 1), 16384, h))
        return false;
    // Even sizes only: 4:2:x chroma and the FIMC DMA need them.
    return *w > 0 && *h > 0 && (*w % 2) == 0 && (*h % 2) == 0;
}

bool parseStepSize(const std::string& s, Step::Size* out) {
    if (s == "sensor") *out = Step::Size::Sensor;
    else if (s == "output") *out = Step::Size::Output;
    else return false;
    return true;
}

}  // namespace

const CameraSpec* Config::find(int id) const {
    for (const auto& c : cameras)
        if (c.id == id) return &c;
    return nullptr;
}

bool parsePadRef(const std::string& token, PadRef* out) {
    size_t colon = token.rfind(':');
    if (colon == std::string::npos || colon == 0) return false;
    std::string name = token.substr(0, colon);
    // '*' only as the last character of the name.
    size_t star = name.find('*');
    if (star != std::string::npos && star != name.size() - 1) return false;
    if (name == "*") return false;
    uint32_t pad;
    if (!parseUint(token.substr(colon + 1), 0xffff, &pad)) return false;
    out->entity = name;
    out->pad = static_cast<uint16_t>(pad);
    return true;
}

uint32_t fourccFromString(const std::string& s) {
    if (s.size() != 4) return 0;
    return static_cast<uint32_t>(static_cast<unsigned char>(s[0])) |
           static_cast<uint32_t>(static_cast<unsigned char>(s[1])) << 8 |
           static_cast<uint32_t>(static_cast<unsigned char>(s[2])) << 16 |
           static_cast<uint32_t>(static_cast<unsigned char>(s[3])) << 24;
}

uint32_t mbusCodeFromString(const std::string& s) {
    // The 8-bit 4:2:2 codes the Exynos 4 CSIS and FIMC accept
    // (include/uapi/linux/media-bus-format.h).
    if (s == "UYVY8_2X8") return 0x2006;
    if (s == "VYUY8_2X8") return 0x2007;
    if (s == "YUYV8_2X8") return 0x2008;
    if (s == "YVYU8_2X8") return 0x2009;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        char* end = nullptr;
        errno = 0;
        unsigned long v = std::strtoul(s.c_str() + 2, &end, 16);
        if (errno == 0 && end != nullptr && *end == '\0' && v > 0 && v <= 0xffff)
            return static_cast<uint32_t>(v);
    }
    return 0;
}

bool parseConfig(const std::string& text, Config* out, std::string* error) {
    Config cfg;
    CameraSpec cur;
    bool inCamera = false;
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;

    auto fail = [&](const std::string& why) {
        if (error) *error = "line " + std::to_string(lineNo) + ": " + why;
        return false;
    };

    while (std::getline(in, line)) {
        ++lineNo;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ls(line);
        std::vector<std::string> tok;
        for (std::string t; ls >> t;) tok.push_back(t);
        if (tok.empty()) continue;
        const std::string& key = tok[0];

        if (!inCamera) {
            if (key != "camera" || tok.size() != 2) return fail("expected \"camera <id>\"");
            uint32_t id;
            if (!parseUint(tok[1], 99, &id)) return fail("bad camera id");
            if (cfg.find(static_cast<int>(id))) return fail("duplicate camera id");
            cur = CameraSpec();
            cur.id = static_cast<int>(id);
            inCamera = true;
            continue;
        }

        if (key == "model") {
            if (tok.size() < 2) return fail("model needs a value");
            std::string m = tok[1];
            for (size_t i = 2; i < tok.size(); ++i) m += " " + tok[i];
            cur.model = m;
            continue;
        }
        if (key == "end") {
            if (tok.size() != 1) return fail("end takes no value");
            if (cur.mediaDriver.empty()) return fail("camera without media");
            if (cur.video.empty()) return fail("camera without video");
            if (cur.pixelFormat == 0) return fail("camera without pixel");
            if (cur.modes.empty()) return fail("camera without mode");
            bool hasFmt = false;
            for (const auto& s : cur.steps)
                if (s.kind == Step::Kind::Format) hasFmt = true;
            if (hasFmt && cur.mbusCode == 0) return fail("fmt step without mbus");
            if (!cur.focus.empty() && cur.minFocusDistance <= 0.f)
                return fail("focus without min_focus");
            cfg.cameras.push_back(cur);
            inCamera = false;
            continue;
        }

        if (key == "mode") {
            // mode WxH sensor WxH fps N
            if (tok.size() != 6 || tok[2] != "sensor" || tok[4] != "fps")
                return fail("expected \"mode WxH sensor WxH fps N\"");
            Mode m;
            if (!parseSize(tok[1], &m.width, &m.height)) return fail("bad mode size");
            if (!parseSize(tok[3], &m.sensorWidth, &m.sensorHeight)) return fail("bad sensor size");
            if (!parseUint(tok[5], 240, &m.fps) || m.fps == 0) return fail("bad fps");
            for (const auto& o : cur.modes)
                if (o.width == m.width && o.height == m.height) return fail("duplicate mode");
            cur.modes.push_back(m);
            continue;
        }
        if (key == "link") {
            PadRef a, b;
            if (tok.size() != 3 || !parsePadRef(tok[1], &a) || !parsePadRef(tok[2], &b))
                return fail("expected \"link <src:pad> <sink:pad>\"");
            cur.links.emplace_back(a, b);
            continue;
        }
        if (key == "fmt" || key == "compose" || key == "crop") {
            Step s;
            s.kind = key == "fmt"       ? Step::Kind::Format
                     : key == "compose" ? Step::Kind::Compose
                                        : Step::Kind::Crop;
            if (tok.size() != 3 || !parsePadRef(tok[1], &s.pad) || !parseStepSize(tok[2], &s.size))
                return fail("expected \"" + key + " <entity:pad> sensor|output\"");
            cur.steps.push_back(s);
            continue;
        }

        if (tok.size() != 2) return fail("\"" + key + "\" takes one value");
        const std::string& v = tok[1];
        if (key == "facing") {
            if (v == "back") cur.facing = Facing::Back;
            else if (v == "front") cur.facing = Facing::Front;
            else return fail("facing must be back or front");
        } else if (key == "orientation") {
            uint32_t o;
            if (!parseUint(v, 270, &o) || o % 90 != 0) return fail("orientation must be 0/90/180/270");
            cur.orientation = static_cast<int>(o);
        } else if (key == "level") {
            if (v == "limited") cur.level = Level::Limited;
            else if (v == "external") cur.level = Level::External;
            else return fail("level must be limited or external");
        } else if (key == "media") {
            cur.mediaDriver = v;
        } else if (key == "video") {
            cur.video = v;
        } else if (key == "pixel") {
            cur.pixelFormat = fourccFromString(v);
            if (cur.pixelFormat == 0) return fail("pixel must be a fourcc");
        } else if (key == "mbus") {
            cur.mbusCode = mbusCodeFromString(v);
            if (cur.mbusCode == 0) return fail("unknown mbus code");
        } else if (key == "focus") {
            cur.focus = v;
        } else if (key == "min_focus") {
            char* end = nullptr;
            float f = std::strtof(v.c_str(), &end);
            if (end == nullptr || *end != '\0' || !(f > 0.f) || f > 100.f)
                return fail("bad min_focus");
            cur.minFocusDistance = f;
        } else {
            return fail("unknown directive \"" + key + "\"");
        }
    }
    if (inCamera) return fail("missing end");
    if (cfg.cameras.empty()) return fail("no camera");
    *out = cfg;
    return true;
}

}  // namespace theseus::camera
