#include "DimmMap.hpp"

#include <nlohmann/json.hpp>
#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <format>
#include <fstream>
#include <stdexcept>
#include <system_error>

PHOSPHOR_LOG2_USING;

namespace ccid {

namespace {

std::vector<unsigned> numbers(const nlohmann::json& entry, const char* key)
{
    const auto& list = entry.at(key);
    if (!list.is_array())
        throw std::runtime_error(std::format("{} is not an array", key));
    std::vector<unsigned> v;
    for (const auto& n : list)
    {
        if (!n.is_number_unsigned())
            throw std::runtime_error(
                std::format("{} holds a value that is not a number", key));
        v.push_back(n.get<unsigned>());
    }
    return v;
}

std::string_view boardName(std::string_view device)
{
    const auto leaf = device.rfind('/');
    if (leaf == std::string_view::npos || leaf == 0)
        return {};
    const auto board = device.rfind('/', leaf - 1);
    if (board == std::string_view::npos)
        return {};
    return device.substr(board + 1, leaf - board - 1);
}

} // namespace

DimmMap DimmMap::load(const std::filesystem::path& path)
{
    DimmMap map;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
        return map;
    try
    {
        std::ifstream file(path);
        const auto root = nlohmann::json::parse(file);
        if (!root.is_object())
            throw std::runtime_error("the top level is not an object");
        for (const auto& [board, entries] : root.items())
        {
            if (!entries.is_array())
                throw std::runtime_error(
                    std::format("{} is not an array", board));
            auto& list = map.boards[board];
            for (const auto& e : entries)
                list.push_back({numbers(e, "Channels"), numbers(e, "Ranks"),
                                e.at("Name").get<std::string>()});
        }
    }
    catch (const std::exception& e)
    {
        error("{PATH}: invalid DIMM map, events get no DIMM: {ERR}", "PATH",
              path.string(), "ERR", e.what());
        return {};
    }
    info("{PATH}: DIMM map of {COUNT} boards", "PATH", path.string(), "COUNT",
         map.boards.size());
    return map;
}

std::optional<std::string> DimmMap::find(std::string_view device,
                                         unsigned channel, unsigned rank) const
{
    const auto board = boards.find(std::string(boardName(device)));
    if (board == boards.end())
        return std::nullopt;
    for (const auto& e : board->second)
        if (std::ranges::contains(e.channels, channel) &&
            std::ranges::contains(e.ranks, rank))
            return e.name;
    return std::nullopt;
}

} // namespace ccid
