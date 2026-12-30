#pragma once
// Optional platform table: the DIMM at a memory event's Channel and Rank.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ccid {

class DimmMap
{
  public:
    static constexpr const char* defaultPath = "/usr/share/ccid/dimm-map.json";

    /** @brief Read the table from a JSON file.
     *  @return An empty table if the file is missing, or is malformed
     *          (logged as an error).
     */
    static DimmMap load(const std::filesystem::path& path);

    /** @brief The DIMM at a Channel and Rank.
     *  @param[in] device Inventory object path of the device. Its parent,
     *             e.g. "My_Board" of ".../board/My_Board/CXL", must equal a
     *             board name of the table.
     *  @return nullopt if the board or the Channel and Rank is not listed.
     */
    std::optional<std::string> find(std::string_view device, unsigned channel,
                                    unsigned rank) const;

  private:
    struct Entry
    {
        std::vector<unsigned> channels;
        std::vector<unsigned> ranks;
        std::string name;
    };
    std::unordered_map<std::string, std::vector<Entry>> boards;
};

} // namespace ccid
