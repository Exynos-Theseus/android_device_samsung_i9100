// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Unit tests of the camera core against fake_kernel.h.
// usage: test_core <path to theseus_camera.conf>

#include <errno.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "fake_kernel.h"
#include "jpeg_sample.h"
#include "theseus/camera/autofocus.h"
#include "theseus/camera/camera.h"
#include "theseus/camera/capture.h"
#include "theseus/camera/config.h"
#include "theseus/camera/jpeg.h"
#include "theseus/camera/media.h"
#include "theseus/camera/still.h"

using namespace theseus::camera;

static int gChecks = 0, gFails = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++gChecks;                                                            \
        if (!(c)) {                                                           \
            ++gFails;                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
        }                                                                     \
    } while (0)

static std::string gConfText;

static Config shipped() {
    Config c;
    std::string err;
    bool ok = parseConfig(gConfText, &c, &err);
    if (!ok) std::fprintf(stderr, "shipped config: %s\n", err.c_str());
    return c;
}

static const char* kMinimal =
        "camera 0\n media m\n video v\n pixel YUYV\n mode 640x480 sensor 640x480 fps 30\nend\n";

static bool parses(const std::string& t, std::string* err = nullptr) {
    Config c;
    std::string e;
    bool ok = parseConfig(t, &c, &e);
    if (err) *err = e;
    return ok;
}

static void testConfig() {
    Config c = shipped();
    CHECK(c.cameras.size() == 2);
    const CameraSpec* r = c.find(0);
    const CameraSpec* f = c.find(1);
    CHECK(r && f && !c.find(2));
    if (!r || !f) return;
    CHECK(r->facing == Facing::Back && f->facing == Facing::Front);
    CHECK(r->orientation == 90 && f->orientation == 270);
    CHECK(r->level == Level::Limited);
    CHECK(r->pixelFormat == V4L2_PIX_FMT_YUYV && r->mbusCode == 0x2007);
    CHECK(r->video == "fimc.0.capture" && f->video == "fimc.1.capture");
    CHECK(r->modes.size() == 4 && f->modes.size() == 3);
    CHECK(r->focus == "M5MOLS" && f->focus.empty());
    CHECK(r->minFocusDistance == 10.f);
    // Only the rear camera holds a fixed rate (the front runs at 10-15 fps).
    CHECK(r->fixedFps == 30 && f->fixedFps == 0);
    CHECK(r->model == "GT-I9100 rear (M-5MOLS)");
    CHECK(f->steps.size() == 4 && f->steps[0].kind == Step::Kind::Compose);
    CHECK(f->steps[1].kind == Step::Kind::Crop && f->steps[1].pad.pad == 1);
    CHECK(f->steps[0].pad.entity == "S5K5BAF-ISP*" && f->steps[0].pad.pad == 0);
    // No mode above what the sensors run at a usable rate.
    for (const auto& m : r->modes) CHECK(m.width <= 1920 && m.height <= 1080);

    CHECK(parses(kMinimal));
    std::string e;
    CHECK(!parses("", &e) && e.find("no camera") != std::string::npos);
    CHECK(!parses("facing back\n", &e) && e.rfind("line 1:", 0) == 0);
    CHECK(!parses("camera 0\n media m\n", &e) && e.find("missing end") != std::string::npos);
    std::string base(kMinimal);
    auto with = [&](const std::string& line) {
        std::string t = base;
        t.insert(t.find("end\n"), line + "\n");
        return t;
    };
    CHECK(!parses(with("facing up")));
    CHECK(!parses(with("orientation 45")));
    CHECK(!parses(with("orientation 360")));
    CHECK(!parses(with("level full")));
    CHECK(!parses(with("pixel YUY")));
    CHECK(!parses(with("mbus FOO")));
    CHECK(!parses(with("mbus 0x0")));
    CHECK(!parses(with("mbus 0x10000")));
    CHECK(!parses(with("fmt A:0 sensor")));             // fmt without mbus
    CHECK(parses(with("mbus 0x2007\n fmt A:0 sensor")));
    CHECK(!parses(with("mbus 0x2007\n fmt A:0 big")));
    CHECK(parses(with("crop A:1 output")) && !parses(with("crop A:1")));
    CHECK(!parses(with("mbus 0x2007\n fmt A sensor")));
    CHECK(!parses(with("link A:0")));
    CHECK(!parses(with("link A:0 B:x")));
    CHECK(!parses(with("link *:0 B:0")));
    CHECK(!parses(with("link A*B:0 B:0")));
    CHECK(!parses(with("mode 640x480 sensor 640x480 fps 30")));   // duplicate
    CHECK(!parses(with("mode 641x480 sensor 640x480 fps 30")));
    CHECK(!parses(with("mode 0x480 sensor 640x480 fps 30")));
    CHECK(!parses(with("mode 320x240 sensor 640x480 fps 0")));
    CHECK(!parses(with("mode 320x240 sensor 640x480 fps 241")));
    CHECK(!parses(with("mode 320x240 sensor 640x480 rate 30")));
    CHECK(parses(with("mode 320x240 sensor 640x480 fps 240")));
    CHECK(parses(with("fixed_fps 30")));                 // the fps of the 640x480 mode
    CHECK(!parses(with("fixed_fps 15")));                // no mode runs at 15 fps
    CHECK(!parses(with("fixed_fps 0")));
    CHECK(!parses(with("fixed_fps 241")));
    CHECK(!parses(with("fixed_fps x")));
    CHECK(!parses(with("focus M")));                     // without min_focus
    CHECK(parses(with("focus M\n min_focus 5.5")));
    CHECK(!parses(with("min_focus 0")));
    CHECK(!parses(with("min_focus 1x")));
    CHECK(!parses(with("model")));
    CHECK(!parses(with("frobnicate 1")));
    CHECK(!parses(with("media")));
    CHECK(!parses(base + base));                         // duplicate id
    CHECK(!parses("camera 100\nend\n"));
    CHECK(!parses("camera 0\n video v\n pixel YUYV\n mode 2x2 sensor 2x2 fps 1\nend\n"));
    CHECK(!parses("camera 0\n media m\n pixel YUYV\n mode 2x2 sensor 2x2 fps 1\nend\n"));
    CHECK(!parses("camera 0\n media m\n video v\n mode 2x2 sensor 2x2 fps 1\nend\n"));
    CHECK(!parses("camera 0\n media m\n video v\n pixel YUYV\nend\n"));
    CHECK(!parses("camera 0\n media m\n video v\n pixel YUYV\n mode 2x2 sensor 2x2 fps 1\nend x\n"));
    CHECK(parses("# c\n\ncamera 7 # x\n media m\n video v\n pixel YUYV\n"
                 " mode 2x2 sensor 2x2 fps 1\nend\n"));

    PadRef p;
    CHECK(parsePadRef("S5K5BAF-ISP*:1", &p) && p.entity == "S5K5BAF-ISP*" && p.pad == 1);
    CHECK(parsePadRef("a:b:2", &p) && p.entity == "a:b" && p.pad == 2);
    CHECK(!parsePadRef(":1", &p) && !parsePadRef("a:", &p) && !parsePadRef("a:70000", &p));
    CHECK(fourccFromString("YUYV") == V4L2_PIX_FMT_YUYV && fourccFromString("YUYVX") == 0);
    CHECK(mbusCodeFromString("UYVY8_2X8") == 0x2006 && mbusCodeFromString("YVYU8_2X8") == 0x2009);
    CHECK(mbusCodeFromString("YUYV8_2X8") == 0x2008 && mbusCodeFromString("0x200a") == 0x200a);
    CHECK(mbusCodeFromString("0x20zz") == 0 && mbusCodeFromString("0x") == 0);
}

