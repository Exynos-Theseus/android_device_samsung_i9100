#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Mutation test of the camera core: each mutation changes one safety- or
# correctness-relevant line; the unit tests must fail for every one.
#   camera/tests/mutate.py [N ...]  (inside the theseus-build container; N = only mutation N)
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

MUTATIONS = [
    # media
    ("core/media.cpp", "if (found != nullptr) return nullptr;   // ambiguous", "if (false) return nullptr;"),
    ("core/media.cpp", "if (l.flags & MEDIA_LNK_FL_IMMUTABLE) return -EBUSY;\n        int r = setupLink(l, false);", "int r = setupLink(l, false);"),
    ("core/media.cpp", "if (&l == wanted) continue;", ""),
    ("core/media.cpp", "if (l.sinkEntity != snk->id || l.sinkPad != sink.pad) continue;", "if (l.sinkEntity != snk->id) continue;"),
    ("core/media.cpp", "l.sinkPad == sink.pad)\n            wanted = &l;", "true)\n            wanted = &l;"),
    ("core/media.cpp", "if (l.source.entity != e.id) continue;", ""),
    ("core/media.cpp", "if (driver == info.driver) {", "if (true) {"),
    ("core/media.cpp", "return enumerateLinks();\n}\n\n}", "return 0;\n}\n\n}"),
    ("core/media.cpp", "if (r < 0) close();", ""),
    ("core/media.cpp", "if (mIo.charDevice(p, &maj, &min) == 0 && maj == e.major && min == e.minor) {", "if (mIo.charDevice(p, &maj, &min) == 0 && min == e.minor) {"),
    # camera
    ("core/camera.cpp", "if (e == nullptr || e->devnode.empty() || s.pad.pad >= e->pads) return -ENOENT;", "if (e == nullptr || e->devnode.empty()) return -ENOENT;"),
    ("core/camera.cpp", "if (!mMedia.find(l.first.entity) || !mMedia.find(l.second.entity)) return -ENOENT;", ""),
    ("core/camera.cpp", "if (f.format.width != w || f.format.height != h || f.format.code != code)", "if (f.format.width != w || f.format.height != h)"),
    ("core/camera.cpp", "if (f.format.width != w || f.format.height != h || f.format.code != code)", "if (f.format.code != code)"),
    ("core/camera.cpp", "if (s.r.width != w || s.r.height != h || s.r.left != 0 || s.r.top != 0) return -EINVAL;", ""),
    ("core/camera.cpp", "uint32_t w = s.size == Step::Size::Sensor ? sensorW : outW;", "uint32_t w = sensorH;"),
    ("core/camera.cpp", "if (findMode(mode.width, mode.height) == nullptr) return -EINVAL;", ""),
    ("core/camera.cpp", "if (v & V4L2_AUTO_FOCUS_STATUS_BUSY) return FocusState::Busy;", ""),
    ("core/camera.cpp", "if (v & V4L2_AUTO_FOCUS_STATUS_FAILED) return FocusState::Failed;\n    if (v & V4L2_AUTO_FOCUS_STATUS_REACHED) return FocusState::Reached;", "if (v & V4L2_AUTO_FOCUS_STATUS_REACHED) return FocusState::Reached;\n    if (v & V4L2_AUTO_FOCUS_STATUS_FAILED) return FocusState::Failed;"),
    ("core/camera.cpp", "if (mIo.ioctl(fd, VIDIOC_QUERYCTRL, &q) < 0 || (q.flags & V4L2_CTRL_FLAG_DISABLED)) return 0;", ""),
    ("core/camera.cpp", "mAfSupport = ok ? 1 : 0;\n    return ok;", "mAfSupport = 1;\n    return true;"),
    ("core/camera.cpp", "for (auto& n : mSubdevs) mIo.close(n.fd);", ""),
    ("core/camera.cpp", "    if (r == 0) r = check();\n    release();\n    return r;", "    if (r == 0) r = check();\n    return r;"),
    ("core/camera.cpp", "    if (r == 0) r = check();\n    release();", "    if (r == 0) r = check();\n    if (r == 0) r = prepare();\n    release();"),
    ("core/camera.cpp", "s.kind == Step::Kind::Compose ? V4L2_SEL_TGT_COMPOSE", "s.kind == Step::Kind::Crop ? V4L2_SEL_TGT_COMPOSE"),
    ("core/config.cpp", ": key == \"compose\" ? Step::Kind::Compose", ": key == \"compose\" ? Step::Kind::Crop"),
    # capture
    ("core/capture.cpp", "if (got.fourcc != fourcc || got.width != width || got.height != height) return -EINVAL;", ""),
    ("core/capture.cpp", "if ((bpp == 0 && !compressed) || width == 0 || height == 0) return -EINVAL;", "if (width == 0 || height == 0) return -EINVAL;"),
    ("core/capture.cpp", "if (caps & V4L2_CAP_VIDEO_CAPTURE_MPLANE) mMplane = true;", "if (false) mMplane = true;"),
    ("core/capture.cpp", "if (r == -ENOTTY || r == -EINVAL) return -EINVAL;", ""),
    ("core/capture.cpp", "if (count > kMaxBuffers) return -EINVAL;", ""),
    ("core/capture.cpp", "if (index >= mBuffers) return -EINVAL;\n    struct v4l2_buffer b;\n    struct v4l2_plane planes[VIDEO_MAX_PLANES];\n    std::memset(&b, 0, sizeof(b));\n    std::memset(planes, 0, sizeof(planes));\n    b.type = bufType();\n    b.memory = V4L2_MEMORY_MMAP;\n    b.index = index;\n    if (mMplane) {\n        b.m.planes = planes;\n        b.length = 1;\n    }\n    int r = mIo.ioctl(mFd, VIDIOC_QUERYBUF", "struct v4l2_buffer b;\n    struct v4l2_plane planes[VIDEO_MAX_PLANES];\n    std::memset(&b, 0, sizeof(b));\n    std::memset(planes, 0, sizeof(planes));\n    b.type = bufType();\n    b.memory = V4L2_MEMORY_MMAP;\n    b.index = index;\n    if (mMplane) {\n        b.m.planes = planes;\n        b.length = 1;\n    }\n    int r = mIo.ioctl(mFd, VIDIOC_QUERYBUF"),
    ("core/capture.cpp", "bi.offset = planes[0].m.mem_offset;", "bi.offset = b.m.offset;"),
    ("core/capture.cpp", "static_cast<int64_t>(b.timestamp.tv_usec) * 1000LL;", "static_cast<int64_t>(b.timestamp.tv_usec);"),
    ("core/capture.cpp", "d.monotonic = (b.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) == V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;", "d.monotonic = false;"),
    ("core/capture.cpp", "mBuffers = count == 0 ? 0 : rb.count;", "mBuffers = rb.count;"),
    ("core/capture.cpp", "if (mFd >= 0 && mOwnFd) mIo.close(mFd);", "if (mFd >= 0) mIo.close(mFd);"),
    ("core/capture.cpp", "        streamOff();\n        requestBuffers(0, nullptr);\n        return r;", "        return r;"),
    ("core/capture.cpp", "    if (r == 0) r = streamOn();\n", "    if (r == 0) r = streamOn();\n    if (r < 0) r = streamOn();\n"),
    ("core/capture.cpp", "    for (uint32_t i = 0; i < n && r == 0; ++i) {", "    for (uint32_t i = 0; i < n; ++i) {"),
    ("core/capture.cpp", "    if (r == 0) return -ETIMEDOUT;\n", ""),
    # config
    ("core/config.cpp", "if (!parseUint(v, 270, &o) || o % 90 != 0)", "if (!parseUint(v, 270, &o))"),
    ("core/config.cpp", "if (hasFmt && cur.mbusCode == 0) return fail(\"fmt step without mbus\");", ""),
    ("core/config.cpp", "if (!cur.focus.empty() && cur.minFocusDistance <= 0.f)", "if (false)"),
    ("core/config.cpp", "if (o.width == m.width && o.height == m.height) return fail(\"duplicate mode\");", ""),
    ("core/config.cpp", "return *w > 0 && *h > 0 && (*w % 2) == 0 && (*h % 2) == 0;", "return *w > 0 && *h > 0;"),
    ("core/config.cpp", "if (star != std::string::npos && star != name.size() - 1) return false;", ""),
    ("core/config.cpp", "if (s == \"VYUY8_2X8\") return 0x2007;", "if (s == \"VYUY8_2X8\") return 0x2006;"),
    ("core/config.cpp", "if (inCamera) return fail(\"missing end\");", ""),
    ("core/config.cpp", "if (cfg.find(static_cast<int>(id))) return fail(\"duplicate camera id\");", ""),
    # autofocus
    ("core/autofocus.cpp", "if (mDriverScan && mCamera != nullptr) mCamera->cancelAutoFocus();", "if (mCamera != nullptr) mCamera->cancelAutoFocus();"),
    ("core/autofocus.cpp", "if (mCamera == nullptr || !mCamera->hasAutoFocus()) {", "if (mCamera == nullptr) {"),
    ("core/autofocus.cpp", "        } else if (trigger == AfTrigger::Start) {\n            mState = AfState::FocusedLocked;", "        } else if (trigger == AfTrigger::Start) {\n            mState = AfState::Inactive;"),
    ("core/autofocus.cpp", "    if (mode != AfMode::Auto) {\n        // AF_MODE_OFF", "    if (false) {\n        // AF_MODE_OFF"),
    ("core/autofocus.cpp", "stopScan();   // a new trigger restarts a scan that is still running", ""),
    ("core/autofocus.cpp", "        } else {\n            mState = AfState::NotFocusedLocked;\n        }", "        } else {\n            mState = AfState::ActiveScan;\n        }"),
    ("core/autofocus.cpp", "if (mState != AfState::ActiveScan || !mDriverScan) return mState;", ""),
    ("core/autofocus.cpp", "const uint64_t elapsed = nowMs >= mStartMs ? nowMs - mStartMs : 0;", "const uint64_t elapsed = nowMs - mStartMs;"),
    ("core/autofocus.cpp", "const bool settled = mSawBusy || elapsed >= kSettleMs;", "const bool settled = true;"),
    ("core/autofocus.cpp", "            mSawBusy = true;\n", ""),
    ("core/autofocus.cpp", "mDriverScan = false;   // finished: the lens stays where it focused", ""),
    ("core/autofocus.cpp", "            if (settled) {\n                mState = AfState::NotFocusedLocked;", "            if (true) {\n                mState = AfState::NotFocusedLocked;"),
    ("core/autofocus.cpp", "if (elapsed >= kScanTimeoutMs) {", "if (false) {"),
    ("core/include/theseus/camera/autofocus.h", "static constexpr uint64_t kScanTimeoutMs = 5000;", "static constexpr uint64_t kScanTimeoutMs = 50000;"),
    # fixed fps range
    ("core/config.cpp", "if (!held) return fail(\"fixed_fps is not the fps of any mode\");", ""),
    ("core/config.cpp", "|| cur.fixedFps == 0) return fail(\"bad fixed_fps\");", ") return fail(\"bad fixed_fps\");"),
    # resource cost, conflicts
    ("core/config.cpp", "if (!parseUint(v, 100, &cur.resourceCost)) return fail", "if (!parseUint(v, 1000, &cur.resourceCost)) return fail"),
    ("core/config.cpp", "if (c == static_cast<int>(id)) return fail(\"duplicate conflict\");", ""),
    ("core/config.cpp", "if (static_cast<int>(id) == cur.id) return fail", "if (false) return fail"),
    ("core/config.cpp", "            if (!back) {", "            if (false) {"),
    ("core/config.cpp", "for (int x : c.conflicts) ok = ok && x != cfg.cameras[j].id;", ""),
    ("core/config.cpp", "if (__builtin_popcount(set) < 2) continue;", ""),
    ("core/include/theseus/camera/config.h", "uint32_t resourceCost = 100;", "uint32_t resourceCost = 0;"),
    # stills: JPEG walker, still capture, compressed formats, configuration
    ("core/jpeg.cpp", "if (marker == 0x00 || marker == kSoi) return false;", "if (false) return false;"),
    ("core/jpeg.cpp", "while (m + 1 < n && d[m + 1] == 0xff) ++m;   // fill bytes", ""),
    # (len < 2 is not mutated: a length of 0 or 1 makes the next "segment" start at a length byte,
    # which is 0x00 or 0x01, never 0xff, so the walk fails anyway; the check stays for clarity.)
    ("core/jpeg.cpp", "if (next == 0x00 || (next >= 0xd0 && next <= 0xd7)) {", "if (next == 0x00) {"),
    ("core/jpeg.cpp", "        } else if (next == 0xff) {\n            ++j;", "        } else if (false) {\n            ++j;"),
    ("core/jpeg.cpp", "            if (!scanned) return false;\n", ""),
    ("core/jpeg.cpp", "if (!scanned) keep(s);", "keep(s);"),
    ("core/jpeg.cpp", "if (s.marker != kApp0 && s.marker != kApp1) kept.push_back(s);", "kept.push_back(s);"),
    ("core/jpeg.cpp", "exifSize > 0xffff - 2", "exifSize > 0xffff"),
    ("core/jpeg.cpp", "tries < 16", "tries < 64"),
    ("core/jpeg.cpp", "if (marker == kEoi || standalone(marker)) {", "if (marker == kEoi) {"),
    ("core/still.cpp", "if (r == 0 && d.error) r = -EIO;", ""),
    ("core/still.cpp", "    io.munmap(map, b.length);\n", ""),
    ("core/still.cpp", "    io.munmap(map, b.length);\n    capture.stop();\n    return r;", "    io.munmap(map, b.length);\n    return r;"),
    ("core/still.cpp", "    if (map == nullptr) {\n        capture.stop();", "    if (map == nullptr) {"),
    ("core/still.cpp", "if (jpegFind(p, b.length, &off, &len))", "if (jpegFind(p, d.bytesUsed, &off, &len))"),
    ("core/still.cpp", "r = capture.start(1, &buffers);", "r = capture.start(4, &buffers);"),
    ("core/camera.cpp", "return runSteps(width, height, width, height, mSpec.stillMbusCode);", "return runSteps(width, height, width, height, mSpec.mbusCode);"),
    ("core/camera.cpp", "    if (findStill(width, height) == nullptr) return -EINVAL;\n", ""),
    ("core/capture.cpp", "if (got.sizeImage == 0 || got.sizeImage > kMaxCompressedBytes) return -EINVAL;", "if (got.sizeImage == 0) return -EINVAL;"),
    ("core/capture.cpp", "if (got.sizeImage == 0 || got.sizeImage > kMaxCompressedBytes) return -EINVAL;", "if (got.sizeImage > kMaxCompressedBytes) return -EINVAL;"),
    ("core/capture.cpp", "const bool compressed = isCompressedFormat(fourcc);", "const bool compressed = false;"),
    ("core/config.cpp", "if (cur.stills.empty() != (cur.stillPixelFormat == 0))", "if (false)"),
    ("core/config.cpp", "if (!cur.stills.empty() && hasFmt && cur.stillMbusCode == 0)", "if (false)"),
    ("core/config.cpp", "if (cur.stills.empty() && cur.stillMbusCode != 0) return fail", "if (false) return fail"),
    ("core/config.cpp", "if (o.width == st.width && o.height == st.height) return fail(\"duplicate still\");", ""),
    ("core/config.cpp", "if (s == \"JPEG_1X8\") return 0x4001;", "if (s == \"JPEG_1X8\") return 0x4002;"),
    ("core/config.cpp", "if (st.width == m.width && st.height == m.height)\n                        return fail(\"still \"", "if (false)\n                        return fail(\"still \""),
]

def run(tree):
    r = subprocess.run([os.path.join(tree, "tests", "run.sh"), os.path.join(tree, "build")],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.returncode, r.stdout

def main():
    only = {int(a) for a in sys.argv[1:]}
    killed = total = 0
    with tempfile.TemporaryDirectory() as tmp:
        tree = os.path.join(tmp, "camera")
        shutil.copytree(HERE, tree, ignore=shutil.ignore_patterns("build"))
        rc, out = run(tree)
        if rc != 0:
            print("baseline fails:\n" + out)
            return 1
        for i, (path, old, new) in enumerate(MUTATIONS, 1):
            if only and i not in only:
                continue
            total += 1
            f = os.path.join(tree, path)
            orig = open(f).read()
            if orig.count(old) != 1:
                print(f"M{i}: pattern not found exactly once in {path}")
                return 1
            open(f, "w").write(orig.replace(old, new))
            rc, out = run(tree)
            open(f, "w").write(orig)
            status = "killed" if rc != 0 else "SURVIVED"
            killed += rc != 0
            print(f"M{i:02d} {status}: {path}: {old.splitlines()[0][:70]}")
    print(f"mutations: {killed}/{total} killed")
    return 0 if killed == total else 1

if __name__ == "__main__":
    sys.exit(main())
