// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: the description of the built-in cameras
// (/vendor/etc/theseus_camera.conf).  Each camera is a media controller
// pipeline: which links to enable, which pad formats to set for a mode, and
// which video node delivers the frames.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace theseus::camera {

// An entity pad.  The entity is matched by name; a name ending in '*'
// matches by prefix (I2C sensor names carry the bus number, which is not
// stable across kernels).
struct PadRef {
    std::string entity;
    uint16_t pad = 0;
};

// One media controller step done for every mode, in file order.
struct Step {
    enum class Kind { Format, Compose, Crop };
    enum class Size { Sensor, Output };
    Kind kind = Kind::Format;
    PadRef pad;
    Size size = Size::Sensor;
};

struct Mode {
    uint32_t width = 0;         // frames on the video node
    uint32_t height = 0;
    uint32_t sensorWidth = 0;   // the size the steps program into the pipeline
    uint32_t sensorHeight = 0;
    uint32_t fps = 0;           // nominal; the sensor's auto exposure may run slower
};

// A still capture size: the sensor delivers a compressed frame (JPEG) of exactly this size, the
// steps program it into every pad (sensor and output sizes are the same).
struct StillSize {
    uint32_t width = 0;
    uint32_t height = 0;
};

enum class Facing { Back, Front };
enum class Level { Limited, External };

struct CameraSpec {
    int id = -1;
    Facing facing = Facing::Back;
    int orientation = 0;            // android.sensor.orientation
    Level level = Level::Limited;   // android.info.supportedHardwareLevel
    std::string mediaDriver;        // media_device_info.driver
    std::string video;              // the capture video node's entity
    uint32_t pixelFormat = 0;       // V4L2 fourcc on the video node
    uint32_t mbusCode = 0;          // media bus code for Format steps
    std::vector<std::pair<PadRef, PadRef>> links;   // source, sink
    std::vector<Step> steps;
    std::vector<Mode> modes;
    uint32_t fixedFps = 0;          // also offer the fixed fps range [N,N] (0 = none)
    std::vector<StillSize> stills;  // still capture sizes ("" = stills come from preview frames)
    uint32_t stillPixelFormat = 0;  // V4L2 fourcc on the video node for stills (JPEG)
    uint32_t stillMbusCode = 0;     // media bus code for "fmt" steps in still capture
    std::string focus;              // entity with the V4L2 auto focus controls ("" = fixed focus)
    float minFocusDistance = 0.f;   // diopters, android.lens.info.minimumFocusDistance
    std::string model;              // EXIF model
    // android.hardware.camera.common.CameraResourceCost: cameraserver lets cameras be open at the
    // same time (for one app, or for several) only while their costs add up to at most 100 and none
    // lists another as conflicting.
    uint32_t resourceCost = 100;
    std::vector<int> conflicts;     // camera ids that cannot be open together with this one
};

struct Config {
    std::vector<CameraSpec> cameras;
    const CameraSpec* find(int id) const;
};

// Parses the configuration text.  On error returns false and sets *error to
// "line N: reason".
bool parseConfig(const std::string& text, Config* out, std::string* error);

// The sets of (two or more) camera ids that can stream at the same time: no member lists another
// as conflicting (ICameraProvider.getConcurrentCameraIds).  The costs do not decide this: per the
// provider interface, a set that runs together only with the mandatory stream combinations must
// have costs adding up to more than 100, so that cameraserver still arbitrates between apps.
std::vector<std::vector<int>> concurrentCombinations(const Config& cfg);

// Parses "ENTITY:PAD"; the entity may end in '*'.
bool parsePadRef(const std::string& token, PadRef* out);

// Fourcc from four characters ("YUYV"); 0 if the token is not four characters.
uint32_t fourccFromString(const std::string& s);

// Media bus code from a name ("VYUY8_2X8") or a number ("0x2007"); 0 if unknown.
uint32_t mbusCodeFromString(const std::string& s);

}  // namespace theseus::camera