static void testMedia() {
    fake::Kernel k;
    MediaDevice m(k);
    CHECK(m.open("nope") == -ENODEV);
    CHECK(m.open("s5p-fimc-md") == 0);
    CHECK(m.path() == "/dev/media0");
    CHECK(m.entities().size() == 9);
    CHECK(m.links().size() == 9);
    const MediaEntity* e = m.find("M5MOLS");
    CHECK(e && e->devnode == "/dev/v4l-subdev6" && e->pads == 1);
    e = m.find("fimc.1.capture");
    CHECK(e && e->devnode == "/dev/video3");
    CHECK(m.find("S5K5BAF-ISP*") && m.find("S5K5BAF-ISP*")->id == 23);
    CHECK(m.find("S5K5BAF*") == nullptr);   // ambiguous
    CHECK(m.find("*") == nullptr && m.find("") == nullptr && m.find("M5MOL") == nullptr);

    // Route CSIS1 into FIMC0: the CSIS0 link is disabled first.
    CHECK(m.enableLink({"s5p-mipi-csis.1", 1}, {"FIMC.0", 0}) == 0);
    int off = k.logIndex("link 17:1->1:0 off");
    int on = k.logIndex("link 20:1->1:0 on");
    CHECK(off >= 0 && on > off);
    // The cached links follow.
    bool en = false;
    for (const auto& l : m.links())
        if (l.sourceEntity == 20 && l.sinkEntity == 1) en = l.flags & MEDIA_LNK_FL_ENABLED;
    CHECK(en);
    // Enabling an enabled link changes nothing.
    size_t before = k.log.size();
    CHECK(m.enableLink({"s5p-mipi-csis.1", 1}, {"FIMC.0", 0}) == 0);
    CHECK(k.log.size() == before);
    CHECK(m.enableLink({"M5MOLS", 0}, {"s5p-mipi-csis.0", 0}) == 0);   // immutable, enabled
    CHECK(m.enableLink({"M5MOLS", 0}, {"FIMC.0", 0}) == -ENOENT);
    CHECK(m.enableLink({"nobody", 0}, {"FIMC.0", 0}) == -ENOENT);
    CHECK(m.enableLink({"s5p-mipi-csis.0", 0}, {"FIMC.0", 0}) == -ENOENT);   // wrong pad
    m.close();
    CHECK(k.open_.empty());

    // An immutable enabled link into the sink pad cannot be displaced.
    fake::Kernel k2;
    k2.links.push_back({30, 0, 20, 0, 0});
    MediaDevice m2(k2);
    CHECK(m2.open("s5p-fimc-md") == 0);
    CHECK(m2.enableLink({"M5MOLS", 0}, {"s5p-mipi-csis.1", 0}) == -EBUSY);

    // Errors from the kernel are passed on and nothing stays open.
    for (int at = 0; at < 14; ++at) {
        fake::Kernel kf;
        kf.secondMedia = false;
        kf.failIoctlAt = at;
        MediaDevice mf(kf);
        int r = mf.open("s5p-fimc-md");
        CHECK(r == -EIO || r == -ENODEV);
        CHECK(kf.open_.empty());
    }
}

static void stream(fake::Kernel& k, Camera& cam, const Mode& m, int frames) {
    Capture cap(k);
    CHECK(cap.open(cam.videoPath()) == 0);
    CHECK(cap.multiplanar() == k.mplane);
    StreamFormat sf;
    CHECK(cap.setFormat(cam.spec().pixelFormat, m.width, m.height, &sf) == 0);
    CHECK(sf.bytesPerLine == m.width * 2 && sf.sizeImage == m.width * m.height * 2);
    CHECK(cap.setFrameRate(m.fps) == -EINVAL);   // FIMC: not supported, not fatal
    uint32_t n = 0;
    CHECK(cap.requestBuffers(4, &n) == 0 && n == 4);
    for (uint32_t i = 0; i < n; ++i) {
        BufferInfo bi;
        CHECK(cap.queryBuffer(i, &bi) == 0 && bi.length >= sf.sizeImage &&
              bi.offset == i * 0x100000u);
        CHECK(cap.queue(i) == 0);
    }
    CHECK(cap.queryBuffer(n, nullptr) == -EINVAL);
    CHECK(cap.streamOn() == 0);
    int64_t first = 0;
    for (int i = 0; i < frames; ++i) {
        Dequeued d;
        CHECK(cap.dequeue(&d) == 0);
        CHECK(d.index == static_cast<uint32_t>(i) % n);
        CHECK(d.bytesUsed == sf.sizeImage && d.monotonic && !d.error);
        if (i == 0) first = d.timestampNs;
        CHECK(d.timestampNs % 1000000000LL == 5000);
        CHECK(d.timestampNs == first + static_cast<int64_t>(i) * 1000000000LL);
        CHECK(cap.queue(d.index) == 0);
    }
    CHECK(cap.streamOff() == 0);
    CHECK(cap.requestBuffers(0, nullptr) == 0 && cap.bufferCount() == 0);
}

static void testCameras(bool mplane) {
    Config c = shipped();
    for (const auto& spec : c.cameras) {
        fake::Kernel k;
        k.mplane = mplane;
        Camera cam(k, spec);
        CHECK(cam.videoPath().empty());
        CHECK(cam.configure(spec.modes[0]) == -EBADF);
        CHECK(cam.prepare() == 0);
        CHECK(cam.videoPath() == (spec.id == 0 ? "/dev/video1" : "/dev/video3"));
        for (const auto& m : spec.modes) {
            const Mode* fm = cam.findMode(m.width, m.height);
            CHECK(fm && fm->sensorWidth == m.sensorWidth && fm->fps == m.fps);
            CHECK(cam.configure(m) == 0);
            stream(k, cam, m, 6);
        }
        CHECK(cam.findMode(1, 1) == nullptr);
        Mode bogus{2, 2, 2, 2, 1};
        CHECK(cam.configure(bogus) == -EINVAL);
        cam.release();
        CHECK(k.open_.empty());
    }
}

// Without the steps the kernel refuses to stream (EPIPE): the model is strict
// enough that the tests would catch a missing step.
static void testMissingStepFails() {
    Config c = shipped();
    CameraSpec spec = *c.find(0);
    spec.steps.pop_back();   // no FIMC.0:0 format
    fake::Kernel k;
    Camera cam(k, spec);
    CHECK(cam.prepare() == 0);
    CHECK(cam.configure(spec.modes[0]) == 0);
    Capture cap(k);
    CHECK(cap.open(cam.videoPath()) == 0);
    CHECK(cap.setFormat(spec.pixelFormat, 640, 480, nullptr) == 0);
    CHECK(cap.requestBuffers(2, nullptr) == 0);
    CHECK(cap.queue(0) == 0);
    CHECK(cap.streamOn() == -EPIPE);
}

