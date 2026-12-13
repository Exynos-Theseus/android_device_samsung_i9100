// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: one JPEG from the sensor's ISP (M-5MOLS capture mode).
//
// The kernel interface (the m5mols driver): with preview stopped, every pad
// of the pipeline in JPEG_1X8 at the capture size, V4L2_PIX_FMT_JPEG on the video node (the
// driver sizes the buffer, 5 MiB by default), one buffer, STREAMON blocks until the ISP has
// taken and sent the image (about 4 s at most), DQBUF (bytesused = the JPEG), STREAMOFF puts the
// ISP back into its parameter mode.  The caller stops preview before and programs it again after.

#pragma once

#include <cstdint>
#include <vector>

#include "theseus/camera/camera.h"
#include "theseus/camera/capture.h"
#include "theseus/camera/io.h"

namespace theseus::camera {

// The wait for the JPEG after STREAMON returned (STREAMON itself blocks while the ISP works).
constexpr int kStillTimeoutMs = 6000;

// Takes one still of width x height (a still size of the camera's spec) into *jpeg: the complete
// JPEG found in the buffer (SOI through EOI), as the ISP made it.  The capture node is stopped
// and its buffer freed on return, whatever the result.  0 or -errno: -EINVAL not a still size,
// -ETIMEDOUT no frame, -EIO the frame came back with an error, -EBADMSG no complete JPEG in it,
// -ENOMEM the buffer could not be mapped.  The driver's own errors pass through.
int captureStill(Io& io, Camera& camera, Capture& capture, uint32_t width, uint32_t height,
                 std::vector<uint8_t>* jpeg, int timeoutMs = kStillTimeoutMs);

}  // namespace theseus::camera
