#pragma once
// Helpers for the spec-driven event record tests.
//
// A test lists the rows of a CXL r3.1 table: the RECORD offset exactly as
// printed in the spec (00h..7Fh), the field length, a distinctive test value
// and where the decoded value lands. checkRows() writes every value at its
// offset of a 128-byte wire record, runs the real decode path and compares.
// A decoder that reads the wrong offset picks up a neighbour's value, and
// one that reads the wrong width or byte order gets a different number.

#include "record/types.hpp"
#include "record/event.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace cxl::test {

using Uuid = std::array<uint8_t, 16>;

// Event Record Identifiers, CXL r3.1 Table 8-43.
inline constexpr Uuid generalMediaUuid = {0xfb, 0xcd, 0x0a, 0x77, 0xc2, 0x60, 0x41, 0x7f,
                                          0x85, 0xa9, 0x08, 0x8b, 0x16, 0x21, 0xeb, 0xa6};
inline constexpr Uuid dramUuid = {0x60, 0x1d, 0xcb, 0xb3, 0x9c, 0x06, 0x4e, 0xab,
                                  0xb8, 0xaf, 0x4e, 0x9b, 0xfb, 0x5c, 0x96, 0x24};
inline constexpr Uuid memoryModuleUuid = {0xfe, 0x92, 0x74, 0x75, 0xdd, 0x59, 0x43, 0x39,
                                          0xa5, 0x86, 0x79, 0xba, 0xb1, 0x13, 0xb7, 0x74};
inline constexpr Uuid memorySparingUuid = {0xe7, 0x1f, 0x3a, 0x40, 0x2d, 0x29, 0x40, 0x92,
                                           0x8a, 0x39, 0x4d, 0x1c, 0x96, 0x6c, 0x7c, 0x65};
inline constexpr Uuid dynamicCapacityUuid = {0xca, 0x95, 0xaf, 0xa7, 0xf1, 0x83, 0x40, 0x18,
                                             0x8c, 0x2f, 0x95, 0x26, 0x8e, 0x10, 0x1a, 0x2a};

using WireRecord = std::array<uint8_t, eventRecordSize>;

/** A 128-byte wire record with the given identifier and Length 80h. */
inline WireRecord makeWire(const Uuid& uuid)
{
    WireRecord w{};
    std::copy(uuid.begin(), uuid.end(), w.begin());
    w[0x10] = 0x80;
    return w;
}

/** Write `len` little-endian bytes of `v` at offset `off`. */
inline void put(std::span<uint8_t> w, unsigned off, unsigned len, uint64_t v)
{
    for (unsigned i = 0; i < len; ++i)
        w[off + i] = static_cast<uint8_t>(v >> (8 * i));
}

/** Parse one wire record, as ccid does with every record it reads. */
inline EventRecord decodeOne(const WireRecord& w)
{
    return parse_event_record(w);
}

/** One table row: where the field is on the wire and where it is decoded. */
template <typename Decoded>
struct Row {
    const char* name;  // field name as in the spec
    unsigned offset;   // record offset as printed in the spec
    unsigned len;      // bytes
    uint64_t value;    // distinctive test value
    std::function<uint64_t(const Decoded&)> get;
};

/** Put every row's value on the wire, decode, and compare row by row. */
template <typename Decoded, typename DecodeFn>
void checkRows(const Uuid& uuid, const std::vector<Row<Decoded>>& rows,
               DecodeFn decode)
{
    auto w = makeWire(uuid);
    for (const auto& r : rows)
        put(w, r.offset, r.len, r.value);
    const auto rec = decodeOne(w);
    const std::optional<Decoded> d = decode(rec);
    ASSERT_TRUE(d.has_value()) << "record not recognised by its UUID";
    for (const auto& r : rows)
    {
        SCOPED_TRACE(std::string(r.name) + " @" + std::to_string(r.offset));
        EXPECT_EQ(r.get(*d), r.value)
            << r.name << " at record offset 0x" << std::hex << r.offset;
    }
}

} // namespace cxl::test