// On the phone, compose alone left the S5K5BAF source at 640x480 after
// a 640x480 stream, and 1600x1200 then failed with EPIPE.
static void testFrontNeedsCrop() {
    Config c = shipped();
    CameraSpec spec = *c.find(1);
    spec.steps.erase(spec.steps.begin() + 1);   // no crop step
    fake::Kernel k;
    Camera cam(k, spec);
    CHECK(cam.prepare() == 0);
    CHECK(cam.configure(spec.modes[0]) == 0);
    stream(k, cam, spec.modes[0], 2);
    CHECK(cam.configure(spec.modes[2]) == 0);
    Capture cap(k);
    CHECK(cap.open(cam.videoPath()) == 0);
    CHECK(cap.setFormat(spec.pixelFormat, 1600, 1200, nullptr) == 0);
    CHECK(cap.requestBuffers(2, nullptr) == 0);
    CHECK(cap.streamOn() == -EPIPE);
}

static void testDriverAdjusts() {
    Config c = shipped();
    CameraSpec spec = *c.find(0);
    spec.modes.push_back({1024, 768, 1024, 768, 30});   // not an M-5MOLS size
    fake::Kernel k;
    Camera cam(k, spec);
    CHECK(cam.prepare() == 0);
    CHECK(cam.configure(spec.modes.back()) == -EINVAL);
    spec = *c.find(0);
    spec.mbusCode = 0x2008;   // the driver answers VYUY
    fake::Kernel k2;
    Camera cam2(k2, spec);
    CHECK(cam2.prepare() == 0);
    CHECK(cam2.configure(spec.modes[0]) == -EINVAL);
    // ISP compose larger than the array
    spec = *c.find(1);
    spec.modes.push_back({2048, 1536, 2048, 1536, 15});
    fake::Kernel k3;
    Camera cam3(k3, spec);
    CHECK(cam3.prepare() == 0);
    CHECK(cam3.configure(spec.modes.back()) == -EINVAL);
}

static void testPrepareErrors() {
    Config c = shipped();
    {   // a missing sensor (module not loaded): nothing is changed
        fake::Kernel k;
        k.entities.pop_back();
        k.links.pop_back();
        Camera cam(k, *c.find(0));
        CHECK(cam.probe() == -ENOENT);
        CHECK(cam.prepare() == -ENOENT);
        CHECK(!cam.prepared() && k.open_.empty());
        for (const auto& l : k.log) CHECK(l.rfind("link", 0) != 0);
    }
    {
        fake::Kernel k;
        k.driver = "other";
        Camera cam(k, *c.find(0));
        CHECK(cam.prepare() == -ENODEV);
    }
    {   // a step on a pad the entity does not have
        CameraSpec s = *c.find(0);
        s.steps.push_back({Step::Kind::Format, {"M5MOLS", 1}, Step::Size::Sensor});
        fake::Kernel k;
        Camera cam(k, s);
        CHECK(cam.prepare() == -ENOENT);
    }
    {   // focus entity missing
        CameraSpec s = *c.find(1);
        s.focus = "AF";
        fake::Kernel k;
        Camera cam(k, s);
        CHECK(cam.prepare() == -ENOENT);
    }
    {   // link to an entity that does not exist
        CameraSpec s = *c.find(1);
        s.links.push_back({{"x", 0}, {"FIMC.1", 0}});
        fake::Kernel k;
        Camera cam(k, s);
        CHECK(cam.prepare() == -ENOENT);
    }
    // Every ioctl failure surfaces and leaves nothing open.
    for (int at = 0; at < 40; ++at) {
        fake::Kernel k;
        k.secondMedia = false;
        k.failIoctlAt = at;
        Camera cam(k, *c.find(1));
        int r = cam.prepare();
        if (r == 0) r = cam.configure(c.find(1)->modes[1]);
        CHECK(r == 0 || r == -EIO || r == -ENODEV);
        cam.release();
        CHECK(k.open_.empty());
    }
}

// The rear camera routed through FIMC1 and the front through FIMC0 (the
// other way round from the defaults): links are switched, streaming works.
// probe() changes nothing and leaves nothing open.
static void testProbe() {
    Config c = shipped();
    for (const auto& spec : c.cameras) {
        fake::Kernel k;
        k.links[2].flags &= ~MEDIA_LNK_FL_ENABLED;   // CSIS0 -> FIMC0 off
        k.links[5].flags &= ~MEDIA_LNK_FL_ENABLED;   // CSIS1 -> FIMC1 off
        Camera cam(k, spec);
        CHECK(cam.probe() == 0);
        CHECK(!cam.prepared() && k.open_.empty() && cam.videoPath().empty());
        for (const auto& l : k.log) CHECK(l.rfind("link", 0) != 0 && l.rfind("fmt", 0) != 0);
        CHECK(!(k.links[2].flags & MEDIA_LNK_FL_ENABLED) && !(k.links[5].flags & MEDIA_LNK_FL_ENABLED));
        CHECK(cam.prepare() == 0);   // prepare enables the link
        CHECK(k.links[spec.id == 0 ? 2 : 5].flags & MEDIA_LNK_FL_ENABLED);
    }
    fake::Kernel k;
    k.driver = "x";
    Camera cam(k, *c.find(1));
    CHECK(cam.probe() == -ENODEV && k.open_.empty());
}

static void testRerouting() {
    Config c = shipped();
    CameraSpec r = *c.find(0);
    r.video = "fimc.1.capture";
    r.links = {{{"s5p-mipi-csis.0", 1}, {"FIMC.1", 0}}};
    r.steps.back().pad.entity = "FIMC.1";
    fake::Kernel k;
    Camera cam(k, r);
    CHECK(cam.prepare() == 0);
    CHECK(k.logIndex("link 20:1->9:0 off") >= 0 && k.logIndex("link 17:1->9:0 on") >= 0);
    CHECK(cam.videoPath() == "/dev/video3");
    CHECK(cam.configure(r.modes[1]) == 0);
    stream(k, cam, r.modes[1], 3);
}

// Only links into the same sink *pad* are switched off, and the link to enable is chosen by pad
// too: FIMC has a second sink pad (FIFO) whose links must be left alone.
static void testOtherSinkPad() {
    Config c = shipped();
    fake::Kernel k;
    for (auto& l : k.links)
        if (l.src == 17 && l.sink == 1 && l.sinkPad == 0) l.flags &= ~MEDIA_LNK_FL_ENABLED;
    k.links.push_back(fake::Link{17, 1, 1, 1, MEDIA_LNK_FL_ENABLED});
    Camera cam(k, *c.find(0));
    CHECK(cam.prepare() == 0);
    CHECK(k.logIndex("link 17:1->1:1 off") < 0);
    for (const auto& l : k.links) {
        if (l.src != 17 || l.sink != 1) continue;
        CHECK(l.flags & MEDIA_LNK_FL_ENABLED);   // pad 0 switched on, pad 1 left on
    }
    CHECK(k.logIndex("link 17:1->1:0 on") >= 0);
}

static int countLog(const fake::Kernel& k, const std::string& s) {
    int n = 0;
    for (const auto& l : k.log) n += l == s;
    return n;
}
static const std::string kCtrlStart = "ctrl " + std::to_string(V4L2_CID_AUTO_FOCUS_START - V4L2_CID_CAMERA_CLASS_BASE);
static const std::string kCtrlStop = "ctrl " + std::to_string(V4L2_CID_AUTO_FOCUS_STOP - V4L2_CID_CAMERA_CLASS_BASE);

