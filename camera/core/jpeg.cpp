// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>

#include "theseus/camera/jpeg.h"

namespace theseus::camera {
namespace {

constexpr uint8_t kSoi = 0xd8, kEoi = 0xd9, kSos = 0xda, kApp0 = 0xe0, kApp1 = 0xe1;

bool standalone(uint8_t m) { return m == 0x01 || (m >= 0xd0 && m <= 0xd7); }

struct Segment {
    size_t start;   // offset of the 0xff
    size_t end;     // offset after the segment (for SOS: after its header)
    uint8_t marker;
};

// The segment at data[i] (fill bytes 0xff allowed before the marker).  False if malformed.
bool segmentAt(const uint8_t* d, size_t n, size_t i, Segment* s) {
    if (i >= n || d[i] != 0xff) return false;
    size_t m = i;
    while (m + 1 < n && d[m + 1] == 0xff) ++m;   // fill bytes
    if (m + 1 >= n) return false;
    uint8_t marker = d[m + 1];
    if (marker == 0x00 || marker == kSoi) return false;
    s->start = i;
    s->marker = marker;
    if (marker == kEoi || standalone(marker)) {
        s->end = m + 2;
        return true;
    }
    if (m + 3 >= n) return false;
    size_t len = static_cast<size_t>(d[m + 2]) << 8 | d[m + 3];
    if (len < 2 || m + 2 + len > n) return false;
    s->end = m + 2 + len;
    return true;
}

// From the first byte of entropy-coded data: the offset of the next marker that is not byte
// stuffing (ff 00), a restart marker or fill, or n if there is none.
size_t scanEnd(const uint8_t* d, size_t n, size_t j) {
    while (j + 1 < n) {
        if (d[j] != 0xff) {
            ++j;
            continue;
        }
        uint8_t next = d[j + 1];
        if (next == 0x00 || (next >= 0xd0 && next <= 0xd7)) {
            j += 2;
        } else if (next == 0xff) {
            ++j;
        } else {
            return j;
        }
    }
    return n;
}

// Walks the stream: calls keep(segment) for every segment before the first scan; returns the
// offset of the first SOS and the total length, or false.
template <typename F>
bool walk(const uint8_t* d, size_t n, size_t* firstScan, size_t* length, F keep) {
    if (d == nullptr || n < 4 || d[0] != 0xff || d[1] != kSoi) return false;
    size_t i = 2;
    bool scanned = false;
    *firstScan = 0;
    for (;;) {
        Segment s;
        if (!segmentAt(d, n, i, &s)) return false;
        if (s.marker == kEoi) {
            if (!scanned) return false;
            *length = s.end;
            return true;
        }
        if (s.marker == kSos) {
            if (!scanned) *firstScan = s.start;
            scanned = true;
            i = scanEnd(d, n, s.end);
            if (i >= n) return false;
            continue;
        }
        if (!scanned) keep(s);
        i = s.end;
    }
}

}  // namespace

size_t jpegLength(const uint8_t* data, size_t size) {
    size_t first = 0, length = 0;
    if (!walk(data, size, &first, &length, [](const Segment&) {})) return 0;
    return length;
}

bool jpegFind(const uint8_t* data, size_t size, size_t* offset, size_t* length) {
    if (data == nullptr) return false;
    // A few candidates at most: an SOI in the leading bytes that does not start a valid stream
    // (for example inside garbage) is skipped.
    int tries = 0;
    for (size_t i = 0; i + 4 <= size && tries < 16; ++i) {
        if (data[i] != 0xff || data[i + 1] != kSoi || data[i + 2] != 0xff) continue;
        ++tries;
        size_t n = jpegLength(data + i, size - i);
        if (n > 0) {
            if (offset) *offset = i;
            if (length) *length = n;
            return true;
        }
    }
    return false;
}

bool jpegWithExif(const uint8_t* jpeg, size_t size, const uint8_t* exif, size_t exifSize,
                  std::vector<uint8_t>* out) {
    if (out == nullptr || exifSize > 0xffff - 2 || (exifSize > 0 && exif == nullptr)) return false;
    std::vector<Segment> kept;
    size_t first = 0, length = 0;
    if (!walk(jpeg, size, &first, &length, [&](const Segment& s) {
            if (s.marker != kApp0 && s.marker != kApp1) kept.push_back(s);
        }))
        return false;
    std::vector<uint8_t> o;
    o.reserve(length + exifSize + 4);
    o.push_back(0xff);
    o.push_back(kSoi);
    if (exifSize > 0) {
        const size_t len = exifSize + 2;
        o.push_back(0xff);
        o.push_back(kApp1);
        o.push_back(static_cast<uint8_t>(len >> 8));
        o.push_back(static_cast<uint8_t>(len & 0xff));
        o.insert(o.end(), exif, exif + exifSize);
    }
    for (const auto& s : kept) o.insert(o.end(), jpeg + s.start, jpeg + s.end);
    o.insert(o.end(), jpeg + first, jpeg + length);
    out->swap(o);
    return true;
}

}  // namespace theseus::camera
