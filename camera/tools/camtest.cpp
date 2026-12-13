// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// theseus_camtest: runs the camera core on the phone without Android.
//   theseus_camtest <conf> <camera id> <W>x<H> <frames> <out.yuyv> [af]
// Sets the pipeline for the mode, streams <frames> frames, writes the last
// one (packed YUYV) to <out.yuyv> and prints the frame rate.  With "af" it
// starts auto focus after the first frames and prints the focus state.
//   theseus_camtest <conf> <camera id> still <W>x<H> <out.jpg>
// Takes one JPEG in the sensor's capture mode (a "still" size of the camera),
// writes it to <out.jpg>, then streams 10 preview frames of the first mode to
// show preview works again afterwards.

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "theseus/camera/camera.h"
#include "theseus/camera/capture.h"
#include "theseus/camera/config.h"
#include "theseus/camera/still.h"

using namespace theseus::camera;

namespace {

double now() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

const char* focusName(FocusState s) {
    switch (s) {
        case FocusState::Unsupported: return "unsupported";
        case FocusState::Idle: return "idle";
        case FocusState::Busy: return "busy";
        case FocusState::Reached: return "reached";
        case FocusState::Failed: return "failed";
    }
    return "?";
}

int fail(const char* what, int r) {
    std::fprintf(stderr, "camtest: %s: %s\n", what, std::strerror(-r));
    return 1;
}

}  // namespace