// android.control.afState for AF_MODE_AUTO / OFF (camera2 state machine) on the M-5MOLS model.
static void testAutoFocusStates() {
    Config c = shipped();
    using S = AfState;
    const AfMode A = AfMode::Auto;
    const AfTrigger I = AfTrigger::Idle, St = AfTrigger::Start, Ca = AfTrigger::Cancel;
    {
        fake::Kernel k;
        Camera cam(k, *c.find(0));
        CHECK(cam.prepare() == 0);
        AutoFocus af(&cam);
        CHECK(af.update(A, I, 0) == S::Inactive);
        CHECK(countLog(k, kCtrlStart) == 0);
        // START: scanning; the sensor has not moved the lens yet (idle) and a "reached" left over
        // from the previous scan is not believed until the sensor was busy or 300 ms passed.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_REACHED;
        CHECK(af.update(A, St, 1000) == S::ActiveScan);
        CHECK(countLog(k, kCtrlStart) == 1 && af.scanning());
        CHECK(af.update(A, I, 1100) == S::ActiveScan);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY;
        CHECK(af.update(A, I, 1150) == S::ActiveScan);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_REACHED;
        CHECK(af.update(A, I, 1200) == S::FocusedLocked);
        CHECK(!af.scanning());
        // Locked: whatever the sensor reports now, the state holds until a trigger.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_IDLE;
        CHECK(af.update(A, I, 1300) == S::FocusedLocked);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY;
        CHECK(af.update(A, I, 9000) == S::FocusedLocked);
        CHECK(countLog(k, kCtrlStop) == 0);   // a finished scan is not stopped (lens stays)
        // START while locked: a new scan.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_IDLE;
        CHECK(af.update(A, St, 10000) == S::ActiveScan);
        CHECK(countLog(k, kCtrlStart) == 2 && countLog(k, kCtrlStop) == 0);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_FAILED;
        CHECK(af.update(A, I, 10100) == S::ActiveScan);      // not settled, no busy seen
        CHECK(af.update(A, I, 10300) == S::NotFocusedLocked);  // settled
        CHECK(af.update(A, I, 10400) == S::NotFocusedLocked);
        // CANCEL from a locked state: inactive; nothing to stop.
        CHECK(af.update(A, Ca, 10500) == S::Inactive);
        CHECK(countLog(k, kCtrlStop) == 0);
        CHECK(af.update(A, I, 10600) == S::Inactive);
        // CANCEL during a scan stops the sensor's scan.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY;
        CHECK(af.update(A, St, 11000) == S::ActiveScan);
        CHECK(af.update(A, Ca, 11050) == S::Inactive);
        CHECK(countLog(k, kCtrlStop) == 1 && !af.scanning());
        // START during a scan: stop, then start again.
        CHECK(af.update(A, St, 12000) == S::ActiveScan);
        CHECK(af.update(A, St, 12100) == S::ActiveScan);
        CHECK(countLog(k, kCtrlStop) == 2 && countLog(k, kCtrlStart) == 5);
        // A scan that stays busy is ended after 5 s and reported as not focused.
        CHECK(af.update(A, I, 12100 + AutoFocus::kScanTimeoutMs - 1) == S::ActiveScan);
        CHECK(af.update(A, I, 12100 + AutoFocus::kScanTimeoutMs) == S::NotFocusedLocked);
        CHECK(countLog(k, kCtrlStop) == 3);
        // ... and one that never leaves idle, too.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_IDLE;
        CHECK(af.update(A, St, 20000) == S::ActiveScan);
        CHECK(af.update(A, I, 24999) == S::ActiveScan);
        CHECK(af.update(A, I, 25000) == S::NotFocusedLocked);
        CHECK(countLog(k, kCtrlStop) == 4);
        // AF_MODE_OFF: inactive, a running scan is stopped, triggers are ignored.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY;
        CHECK(af.update(A, St, 30000) == S::ActiveScan);
        int starts = countLog(k, kCtrlStart);
        CHECK(af.update(AfMode::Off, I, 30100) == S::Inactive);
        CHECK(countLog(k, kCtrlStop) == 5);
        CHECK(af.update(AfMode::Off, St, 30200) == S::Inactive);
        CHECK(countLog(k, kCtrlStart) == starts);
        // reset() (session closing) stops a scan.
        CHECK(af.update(A, St, 31000) == S::ActiveScan);
        af.reset();
        CHECK(af.state() == S::Inactive && countLog(k, kCtrlStop) == 6);
        af.reset();   // nothing running: no second stop
        CHECK(countLog(k, kCtrlStop) == 6);
        // The sensor refuses to start (e.g. not streaming): not focused, nothing polled.
        k.afStartError = -EBUSY;
        CHECK(af.update(A, St, 32000) == S::NotFocusedLocked);
        CHECK(!af.scanning());
        k.afStartError = 0;
        // The status cannot be read: treated as a failed scan once settled.
        k.afStatusError = -EIO;
        CHECK(af.update(A, St, 33000) == S::ActiveScan);
        CHECK(af.update(A, I, 33300) == S::NotFocusedLocked);
        k.afStatusError = 0;
        // The time going backwards does not end a scan early.
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY;
        CHECK(af.update(A, St, 40000) == S::ActiveScan);
        CHECK(af.update(A, I, 100) == S::ActiveScan);
    }
    {
        // Fixed focus (front): OFF is inactive; AUTO gets the AOSP fake lock; the sensor is never
        // asked to focus.
        fake::Kernel k;
        k.afControls = false;
        Camera cam(k, *c.find(1));
        CHECK(cam.prepare() == 0);
        AutoFocus af(&cam);
        CHECK(af.update(AfMode::Off, St, 0) == S::Inactive);
        CHECK(af.update(A, I, 10) == S::Inactive);
        CHECK(af.update(A, St, 20) == S::FocusedLocked);
        CHECK(af.update(A, I, 30) == S::FocusedLocked);
        CHECK(af.update(A, Ca, 40) == S::Inactive);
        CHECK(af.update(A, St, 50) == S::FocusedLocked);
        CHECK(af.update(AfMode::Off, I, 60) == S::Inactive);
        CHECK(countLog(k, kCtrlStart) == 0 && countLog(k, kCtrlStop) == 0);
    }
    {
        AutoFocus af(nullptr);
        CHECK(af.update(A, St, 0) == S::FocusedLocked);
        af.reset();
        CHECK(af.state() == S::Inactive);
    }
    // The enum values are the camera_metadata_tags.h ones the HAL writes into results.
    CHECK(static_cast<int>(S::Inactive) == 0 && static_cast<int>(S::ActiveScan) == 3);
    CHECK(static_cast<int>(S::FocusedLocked) == 4 && static_cast<int>(S::NotFocusedLocked) == 5);
    CHECK(static_cast<int>(AfMode::Auto) == 1 && static_cast<int>(AfTrigger::Cancel) == 2);
}

