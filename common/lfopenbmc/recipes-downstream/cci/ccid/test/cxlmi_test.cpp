// Tests of the libcxlmi helpers (ccid/common/cxlmi.hpp).

#include "ccid/common/cxlmi.hpp"
#include "record/event.hpp"

#include <cerrno>
#include <cstring>

#include <gtest/gtest.h>

using namespace ccid;

namespace {

// A General Media record as libcxlmi returns it: header fields in host
// order, the body as it was on the wire.
cxlmi_event_record generalMediaRecord()
{
    cxlmi_event_record r{};
    const uint8_t uuid[16] = {0xfb, 0xcd, 0x0a, 0x77, 0xc2, 0x60, 0x41, 0x7f,
                              0x85, 0xa9, 0x08, 0x8b, 0x16, 0x21, 0xeb, 0xa6};
    std::memcpy(r.uuid, uuid, sizeof(uuid));
    r.length = 0x80;
    r.flags[0] = 0x02;                // Severity: Failure
    r.handle = 0x1234;
    r.related_handle = 0x5678;
    r.timestamp = 0x1122334455667788;
    r.maint_op_class = 0x9A;
    r.maint_op_subclass = 0xBC;
    r.ld_id = 0xDEF0;
    r.head_id = 0x42;
    r.data[0x00] = 0x40;              // 30h Physical Address, byte 0
    r.data[0x4F] = 0x5A;              // 7Fh
    return r;
}

} // namespace

TEST(ToEventRecord, HeaderFieldsGoBackToTheirWireOffsets)
{
    const auto rec = cxlmi::toEventRecord(generalMediaRecord());
    EXPECT_EQ(rec.handle, 0x1234);
    EXPECT_EQ(rec.relatedHandle, 0x5678);
    EXPECT_EQ(rec.timestamp, 0x1122334455667788u);
    EXPECT_EQ(rec.maintOpClass, 0x9A);
    EXPECT_EQ(rec.maintOpSubclass, 0xBC);
    EXPECT_EQ(cxl::event_severity(rec), cxl::Severity::Failure);
    EXPECT_EQ(cxl::event_record_type(rec), cxl::RecordType::GeneralMedia);

    // The raw record is little-endian, as the device sent it.
    EXPECT_EQ(rec.raw[0x10], 0x80);
    EXPECT_EQ(rec.raw[0x14], 0x34);
    EXPECT_EQ(rec.raw[0x15], 0x12);
    EXPECT_EQ(rec.raw[0x18], 0x88);
    EXPECT_EQ(rec.raw[0x1F], 0x11);
    EXPECT_EQ(rec.raw[0x22], 0xF0);
    EXPECT_EQ(rec.raw[0x23], 0xDE);
    EXPECT_EQ(rec.raw[0x24], 0x42);
}

TEST(ToEventRecord, BodyIsCopiedUnchanged)
{
    const auto rec = cxlmi::toEventRecord(generalMediaRecord());
    EXPECT_EQ(rec.data[0x00], 0x40);
    EXPECT_EQ(rec.data[0x4F], 0x5A);
    EXPECT_EQ(rec.raw[0x30], 0x40);
    EXPECT_EQ(rec.raw[0x7F], 0x5A);
    const auto gm = cxl::decode_general_media_event(rec);
    ASSERT_TRUE(gm);
    EXPECT_EQ(gm->physicalAddress, 0x40u);
}

TEST(ToRc, KeepsSuccessAndReturnCodes)
{
    EXPECT_EQ(cxlmi::toRc(0), 0);
    EXPECT_EQ(cxlmi::toRc(CXLMI_RET_BUSY), CXLMI_RET_BUSY);
}

TEST(ToRc, MapsFailureToMinusErrno)
{
    errno = ETIMEDOUT;
    EXPECT_EQ(cxlmi::toRc(-1), -ETIMEDOUT);
    // A response libcxlmi rejected leaves errno alone.
    errno = 0;
    EXPECT_EQ(cxlmi::toRc(-1), -EBADMSG);
}

TEST(DescribeRc, NamesEveryKindOfRc)
{
    EXPECT_EQ(cxlmi::describeRc(0), "Success");
    EXPECT_EQ(cxlmi::describeRc(-ETIMEDOUT), std::strerror(ETIMEDOUT));
    EXPECT_FALSE(cxlmi::describeRc(CXLMI_RET_BUSY).empty());
    EXPECT_EQ(cxlmi::describeRc(0x7FFF), "Unknown CCI Return Code 0x7fff");
}