static int still(const CameraSpec& spec, const char* size, const char* out) {
    unsigned w = 0, h = 0;
    if (std::sscanf(size, "%ux%u", &w, &h) != 2) return 2;
    Camera cam(systemIo(), spec);
    int r = cam.prepare();
    if (r < 0) return fail("prepare", r);
    if (cam.findStill(w, h) == nullptr) {
        std::fprintf(stderr, "camtest: %ux%u is not a still of camera %d\n", w, h, spec.id);
        return 2;
    }
    Capture cap(systemIo());
    r = cap.open(cam.videoPath());
    if (r < 0) return fail("open video", r);
    std::vector<uint8_t> jpeg;
    double t0 = now();
    r = captureStill(systemIo(), cam, cap, w, h, &jpeg);
    double t1 = now();
    if (r < 0) return fail("still", r);
    std::printf("still %ux%u: %zu bytes in %.2f s\n", w, h, jpeg.size(), t1 - t0);
    int fd = ::open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return fail("create output", -errno);
    bool ok = write(fd, jpeg.data(), jpeg.size()) == static_cast<ssize_t>(jpeg.size());
    ::close(fd);
    if (!ok) return fail("write", -EIO);

    // Preview again (the ISP is back in its parameter mode after STREAMOFF).
    const Mode& m = spec.modes.front();
    r = cam.configure(m);
    if (r < 0) return fail("configure preview", r);
    StreamFormat sf;
    r = cap.setFormat(spec.pixelFormat, m.width, m.height, &sf);
    if (r < 0) return fail("S_FMT preview", r);
    r = cap.start(4, nullptr);
    if (r < 0) return fail("STREAMON preview", r);
    int got = 0, errors = 0;
    for (; got < 10; ++got) {
        Dequeued d;
        r = cap.dequeue(&d, 3000);
        if (r < 0) break;
        if (d.error) errors++;
        cap.queue(d.index);
    }
    cap.stop();
    std::printf("preview %ux%u after the still: frames %d errors %d\n", m.width, m.height, got,
                errors);
    return got == 10 && errors == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 6 && std::strcmp(argv[3], "still") == 0) {
        std::ifstream in(argv[1]);
        std::stringstream ss;
        ss << in.rdbuf();
        Config cfg;
        std::string err;
        if (!parseConfig(ss.str(), &cfg, &err)) {
            std::fprintf(stderr, "camtest: %s: %s\n", argv[1], err.c_str());
            return 1;
        }
        const CameraSpec* spec = cfg.find(std::atoi(argv[2]));
        if (spec == nullptr) return 2;
        return still(*spec, argv[4], argv[5]);
    }
    if (argc != 6 && argc != 7) {
        std::fprintf(stderr, "usage: %s conf id WxH frames out.yuyv [af]\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1]);
    std::stringstream ss;
    ss << in.rdbuf();
    Config cfg;
    std::string err;
    if (!parseConfig(ss.str(), &cfg, &err)) {
        std::fprintf(stderr, "camtest: %s: %s\n", argv[1], err.c_str());
        return 1;
    }
    const CameraSpec* spec = cfg.find(std::atoi(argv[2]));
    unsigned w = 0, h = 0;
    if (spec == nullptr || std::sscanf(argv[3], "%ux%u", &w, &h) != 2) {
        std::fprintf(stderr, "camtest: no such camera or bad size\n");
        return 2;
    }
    int frames = std::atoi(argv[4]);
    bool af = argc == 7 && std::strcmp(argv[6], "af") == 0;
    if (frames < 1 || frames > 1000) return 2;

    Camera cam(systemIo(), *spec);
    int r = cam.prepare();
    if (r < 0) return fail("prepare", r);
    const Mode* mode = cam.findMode(w, h);
    if (mode == nullptr) {
        std::fprintf(stderr, "camtest: %ux%u is not a mode of camera %d\n", w, h, spec->id);
        return 2;
    }
    r = cam.configure(*mode);
    if (r < 0) return fail("configure", r);
    std::printf("camera %d %ux%u via %s, af %s\n", spec->id, w, h, cam.videoPath().c_str(),
                cam.hasAutoFocus() ? "yes" : "no");

    Capture cap(systemIo());
    r = cap.open(cam.videoPath());
    if (r < 0) return fail("open video", r);
    StreamFormat sf;
    r = cap.setFormat(spec->pixelFormat, w, h, &sf);
    if (r < 0) return fail("S_FMT", r);
    r = cap.setFrameRate(mode->fps);
    std::printf("format %ux%u stride %u size %u, frame rate control %s\n", sf.width, sf.height,
                sf.bytesPerLine, sf.sizeImage, r == 0 ? "yes" : "no");
    uint32_t n = 0;
    r = cap.requestBuffers(4, &n);
    if (r < 0) return fail("REQBUFS", r);
    std::vector<void*> maps(n, MAP_FAILED);
    std::vector<uint32_t> lens(n, 0);
    for (uint32_t i = 0; i < n; ++i) {
        BufferInfo bi;
        r = cap.queryBuffer(i, &bi);
        if (r < 0) return fail("QUERYBUF", r);
        maps[i] = mmap(nullptr, bi.length, PROT_READ, MAP_SHARED, cap.fd(), bi.offset);
        if (maps[i] == MAP_FAILED) return fail("mmap", -errno);
        lens[i] = bi.length;
        r = cap.queue(i);
        if (r < 0) return fail("QBUF", r);
    }
    r = cap.streamOn();
    if (r < 0) return fail("STREAMON", r);

    double t0 = 0, tLast = 0;
    int got = 0, errors = 0;
    std::vector<uint8_t> last;
    bool afStarted = false;
    while (got < frames) {
        struct pollfd p = {cap.fd(), POLLIN, 0};
        int pr = poll(&p, 1, 3000);
        if (pr == 0) {
            std::fprintf(stderr, "camtest: no frame in 3 s after %d frames\n", got);
            break;
        }
        if (pr < 0) {
            if (errno == EINTR) continue;
            return fail("poll", -errno);
        }
        Dequeued d;
        r = cap.dequeue(&d);
        if (r < 0) return fail("DQBUF", r);
        if (got == 0) t0 = now();
        tLast = now();
        if (d.error) errors++;
        if (got == frames - 1) {
            const uint8_t* b = static_cast<const uint8_t*>(maps[d.index]);
            last.assign(b, b + std::min<uint32_t>(d.bytesUsed, sf.sizeImage));
        }
        got++;
        r = cap.queue(d.index);
        if (r < 0) return fail("QBUF", r);
        if (af && got == 5 && cam.hasAutoFocus()) {
            r = cam.startAutoFocus();
            std::printf("af start: %s\n", r == 0 ? "ok" : std::strerror(-r));
            afStarted = r == 0;
        }
        if (afStarted && got % 5 == 0)
            std::printf("frame %d focus %s\n", got, focusName(cam.focusState()));
    }
    cap.streamOff();
    for (uint32_t i = 0; i < n; ++i)
        if (maps[i] != MAP_FAILED) munmap(maps[i], lens[i]);
    cap.requestBuffers(0, nullptr);

    double fps = got > 1 ? (got - 1) / (tLast - t0) : 0;
    std::printf("frames %d errors %d fps %.1f\n", got, errors, fps);
    if (last.size() != sf.sizeImage) {
        std::fprintf(stderr, "camtest: last frame %zu bytes, expected %u\n", last.size(),
                     sf.sizeImage);
        return 1;
    }
    int fd = ::open(argv[5], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return fail("create output", -errno);
    // The frame without the line padding.
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = last.data() + static_cast<size_t>(y) * sf.bytesPerLine;
        if (write(fd, row, w * 2) != static_cast<ssize_t>(w * 2)) {
            ::close(fd);
            return fail("write", -errno);
        }
    }
    ::close(fd);
    return got == frames && errors == 0 ? 0 : 1;
}