// Resource cost and conflicts (cameras open at the same time), concurrent combinations.
static void testConcurrency() {
    Config c = shipped();
    CHECK(c.find(0)->resourceCost == 100 && c.find(1)->resourceCost == 100);
    CHECK(c.find(0)->conflicts == std::vector<int>{1} && c.find(1)->conflicts == std::vector<int>{0});
    CHECK(concurrentCombinations(c).empty());

    auto cam = [](int id, const std::string& extra) {
        return "camera " + std::to_string(id) +
               "\n media m\n video v\n pixel YUYV\n mode 640x480 sensor 640x480 fps 30\n" + extra +
               "end\n";
    };
    auto parsed = [](const std::string& t, Config* out, std::string* e = nullptr) {
        std::string err;
        bool ok = parseConfig(t, out, &err);
        if (e) *e = err;
        return ok;
    };
    Config x;
    std::string e;
    // No conflict: the two can stream together, whatever the costs (with 100 each, cameraserver
    // still lets only one app have them).
    CHECK(parsed(cam(0, "") + cam(1, ""), &x) && x.find(0)->resourceCost == 100);
    CHECK(x.find(0)->conflicts.empty());
    CHECK(concurrentCombinations(x) == (std::vector<std::vector<int>>{{0, 1}}));
    CHECK(parsed(cam(0, " cost 50\n") + cam(1, " cost 50\n"), &x));
    CHECK(concurrentCombinations(x) == (std::vector<std::vector<int>>{{0, 1}}));
    CHECK(parsed(cam(0, " cost 0\n") + cam(1, " cost 0\n"), &x));
    CHECK(x.find(0)->resourceCost == 0 && concurrentCombinations(x).size() == 1);
    // A conflict rules the pair out, whatever the costs.
    CHECK(parsed(cam(0, " cost 50\n conflict 1\n") + cam(1, " cost 50\n conflict 0\n"), &x));
    CHECK(concurrentCombinations(x).empty());
    // Three cameras: 1 and 2 conflict; 0 goes with either, never all three.
    CHECK(parsed(cam(0, " cost 40\n") + cam(1, " cost 30\n conflict 2\n") +
                         cam(2, " cost 30\n conflict 1\n"),
                 &x));
    CHECK(concurrentCombinations(x) == (std::vector<std::vector<int>>{{0, 1}, {0, 2}}));
    CHECK(parsed(cam(0, "") + cam(1, "") + cam(2, ""), &x));
    CHECK(concurrentCombinations(x).size() == 4);   // three pairs and all three
    CHECK(parsed(cam(0, ""), &x) && concurrentCombinations(x).empty());   // one camera

    CHECK(!parsed(cam(0, " cost 101\n"), &x, &e) && e.find("cost") != std::string::npos);
    CHECK(!parsed(cam(0, " cost -1\n"), &x));
    CHECK(!parsed(cam(0, " cost\n"), &x));
    CHECK(!parsed(cam(0, " conflict 0\n"), &x, &e) && e.find("itself") != std::string::npos);
    CHECK(!parsed(cam(0, " conflict 1\n conflict 1\n") + cam(1, " conflict 0\n"), &x, &e) &&
          e.find("duplicate") != std::string::npos);
    CHECK(!parsed(cam(0, " conflict 2\n") + cam(1, ""), &x, &e) &&
          e.find("unknown camera 2") != std::string::npos);
    CHECK(!parsed(cam(0, " conflict 1\n") + cam(1, ""), &x, &e) &&
          e.find("both ways") != std::string::npos);
    CHECK(!parsed(cam(0, " conflict x\n"), &x));
}

using Bytes = std::vector<uint8_t>;
static Bytes sample() { return Bytes(kSampleJpeg, kSampleJpeg + sizeof(kSampleJpeg)); }
static Bytes segment(uint8_t marker, const Bytes& body) {
    Bytes b{0xff, marker, static_cast<uint8_t>((body.size() + 2) >> 8),
            static_cast<uint8_t>((body.size() + 2) & 0xff)};
    b.insert(b.end(), body.begin(), body.end());
    return b;
}
static Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes o;
    for (const auto& p : parts) o.insert(o.end(), p.begin(), p.end());
    return o;
}
static size_t findBytes(const Bytes& hay, const Bytes& needle) {
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i)
        if (std::equal(needle.begin(), needle.end(), hay.begin() + static_cast<long>(i))) return i;
    return std::string::npos;
}
static size_t sosOffset(const Bytes& j) { return findBytes(j, Bytes{0xff, 0xda}); }

