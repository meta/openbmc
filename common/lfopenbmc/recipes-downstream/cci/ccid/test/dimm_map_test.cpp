// Tests of the optional DIMM map (DimmMap) and of the DIMM field addDimm()
// puts into a record's FAILURE_DATA. Nothing here commits to
// phosphor-logging.

#include "dbus/DimmMap.hpp"
#include "dbus/EventLogger.hpp"

#include "record/test/test_util.hpp"

#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

using namespace cxl;
using namespace cxl::test;

namespace {

// General Media and DRAM records keep these at the same offsets.
constexpr unsigned validityOffset = 0x3B;
constexpr unsigned channelOffset = 0x3D;
constexpr unsigned rankOffset = 0x3E;

constexpr const char* device =
    "/xyz/openbmc_project/inventory/system/board/Board_A/CXL";

constexpr const char* mapJson = R"json({
    "Board_A": [
        {"Channels": [0], "Ranks": [0, 1], "Name": "DIMM_A0 (J1)"},
        {"Channels": [2, 3], "Ranks": [0, 1], "Name": "DIMM_B0 (J2)"},
        {"Channels": [2, 3], "Ranks": [2, 3], "Name": "DIMM_B1 (J3)"}
    ]
})json";

class DimmMapTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        std::string tmpl =
            (std::filesystem::temp_directory_path() / "dimm-map-XXXXXX")
                .string();
        ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
        dir = tmpl;
    }
    void TearDown() override
    {
        std::filesystem::remove_all(dir);
    }

    ccid::DimmMap loadText(const std::string& text) const
    {
        const auto path = dir / "dimm-map.json";
        std::ofstream(path) << text;
        return ccid::DimmMap::load(path);
    }

    std::filesystem::path dir;
};

/** FAILURE_DATA of a record with the given Validity Flags, Channel 2 and
 *  Rank 0, after addDimm(). */
std::string failureData(const ccid::DimmMap& dimms, const Uuid& uuid,
                        uint16_t validity)
{
    auto w = makeWire(uuid);
    put(w, validityOffset, 2, validity);
    w[channelOffset] = 2;
    w[rankOffset] = 0;
    const auto rec = decodeOne(w);
    auto decoded = decode_event_record(rec);
    ccid::addDimm(dimms, device, rec, decoded);
    const auto choice = ccid::selectEvent(rec, decoded);
    return choice ? choice->failureData : std::string();
}

} // namespace

TEST_F(DimmMapTest, Found)
{
    const auto dimms = loadText(mapJson);
    EXPECT_EQ(dimms.find(device, 0, 1), "DIMM_A0 (J1)");
    EXPECT_EQ(dimms.find(device, 2, 0), "DIMM_B0 (J2)");
    EXPECT_EQ(dimms.find(device, 3, 3), "DIMM_B1 (J3)");
}

TEST_F(DimmMapTest, ChannelOrRankNotListed)
{
    const auto dimms = loadText(mapJson);
    EXPECT_EQ(dimms.find(device, 1, 0), std::nullopt);
    EXPECT_EQ(dimms.find(device, 0, 2), std::nullopt);
}

TEST_F(DimmMapTest, BoardNotListed)
{
    const auto dimms = loadText(mapJson);
    const std::string board = "/xyz/openbmc_project/inventory/system/board/";
    EXPECT_EQ(dimms.find(board + "Board_B/CXL", 0, 0), std::nullopt);
    // The whole board name must match.
    EXPECT_EQ(dimms.find(board + "Board_A_2/CXL", 0, 0), std::nullopt);
    EXPECT_EQ(dimms.find(board + "Board_A", 0, 0), std::nullopt);
    EXPECT_EQ(dimms.find("", 0, 0), std::nullopt);
}

TEST_F(DimmMapTest, MissingFile)
{
    const auto dimms = ccid::DimmMap::load(dir / "none.json");
    EXPECT_EQ(dimms.find(device, 0, 0), std::nullopt);
}

TEST_F(DimmMapTest, MalformedFile)
{
    const char* cases[] = {
        "",
        "{ \"Board_A\": [",
        "[]",
        R"({"Board_A": {}})",
        R"({"Board_A": [{"Channels": [0], "Ranks": [0]}]})",
        R"({"Board_A": [{"Channels": "0", "Ranks": [0], "Name": "A"}]})",
        R"({"Board_A": [{"Channels": [0], "Ranks": [-1], "Name": "A"}]})",
        R"({"Board_A": [{"Channels": [0], "Ranks": [0], "Name": 1}]})",
        // One bad entry drops the whole file.
        R"({"Board_A": [{"Channels": [0], "Ranks": [0], "Name": "A"}, 1]})",
    };
    for (const auto* text : cases)
    {
        SCOPED_TRACE(text);
        EXPECT_EQ(loadText(text).find(device, 0, 0), std::nullopt);
    }
}

TEST_F(DimmMapTest, EventGetsDimmAfterLocation)
{
    const auto dimms = loadText(mapJson);
    for (const auto& uuid : {generalMediaUuid, dramUuid})
        EXPECT_NE(failureData(dimms, uuid, 0x0003)
                      .find("Location: Channel 2, Rank 0; DIMM: DIMM_B0 (J2)"),
                  std::string::npos);
}

TEST_F(DimmMapTest, EventWithoutValidChannelAndRankGetsNoDimm)
{
    const auto dimms = loadText(mapJson);
    for (const auto& uuid : {generalMediaUuid, dramUuid})
        for (const uint16_t validity : {0x0000, 0x0001, 0x0002})
        {
            const auto data = failureData(dimms, uuid, validity);
            EXPECT_FALSE(data.empty());
            EXPECT_EQ(data.find("DIMM"), std::string::npos) << data;
        }
}

TEST_F(DimmMapTest, EventWithoutMapIsUnchanged)
{
    const auto dimms = loadText(mapJson);
    const ccid::DimmMap none;
    for (const auto& uuid : {generalMediaUuid, dramUuid})
    {
        const auto with = failureData(dimms, uuid, 0x0003);
        const auto without = failureData(none, uuid, 0x0003);
        EXPECT_EQ(without.find("DIMM"), std::string::npos) << without;
        // Only the DIMM field is added.
        const std::string dimm = "; DIMM: DIMM_B0 (J2)";
        const auto at = with.find(dimm);
        ASSERT_NE(at, std::string::npos);
        EXPECT_EQ(std::string(with).erase(at, dimm.size()), without);
    }
}
