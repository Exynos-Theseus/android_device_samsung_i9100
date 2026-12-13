// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
//
// Exynos Theseus camera core: JPEG streams from the sensor's ISP (M-5MOLS still capture).
// The capture buffer is sized from the sensor's frame descriptor and the ISP may not report how
// much of it the image fills, so the end is found by walking the JPEG; the ISP's own JFIF/Exif
// headers are replaced by the APP1 the HAL builds from the request (orientation, EXIF fields).

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace theseus::camera {

// Length of the JPEG at the start of data: SOI, marker segments, one or more scans, EOI.  0 when
// data does not start with a complete JPEG (no SOI, a segment running past the end, no scan, no
// EOI).  An EOI inside a segment (an Exif thumbnail) does not end the image.
size_t jpegLength(const uint8_t* data, size_t size);

// The first complete JPEG in data (an SOI followed by a stream jpegLength() accepts): its offset
// and length, or false.  For ISP buffers that may not start with the image.
bool jpegFind(const uint8_t* data, size_t size, size_t* offset, size_t* length);

// out = SOI, APP1 carrying exif (the payload, "Exif\0\0..." as libexif / ExifUtils produce it;
// none when exifSize is 0), then every segment of jpeg except APP0 and APP1, through EOI.
// False (out untouched) when jpeg is not a complete JPEG or exif does not fit in a segment.
bool jpegWithExif(const uint8_t* jpeg, size_t size, const uint8_t* exif, size_t exifSize,
                  std::vector<uint8_t>* out);

}  // namespace theseus::camera