static void testJpeg() {
    const Bytes s = sample();
    const size_t L = s.size();
    CHECK(jpegLength(s.data(), L) == L);
    Bytes padded = s;
    padded.resize(L + 4096, 0);   // the rest of the ISP buffer
    CHECK(jpegLength(padded.data(), padded.size()) == L);
    CHECK(jpegLength(s.data(), L - 1) == 0);   // EOI cut
    CHECK(jpegLength(s.data(), L - 2) == 0);   // no EOI
    CHECK(jpegLength(s.data(), 300) == 0);     // a segment runs past the end
    CHECK(jpegLength(s.data() + 1, L - 1) == 0);
    CHECK(jpegLength(nullptr, 100) == 0 && jpegLength(s.data(), 3) == 0);

    // Synthetic streams: stuffing, restart markers and fill bytes do not end the scan.
    const Bytes soi{0xff, 0xd8}, eoi{0xff, 0xd9};
    const Bytes dqt = segment(0xdb, Bytes(5, 1));
    const Bytes sos = segment(0xda, Bytes{1, 1, 0, 0, 0x3f, 0});
    const Bytes scan{0x12, 0xff, 0x00, 0x34, 0xff, 0xd0, 0x56, 0xff, 0xff, 0xd1, 0x78, 0xff, 0x00};
    Bytes j = cat({soi, dqt, sos, scan, eoi});
    CHECK(jpegLength(j.data(), j.size()) == j.size());
    // Fill bytes before a marker.
    Bytes jf = cat({soi, Bytes{0xff}, dqt, sos, scan, eoi});
    CHECK(jpegLength(jf.data(), jf.size()) == jf.size());
    // Progressive: tables between scans, two scans.
    const Bytes dht = segment(0xc4, Bytes(7, 2));
    Bytes prog = cat({soi, segment(0xc2, Bytes(9, 3)), sos, scan, dht, sos, scan, eoi});
    CHECK(jpegLength(prog.data(), prog.size()) == prog.size());
    // Malformed.
    Bytes noScan = cat({soi, dqt, eoi});
    CHECK(jpegLength(noScan.data(), noScan.size()) == 0);
    Bytes shortLen = cat({soi, Bytes{0xff, 0xdb, 0x00, 0x01}, sos, scan, eoi});
    CHECK(jpegLength(shortLen.data(), shortLen.size()) == 0);
    Bytes zeroMarker = cat({soi, Bytes{0xff, 0x00}, sos, scan, eoi});
    CHECK(jpegLength(zeroMarker.data(), zeroMarker.size()) == 0);
    Bytes secondSoi = cat({soi, soi, sos, scan, eoi});
    CHECK(jpegLength(secondSoi.data(), secondSoi.size()) == 0);
    // ff 00 and a second SOI are not segments, even with a plausible length after them.
    Bytes zeroSeg = cat({soi, Bytes{0xff, 0x00, 0x00, 0x02}, sos, scan, eoi});
    CHECK(jpegLength(zeroSeg.data(), zeroSeg.size()) == 0);
    Bytes soiSeg = cat({soi, Bytes{0xff, 0xd8, 0x00, 0x02}, sos, scan, eoi});
    CHECK(jpegLength(soiSeg.data(), soiSeg.size()) == 0);
    Bytes unterminatedScan = cat({soi, sos, scan});
    CHECK(jpegLength(unterminatedScan.data(), unterminatedScan.size()) == 0);

    // An Exif APP1 whose thumbnail is a whole JPEG (with its own EOI): not the end of the image.
    Bytes oldExif{'E', 'x', 'i', 'f', 0, 0, 'O', 'L', 'D'};
    oldExif.insert(oldExif.end(), s.begin(), s.end());
    Bytes withExif = cat({soi, segment(0xe1, oldExif), Bytes(s.begin() + 2, s.end())});
    CHECK(jpegLength(withExif.data(), withExif.size()) == withExif.size());

    // jpegFind: garbage first (with an SOI that does not start a valid stream), then the image.
    Bytes buf(100, 0x55);
    buf[10] = 0xff, buf[11] = 0xd8, buf[12] = 0xff, buf[13] = 0x00;
    buf.insert(buf.end(), withExif.begin(), withExif.end());
    buf.resize(buf.size() + 500, 0);
    size_t off = 1, len = 1;
    CHECK(jpegFind(buf.data(), buf.size(), &off, &len) && off == 100 && len == withExif.size());
    CHECK(jpegFind(s.data(), L, &off, &len) && off == 0 && len == L);
    Bytes none(4096, 0);
    CHECK(!jpegFind(none.data(), none.size(), &off, &len));
    CHECK(!jpegFind(s.data(), L - 2, &off, &len));
    CHECK(!jpegFind(nullptr, 10, &off, &len));
    // Many bad candidates: gives up after 16 instead of walking the whole buffer for each.
    Bytes bad;
    for (int i = 0; i < 20; ++i) bad.insert(bad.end(), {0xff, 0xd8, 0xff, 0x00});
    bad.insert(bad.end(), s.begin(), s.end());
    CHECK(!jpegFind(bad.data(), bad.size(), &off, &len));
    Bytes fewBad;
    for (int i = 0; i < 15; ++i) fewBad.insert(fewBad.end(), {0xff, 0xd8, 0xff, 0x00});
    fewBad.insert(fewBad.end(), s.begin(), s.end());
    CHECK(jpegFind(fewBad.data(), fewBad.size(), &off, &len) && off == 60 && len == L);

    // jpegWithExif: our APP1 first, the ISP's APP0/APP1 gone, the rest (COM, tables, scan) kept.
    const Bytes exif{'E', 'x', 'i', 'f', 0, 0, 'N', 'E', 'W'};
    Bytes out{9};
    CHECK(jpegWithExif(withExif.data(), withExif.size() + 300, exif.data(), exif.size(), &out));
    CHECK(out.size() > 12 && out[0] == 0xff && out[1] == 0xd8 && out[2] == 0xff && out[3] == 0xe1);
    CHECK(out[4] == 0 && out[5] == exif.size() + 2);
    CHECK(std::equal(exif.begin(), exif.end(), out.begin() + 6));
    CHECK(findBytes(out, Bytes{'O', 'L', 'D'}) == std::string::npos);
    CHECK(findBytes(out, Bytes{'J', 'F', 'I', 'F'}) == std::string::npos);
    CHECK(findBytes(out, Bytes{0xff, 0xfe}) != std::string::npos);   // COM kept
    CHECK(jpegLength(out.data(), out.size()) == out.size());
    // From the first scan to EOI: byte for byte the original.
    CHECK(Bytes(out.begin() + static_cast<long>(sosOffset(out)), out.end()) ==
          Bytes(s.begin() + static_cast<long>(sosOffset(s)), s.end()));
    CHECK(out.size() == 6 + exif.size() + (L - 2 - 18));   // the sample's APP0 is 18 bytes
    // No Exif: the ISP headers are only removed.
    CHECK(jpegWithExif(s.data(), L, nullptr, 0, &out) && out.size() == L - 18);
    CHECK(out[2] == 0xff && out[3] == 0xfe);
    // Progressive: the tables between scans are kept.
    CHECK(jpegWithExif(prog.data(), prog.size(), exif.data(), exif.size(), &out));
    CHECK(out.size() == prog.size() + 4 + exif.size());
    // Limits and errors leave out untouched.
    Bytes big(65533, 1), tooBig(65534, 1);
    CHECK(jpegWithExif(s.data(), L, big.data(), big.size(), &out) && out.size() == L - 18 + 65537);
    Bytes keep{7};
    out = keep;
    CHECK(!jpegWithExif(s.data(), L, tooBig.data(), tooBig.size(), &out) && out == keep);
    CHECK(!jpegWithExif(s.data(), L, nullptr, 4, &out) && out == keep);
    CHECK(!jpegWithExif(s.data(), L - 2, exif.data(), exif.size(), &out) && out == keep);
    CHECK(!jpegWithExif(s.data(), L, exif.data(), exif.size(), nullptr));
}

static void testStillConfig() {
    Config c = shipped();
    const CameraSpec* r = c.find(0);
    const CameraSpec* f = c.find(1);
    CHECK(r->stills.size() == 8 && r->stillPixelFormat == V4L2_PIX_FMT_JPEG);
    CHECK(r->stillMbusCode == 0x4001 && mbusCodeFromString("JPEG_1X8") == 0x4001);
    CHECK(r->stills[0].width == 3264 && r->stills[0].height == 2448);
    CHECK(f->stills.empty() && f->stillPixelFormat == 0 && f->stillMbusCode == 0);
    std::string base(kMinimal);
    auto with = [&](const std::string& line) {
        std::string t = base;
        t.insert(t.find("end\n"), line + "\n");
        return t;
    };
    CHECK(parses(with("still_pixel JPEG\n still 1280x960")));
    CHECK(!parses(with("still_pixel JPEG\n still 640x480")));   // the mode's size
    CHECK(!parses(with("still 640x480")));                 // no still_pixel
    CHECK(!parses(with("still_pixel JPEG")));              // no still
    CHECK(!parses(with("still_mbus JPEG_1X8")));           // no still
    CHECK(!parses(with("still_pixel JPEG\n still 640x480\n still 640x480")));
    // A still that is also a preview mode.
    {
        std::string err;
        Config cc;
        std::string t = with("still_pixel JPEG\n still 1280x960\n mode 1280x960 sensor 1280x960 fps 30");
        CHECK(!parseConfig(t, &cc, &err) && err.find("is also a mode") != std::string::npos);
    }
    CHECK(!parses(with("still_pixel JPEG\n still 640")));
    CHECK(!parses(with("still_pixel JPEG\n still 640x480 big")));
    CHECK(!parses(with("still_pixel JPEG\n still 0x480")));
    CHECK(!parses(with("still_pixel JPG\n still 640x480")));
    CHECK(!parses(with("still_pixel JPEG\n still_mbus FOO\n still 640x480")));
    // With fmt steps the still media bus code is needed.
    CHECK(!parses(with("mbus 0x2007\n fmt A:0 sensor\n still_pixel JPEG\n still 1280x960")));
    CHECK(parses(with("mbus 0x2007\n fmt A:0 sensor\n still_pixel JPEG\n still_mbus JPEG_1X8\n"
                      " still 1280x960")));
}

