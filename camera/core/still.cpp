// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/still.h"

#include <errno.h>

#include "theseus/camera/jpeg.h"

namespace theseus::camera {

int captureStill(Io& io, Camera& camera, Capture& capture, uint32_t width, uint32_t height,
                 std::vector<uint8_t>* jpeg, int timeoutMs) {
    if (jpeg == nullptr) return -EINVAL;
    const CameraSpec& spec = camera.spec();
    if (spec.stillPixelFormat == 0) return -EINVAL;

    int r = camera.configureStill(width, height);   // -EINVAL if not a still size
    if (r < 0) return r;
    StreamFormat fmt;
    r = capture.setFormat(spec.stillPixelFormat, width, height, &fmt);
    if (r < 0) return r;
    std::vector<BufferInfo> buffers;
    r = capture.start(1, &buffers);   // blocks while the ISP takes the picture
    if (r < 0) return r;               // start() already stopped and freed

    if (buffers.empty()) {
        capture.stop();
        return -ENOMEM;
    }
    const BufferInfo& b = buffers[0];
    const void* map = io.mmap(capture.fd(), b.length, b.offset);
    if (map == nullptr) {
        capture.stop();
        return -ENOMEM;
    }
    Dequeued d;
    r = capture.dequeue(&d, timeoutMs);
    if (r == 0 && d.error) r = -EIO;
    if (r == 0) {
        // Search the whole buffer: bytesused is the JPEG size, but whether the image starts at
        // the first byte is not confirmed.
        const uint8_t* p = static_cast<const uint8_t*>(map);
        size_t off = 0, len = 0;
        if (jpegFind(p, b.length, &off, &len))
            jpeg->assign(p + off, p + off + len);
        else
            r = -EBADMSG;
    }
    io.munmap(map, b.length);
    capture.stop();
    return r;
}

}  // namespace theseus::camera
