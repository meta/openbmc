// Tests of the private MsgReader cursor (record/msg_reader.hpp).

#include "record/msg_reader.hpp"

#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

using cxl::detail::MsgReader;

TEST(MsgReader, LittleEndianWidths)
{
    const std::vector<uint8_t> b = {0x01, 0x34, 0x12, 0x78, 0x56, 0x34, 0x12,
                                    0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22,
                                    0x11};
    MsgReader r(b);
    uint8_t u8 = 0;
    uint16_t u16 = 0;
    uint32_t u32 = 0;
    uint64_t u64 = 0;
    r.extract<uint8_t>(u8);
    r.extract<uint16_t>(u16);
    r.extract<uint32_t>(u32);
    r.extract<uint64_t>(u64);
    EXPECT_EQ(u8, 0x01);
    EXPECT_EQ(u16, 0x1234);
    EXPECT_EQ(u32, 0x12345678u);
    EXPECT_EQ(u64, 0x1122334455667788u);
    EXPECT_TRUE(r.completeConsumed());
}

TEST(MsgReader, WidthComesFromWireTypeNotDestination)
{
    const std::vector<uint8_t> b = {0x34, 0x12, 0xFF};
    MsgReader r(b);
    uint64_t wide = 0;
    r.extract<uint16_t>(wide); // a 64-bit destination still reads 2 bytes
    EXPECT_EQ(wide, 0x1234u);
    EXPECT_EQ(r.offset(), 2u);
}

TEST(MsgReader, SignedAnd24Bit)
{
    const std::vector<uint8_t> b = {0xF6, 0xFF, 0x56, 0x34, 0x12};
    MsgReader r(b);
    int16_t temp = 0;
    uint32_t v24 = 0;
    r.extract<int16_t>(temp);
    r.extract24(v24);
    EXPECT_EQ(temp, -10);
    EXPECT_EQ(v24, 0x123456u);
}

TEST(MsgReader, FailureIsStickyAndLeavesDestinations)
{
    const std::vector<uint8_t> b = {0x01, 0x02, 0x03};
    MsgReader r(b);
    uint16_t a = 0;
    uint32_t over = 0xDEAD;
    uint8_t after = 0xEE;
    r.extract<uint16_t>(a);
    r.extract<uint32_t>(over); // only 1 byte left
    r.extract<uint8_t>(after); // would fit, but the reader already failed
    EXPECT_EQ(a, 0x0201);
    EXPECT_EQ(over, 0xDEADu);
    EXPECT_EQ(after, 0xEE);
    EXPECT_FALSE(r.complete());
    EXPECT_EQ(r.remaining(), 0u);
}

TEST(MsgReader, CompleteAllowsTrailingBytesConsumedDoesNot)
{
    const std::vector<uint8_t> b = {0x01, 0x02, 0x03, 0x04};
    MsgReader r(b);
    uint16_t a = 0;
    r.extract<uint16_t>(a);
    EXPECT_TRUE(r.complete());
    EXPECT_FALSE(r.completeConsumed());
    EXPECT_EQ(r.unparsed(), 2u);
}

TEST(MsgReader, SubReaderIsBoundedAndAdvancesParent)
{
    const std::vector<uint8_t> b = {0xA1, 0xA2, 0xB1, 0xB2, 0xC1};
    MsgReader r(b);
    auto first = r.sub(2);
    auto second = r.sub(2);
    uint32_t tooWide = 0;
    first.extract<uint32_t>(tooWide); // cannot read past its 2 bytes
    EXPECT_FALSE(first.complete());
    uint16_t v = 0;
    second.extract<uint16_t>(v);
    EXPECT_EQ(v, 0xB2B1);
    EXPECT_TRUE(r.complete());
    EXPECT_EQ(r.remaining(), 1u);

    auto missing = r.sub(2); // only 1 byte left
    EXPECT_FALSE(r.complete());
    uint8_t x = 0x55;
    missing.extract<uint8_t>(x);
    EXPECT_EQ(x, 0x55);
    EXPECT_FALSE(missing.complete());
}

TEST(MsgReader, BaseOffsetAndExpectOffset)
{
    const std::vector<uint8_t> b(0x10, 0);
    MsgReader r(b, 0x30); // b[0] is spec offset 30h
    uint64_t pa = 0;
    r.extract<uint64_t>(pa);
    r.expectOffset(0x38);
    EXPECT_TRUE(r.complete());
    r.skip(1);
    r.expectOffset(0x3A); // a field was missed: cursor is at 39h
    EXPECT_FALSE(r.complete());
}

TEST(MsgReader, Bytes)
{
    const std::vector<uint8_t> b = {'F', 'W', 0, 0, 0x01};
    MsgReader r(b);
    std::array<uint8_t, 4> id{};
    r.extractBytes(id);
    EXPECT_EQ(id[1], 'W');
    EXPECT_EQ(r.bytes(1).size(), 1u);
    EXPECT_TRUE(r.bytes(1).empty()); // nothing left
    EXPECT_FALSE(r.complete());
}