static void testStillCapture() {
    Config c = shipped();
    const Bytes s = sample();
    const CameraSpec& rear = *c.find(0);
    for (bool mp : {true, false}) {
        fake::Kernel k;
        k.mplane = mp;
        Camera cam(k, rear);
        CHECK(cam.prepare() == 0);
        Capture cap(k);
        CHECK(cap.open(cam.videoPath()) == 0);
        const auto& v = k.video["/dev/video1"];
        k.stillData = s;
        Bytes jpeg;
        int on = k.streamOnCalls;
        CHECK(captureStill(k, cam, cap, 3264, 2448, &jpeg) == 0);
        CHECK(jpeg == s);
        CHECK(k.streamOnCalls == on + 1 && k.lastReqbufs == 1);   // one buffer, as the ISP sends one
        // Every pad in JPEG_1X8 at the still size.
        for (auto pad : {std::make_pair(30u, 0), {17u, 0}, {17u, 1}, {1u, 0}}) {
            const auto& pf = k.fmts[{pad.first, static_cast<uint16_t>(pad.second)}];
            CHECK(pf.w == 3264 && pf.h == 2448 && pf.code == 0x4001);
        }
        // Stopped and freed, nothing left mapped.
        CHECK(!v.streaming && v.nbuf == 0 && k.mapped == 0);
        CHECK(k.logIndex("streamoff /dev/video1") >= 0);
        // Preview again afterwards (the caller programs it).
        CHECK(cam.configure(rear.modes[0]) == 0);
        cap.close();
        stream(k, cam, rear.modes[0], 2);

        // The image not at the start of the buffer, and bytesused not covering it.
        CHECK(cap.open(cam.videoPath()) == 0);
        k.stillOffset = 4096;
        k.stillBytesUsed = 10;
        jpeg.clear();
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == 0 && jpeg == s);
        k.stillOffset = 0;
        k.stillBytesUsed = 0;
        // No complete JPEG in the buffer.
        k.stillData = Bytes(s.begin(), s.end() - 2);
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EBADMSG);
        CHECK(!v.streaming && v.nbuf == 0 && k.mapped == 0);
        k.stillData.clear();
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EBADMSG);
        k.stillData = s;
        // The frame comes back with an error.
        k.stillError = true;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EIO);
        CHECK(!v.streaming && v.nbuf == 0 && k.mapped == 0);
        k.stillError = false;
        // No frame.
        k.stalled = true;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -ETIMEDOUT);
        CHECK(k.lastPollTimeout == kStillTimeoutMs);
        CHECK(!v.streaming && v.nbuf == 0 && k.mapped == 0);
        k.stalled = false;
        // The buffer cannot be mapped.
        k.mmapFails = true;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -ENOMEM);
        CHECK(!v.streaming && v.nbuf == 0);
        k.mmapFails = false;
        // The driver sizes the buffer: 0 or more than 16 MiB is refused before any buffer.
        k.jpegSizeImage = 0;
        {
            StreamFormat keep;
            keep.sizeImage = 123;
            CHECK(cap.setFormat(V4L2_PIX_FMT_JPEG, 1600, 1200, &keep) == -EINVAL);
            CHECK(keep.sizeImage == 123);
            k.jpegSizeImage = kMaxCompressedBytes + 1;
            CHECK(cap.setFormat(V4L2_PIX_FMT_JPEG, 1600, 1200, &keep) == -EINVAL);
            CHECK(keep.sizeImage == 123);
            k.jpegSizeImage = 0;
        }
        on = k.streamOnCalls;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EINVAL);
        k.jpegSizeImage = kMaxCompressedBytes + 1;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EINVAL);
        k.jpegSizeImage = kMaxCompressedBytes;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == 0);
        CHECK(k.streamOnCalls == on + 1);
        k.jpegSizeImage = 5u << 20;
        // Not a still size (a preview size, or not listed): refused without touching anything.
        int before = k.ioctlCount;
        CHECK(captureStill(k, cam, cap, 800, 600, &jpeg) == -EINVAL);
        CHECK(captureStill(k, cam, cap, 3264, 2449, &jpeg) == -EINVAL);
        CHECK(captureStill(k, cam, cap, 1600, 1200, nullptr) == -EINVAL);
        CHECK(cam.configureStill(800, 600) == -EINVAL);
        CHECK(k.ioctlCount == before);
        // STREAMON fails (the ISP refuses): reported once, cleaned up, no retry.
        k.streamOnError = -EINVAL;
        on = k.streamOnCalls;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EINVAL);
        CHECK(k.streamOnCalls == on + 1 && v.nbuf == 0 && k.mapped == 0);
        k.streamOnError = 0;
        cap.close();
    }
    {
        // The driver picks another capture size: refused before STREAMON.
        CameraSpec odd = rear;
        odd.stills = {{3000, 2000}};
        fake::Kernel k;
        Camera cam(k, odd);
        CHECK(cam.prepare() == 0);
        Capture cap(k);
        CHECK(cap.open(cam.videoPath()) == 0);
        k.stillData = s;
        Bytes jpeg;
        CHECK(captureStill(k, cam, cap, 3000, 2000, &jpeg) == -EINVAL);
        CHECK(k.streamOnCalls == 0 && jpeg.empty());
    }
    {
        // Front camera: no stills from the sensor.
        fake::Kernel k;
        k.afControls = false;
        Camera cam(k, *c.find(1));
        CHECK(cam.prepare() == 0);
        Capture cap(k);
        CHECK(cap.open(cam.videoPath()) == 0);
        Bytes jpeg;
        CHECK(captureStill(k, cam, cap, 1600, 1200, &jpeg) == -EINVAL);
        CHECK(cam.configureStill(1600, 1200) == -EINVAL);
    }
    {
        // configureStill before prepare.
        fake::Kernel k;
        Camera cam(k, rear);
        CHECK(cam.configureStill(3264, 2448) == -EBADF);
    }
}

static void testFocus() {
    Config c = shipped();
    {
        fake::Kernel k;
        Camera cam(k, *c.find(0));
        CHECK(cam.focusState() == FocusState::Unsupported);   // not prepared
        CHECK(cam.prepare() == 0);
        CHECK(cam.hasAutoFocus());
        CHECK(cam.focusState() == FocusState::Idle);
        CHECK(cam.startAutoFocus() == 0);
        CHECK(k.ctrls[V4L2_CID_AUTO_FOCUS_START] == 1);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY;
        CHECK(cam.focusState() == FocusState::Busy);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_BUSY | V4L2_AUTO_FOCUS_STATUS_REACHED;
        CHECK(cam.focusState() == FocusState::Busy);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_REACHED;
        CHECK(cam.focusState() == FocusState::Reached);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_FAILED;
        CHECK(cam.focusState() == FocusState::Failed);
        k.afStatus = V4L2_AUTO_FOCUS_STATUS_FAILED | V4L2_AUTO_FOCUS_STATUS_REACHED;
        CHECK(cam.focusState() == FocusState::Failed);
        CHECK(cam.cancelAutoFocus() == 0);
        CHECK(k.ctrls[V4L2_CID_AUTO_FOCUS_STOP] == 1);
    }
    {   // the driver has START/STATUS but no STOP: cancel is a no-op
        fake::Kernel k;
        k.afStop = false;
        Camera cam(k, *c.find(0));
        CHECK(cam.prepare() == 0);
        CHECK(cam.cancelAutoFocus() == 0);
        CHECK(k.ctrls.count(V4L2_CID_AUTO_FOCUS_STOP) == 0);
    }
    {   // a driver without the controls: fixed focus, nothing written
        fake::Kernel k;
        k.afControls = false;
        Camera cam(k, *c.find(0));
        CHECK(cam.prepare() == 0);
        CHECK(!cam.hasAutoFocus());
        CHECK(cam.startAutoFocus() == -ENOTSUP);
        CHECK(cam.cancelAutoFocus() == -ENOTSUP);
        CHECK(cam.focusState() == FocusState::Unsupported);
        CHECK(k.ctrls.empty());
    }
    {   // front: no focus entity
        fake::Kernel k;
        Camera cam(k, *c.find(1));
        CHECK(cam.prepare() == 0);
        CHECK(!cam.hasAutoFocus() && cam.startAutoFocus() == -ENOTSUP);
    }
}

