// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Unit tests of the camera core against fake_kernel.h.
// usage: test_core <path to theseus_camera.conf>

#include <errno.h>

#include <cstdio>
#include <fstream>
#include <sstream>

#include "fake_kernel.h"
#include "theseus/camera/camera.h"
#include "theseus/camera/capture.h"
#include "theseus/camera/config.h"
#include "theseus/camera/media.h"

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
    testStreamOnFailure();
    testCaptureErrors();
    std::printf("camera core: %d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
