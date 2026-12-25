// Numbers in the bytes of old files. Everything beyond the end is zero.
#pragma once

#include <cstdint>
#include <cstring>

#include "bytes.h"

namespace dornix::binary {

inline uint8_t u8(ByteView b, size_t i) {
    return i < b.size() ? static_cast<uint8_t>(b[i]) : 0;
}
inline uint16_t u16(ByteView b, size_t i) {
    return static_cast<uint16_t>(u8(b, i) | u8(b, i + 1) << 8);
}
inline uint32_t u32(ByteView b, size_t i) {
    return static_cast<uint32_t>(u16(b, i)) | static_cast<uint32_t>(u16(b, i + 2)) << 16;
}
inline uint64_t u64(ByteView b, size_t i) {
    return u32(b, i) | static_cast<uint64_t>(u32(b, i + 4)) << 32;
}
inline int16_t s16(ByteView b, size_t i) {
    return static_cast<int16_t>(u16(b, i));
}
inline int32_t s32(ByteView b, size_t i) {
    return static_cast<int32_t>(u32(b, i));
}
inline double f64(ByteView b, size_t i) {
    const uint64_t bits = u64(b, i);
    double out = 0;
    std::memcpy(&out, &bits, sizeof out);
    return out;
}
// A part that never goes beyond the end
inline ByteView part(ByteView b, size_t from, size_t count = ByteView::npos) {
    return from >= b.size() ? ByteView() : b.substr(from, count);
}

}  // namespace dornix::binary