// A failed STREAMON: one attempt, error returned, queue emptied, nothing
// left open after close.
static void testStreamOnFailure() {
    Config c = shipped();
    fake::Kernel k;
    k.streamOnError = -EINVAL;
    Camera cam(k, *c.find(1));
    CHECK(cam.prepare() == 0);
    CHECK(cam.configure(c.find(1)->modes[0]) == 0);
    Capture cap(k);
    CHECK(cap.open(cam.videoPath()) == 0);
    CHECK(cap.setFormat(V4L2_PIX_FMT_YUYV, 640, 480, nullptr) == 0);
    std::vector<BufferInfo> bufs;
    CHECK(cap.start(4, &bufs) == -EINVAL);
    CHECK(k.streamOnCalls == 1);
    CHECK(bufs.empty() && cap.bufferCount() == 0);
    CHECK(k.video["/dev/video3"].nbuf == 0);
    // The stuck FIMC answers EBUSY; still a single attempt.
    CHECK(cap.start(4, &bufs) == -EBUSY);
    CHECK(k.streamOnCalls == 2 && cap.bufferCount() == 0);
    cap.close();
    cam.release();
    CHECK(k.open_.empty());

    // The normal path.
    fake::Kernel k2;
    Camera cam2(k2, *c.find(0));
    CHECK(cam2.prepare() == 0 && cam2.configure(c.find(0)->modes[0]) == 0);
    Capture cap2(k2);
    CHECK(cap2.start(4, nullptr) == -EBADF);
    CHECK(cap2.open(cam2.videoPath()) == 0);
    CHECK(cap2.start(4, nullptr) == -EINVAL);   // no format yet
    CHECK(cap2.setFormat(V4L2_PIX_FMT_YUYV, 640, 480, nullptr) == 0);
    CHECK(cap2.start(4, &bufs) == 0 && bufs.size() == 4 && bufs[3].offset == 3 * 0x100000u);
    CHECK(k2.video["/dev/video1"].streaming && k2.streamOnCalls == 1);
    Dequeued d;
    CHECK(cap2.dequeue(&d, 3000) == 0 && k2.lastPollTimeout == 3000 && d.index == 0);
    k2.stalled = true;
    CHECK(cap2.dequeue(&d, 50) == -ETIMEDOUT);
    k2.stalled = false;
    CHECK(cap2.queue(0) == 0);
    CHECK(cap2.stop() == 0 && !k2.video["/dev/video1"].streaming && cap2.bufferCount() == 0);
    CHECK(cap2.dequeue(&d, 10) == -ETIMEDOUT);   // not streaming: nothing comes
    // A failure while queueing (QBUF) also empties the queue.
    fake::Kernel k3;
    Camera cam3(k3, *c.find(0));
    CHECK(cam3.prepare() == 0 && cam3.configure(c.find(0)->modes[0]) == 0);
    Capture cap3(k3);
    CHECK(cap3.open(cam3.videoPath()) == 0);
    CHECK(cap3.setFormat(V4L2_PIX_FMT_YUYV, 640, 480, nullptr) == 0);
    k3.failIoctlAt = k3.ioctlCount + 3;   // REQBUFS, QUERYBUF, QBUF, QUERYBUF <- fails
    CHECK(cap3.start(4, &bufs) == -EIO);
    CHECK(k3.streamOnCalls == 0 && k3.video["/dev/video1"].nbuf == 0);
}

static void testCaptureErrors() {
    fake::Kernel k;
    Capture cap(k);
    CHECK(cap.setFormat(V4L2_PIX_FMT_YUYV, 2, 2, nullptr) == -EBADF);
    CHECK(cap.open("/dev/nonexistent") == -ENOENT);
    CHECK(cap.open("/dev/v4l-subdev0") == -ENOTTY);   // QUERYCAP fails on a subdev
    CHECK(k.open_.empty());
    CHECK(cap.open("/dev/video1") == 0);
    // YU12 is not a packed format: refused before the driver sees it.
    int before = k.ioctlCount;
    CHECK(cap.setFormat(V4L2_PIX_FMT_YUV420, 640, 480, nullptr) == -EINVAL);
    CHECK(k.ioctlCount == before);
    // The driver aligns 650 down to 640: the answer differs, refused.
    CHECK(cap.setFormat(V4L2_PIX_FMT_YUYV, 650, 480, nullptr) == -EINVAL);
    // The driver changes the format (UYVY asked, YUYV given).
    CHECK(cap.setFormat(V4L2_PIX_FMT_UYVY, 640, 480, nullptr) == -EINVAL);
    CHECK(cap.setFormat(V4L2_PIX_FMT_YUYV, 0, 480, nullptr) == -EINVAL);
    CHECK(cap.requestBuffers(33, nullptr) == -EINVAL);
    CHECK(cap.queue(0) == -EINVAL);   // no buffers
    Dequeued d;
    CHECK(cap.dequeue(&d) == -EIO);
    CHECK(cap.setFormat(V4L2_PIX_FMT_YUYV, 640, 480, nullptr) == 0);
    CHECK(cap.requestBuffers(2, nullptr) == 0);
    CHECK(cap.queue(0) == 0);
    CHECK(cap.queue(0) == -EINVAL);   // already queued
    CHECK(cap.queue(2) == -EINVAL);
    // Indexes past the granted count never reach the driver.
    before = k.ioctlCount;
    BufferInfo bi;
    CHECK(cap.queryBuffer(2, &bi) == -EINVAL);
    CHECK(k.ioctlCount == before);
    // Freeing: whatever count the driver answers, no buffer is left to queue.
    k.reqbufsZeroAnswer = 4;
    CHECK(cap.requestBuffers(0, nullptr) == 0);
    before = k.ioctlCount;
    CHECK(cap.queue(0) == -EINVAL);
    CHECK(k.ioctlCount == before);
    cap.close();
    CHECK(k.open_.empty());

    // attach() does not take ownership.
    int fd = k.open("/dev/video3", 0);
    {
        Capture c2(k);
        CHECK(c2.attach(fd) == 0 && c2.fd() == fd);
    }
    CHECK(k.open_.count(fd) == 1);

    // packedBytesPerPixel
    CHECK(packedBytesPerPixel(V4L2_PIX_FMT_VYUY) == 2 && packedBytesPerPixel(V4L2_PIX_FMT_YVYU) == 2);
    CHECK(packedBytesPerPixel(V4L2_PIX_FMT_NV12) == 0 && packedBytesPerPixel(V4L2_PIX_FMT_MJPEG) == 0);
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s theseus_camera.conf\n", argv[0]);
        return 2;
    }
    std::ifstream f(argv[1]);
    std::stringstream ss;
    ss << f.rdbuf();
    gConfText = ss.str();

    testConfig();
    testMedia();
    testCameras(true);
    testCameras(false);
    testMissingStepFails();
    testFrontNeedsCrop();
    testDriverAdjusts();
    testPrepareErrors();
    testProbe();
    testRerouting();
    testOtherSinkPad();
    testFocus();
    testAutoFocusStates();
    testConcurrency();
    testJpeg();
    testStillConfig();
    testStillCapture();
    testStreamOnFailure();
    testCaptureErrors();
    std::printf("camera core: %d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
