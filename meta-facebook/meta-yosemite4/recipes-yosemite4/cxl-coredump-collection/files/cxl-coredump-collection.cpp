#include "cxl-coredump-collection.hpp"

#include <CLI/CLI.hpp>
#include <libpldm/base.h>
#include <libpldm/instance-id.h>
#include <libpldm/transport.h>
#include <libpldm/transport/af-mctp.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <thread>
#include <utility>

bool debugFlag = false;
CxlCoredumpCollector* g_collector = nullptr;

void signalHandler(int sig)
{
    if (g_collector != nullptr)
    {
        g_collector->switchMuxToCxl();
        g_collector = nullptr;
    }
    std::_Exit(sig);
}

namespace
{

constexpr uint32_t coredumpHeaderAddr  = 0x01F80000;
constexpr uint32_t coredumpPayloadAddr = 0x01F80010;
constexpr uint32_t expectedSig         = 0xCDCD0100;
constexpr uint16_t chunkSize           = 0x01f4;
constexpr uint16_t headerSize          = 16;
constexpr const char* coredumpDir      = "/var/log/cxl_crashdump/";
constexpr auto iidAllocTimeout         = std::chrono::seconds(1);
constexpr auto iidAllocRetryDelay      = std::chrono::milliseconds(10);

pldm_instance_db* cxlPldmInstanceDb()
{
    static std::unique_ptr<pldm_instance_db,
                           decltype(&pldm_instance_db_destroy)>
        db(nullptr, pldm_instance_db_destroy);
    if (!db)
    {
        pldm_instance_db* raw = nullptr;
        const int rc = pldm_instance_db_init_default(&raw);
        if (rc || !raw)
        {
            std::cerr << "pldm_instance_db_init_default failed: " << rc
                      << std::endl;
            return nullptr;
        }
        db.reset(raw);
    }
    return db.get();
}

int allocPldmIid(pldm_instance_db* db, uint8_t eid, pldm_instance_id_t* iid)
{
    const auto deadline = std::chrono::steady_clock::now() + iidAllocTimeout;
    while (true)
    {
        const int rc = pldm_instance_id_alloc(db, eid, iid);
        if (rc != -EAGAIN || std::chrono::steady_clock::now() >= deadline)
        {
            return rc;
        }
        std::this_thread::sleep_for(iidAllocRetryDelay);
    }
}

template <typename T>
std::array<uint8_t, sizeof(T)> toLEBytes(T v)
{
    static_assert(std::is_integral_v<T>, "T must be an integral type");
    std::array<uint8_t, sizeof(T)> out{};
    for (size_t i = 0; i < sizeof(T); ++i)
        out[i] = static_cast<uint8_t>(v >> (i * 8));
    return out;
}

template <typename T>
T readLE(const uint8_t* buf, size_t offset)
{
    T result = 0;
    for (size_t i = 0; i < sizeof(T); ++i)
        result |= static_cast<T>(buf[offset + i]) << (8 * i);
    return result;
}

uint32_t calChecksum(const std::vector<uint8_t>& payload)
{
    uint32_t sum = 0;
    for (auto b : payload)
        sum += b;
    return sum & 0x0000FFFF;
}

uint8_t calculateProgressPercent(size_t completed, size_t total)
{
    if (total == 0)
        return 100;

    size_t percent = (completed * 100) / total;
    return static_cast<uint8_t>(std::min<size_t>(100, percent));
}

void removeOldCoredumpFiles(const std::filesystem::path& coredumpDir,
                           size_t maxFileNum, int slot,
                           const std::string& cxlDevice)
{
    // Quota is per slot/CXL device, so only that pair's files are considered
    const std::regex namePattern("^slot" + std::to_string(slot) + "_" +
                                 cxlDevice +
                                 R"(_coredump_(\d{8}_\d{6})_gdb\.bin$)");

    std::error_code ec;
    if (!std::filesystem::is_directory(coredumpDir, ec))
    {
        std::cerr << "Coredump directory not found: " << coredumpDir.string()
                  << std::endl;
        return;
    }

    std::vector<std::pair<std::string, std::filesystem::path>> files;
    std::filesystem::directory_iterator it(coredumpDir, ec);
    if (ec)
    {
        std::cerr << "Failed to scan " << coredumpDir.string() << ": "
                  << ec.message() << std::endl;
        return;
    }

    // Iterator increment throws on error; skip cleanup rather than act on a
    // partial file list or let the exception bypass MuxGuard
    try
    {
        for (const auto& entry : it)
        {
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc))
                continue;

            std::string name = entry.path().filename().string();
            std::smatch match;
            if (!std::regex_match(name, match, namePattern))
                continue;

            files.emplace_back(match[1].str(), entry.path());
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "Failed to scan " << coredumpDir.string() << ": "
                  << e.what() << std::endl;
        return;
    }

    // Keep maxFileNum - 1 files to reserve room for the one about to be written
    if (files.size() < maxFileNum)
        return;

    // Fixed-width timestamps sort lexicographically in chronological order
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    size_t removeCount = files.size() - (maxFileNum - 1);
    for (size_t i = 0; i < removeCount; ++i)
    {
        if (std::filesystem::remove(files[i].second, ec) && !ec)
            std::cout << "Removed old coredump file: "
                      << files[i].second.string() << std::endl;
        else
            std::cerr << "Failed to remove old coredump file: "
                      << files[i].second.string() << std::endl;
    }
}

void writeBinFile(const std::string& path, const std::vector<uint8_t>& data)
{
    // Save folder may not exist yet on a fresh BMC
    const std::filesystem::path dir = std::filesystem::path(path).parent_path();
    std::error_code ec;
    if (!dir.empty() && !std::filesystem::exists(dir, ec))
    {
        std::filesystem::create_directories(dir, ec);
        if (ec)
            throw std::runtime_error("Failed to create directory: " +
                                     dir.string() + ": " + ec.message());
    }

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs)
        throw std::runtime_error("Failed to open file: " + path);
    ofs.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size()));
    if (!ofs)
        throw std::runtime_error("Failed to write data to file: " + path);
}

void printHeaderInfo(const CoredumpHeader& header, bool fullInfo)
{
    std::cout << "=== Coredump Header Info ===" << "\n"
              << std::hex << std::uppercase
              << "Signature:     0x" << header.signature << "\n";
    if (fullInfo)
    {
        std::cout << "Checksum:      0x" << header.checksum << "\n"
                  << std::dec
                  << "Length:        " << header.length << " bytes\n"
                  << "Padded Length: " << header.paddedLen << " bytes";
    }
    std::cout << std::dec << std::endl;
}

}// anonymous namespace 

CxlCoredumpCollector::CxlCoredumpCollector(uint8_t eid, uint8_t cxlCompId)
    : eid_(eid)
{
    req_.cxlCompId = cxlCompId;
}

bool CxlCoredumpCollector::switchMuxToWf()
{
    setReq(req_.cxlCompId, 0x00000000, 0x0000, TransferFlag::start);
    std::cout << "Switch QSPI MUX to WF BIC" << std::endl;
    if (!sendReq())
    {
        std::cerr << "Failed to switch QSPI MUX." << std::endl;
        return false;
    }
    return true;
}

void CxlCoredumpCollector::switchMuxToCxl()
{
    setReq(req_.cxlCompId, 0x00000000, 0x0000, TransferFlag::end);
    std::cout << "Switch QSPI MUX back to CXL" << std::endl;
    if (!sendReq())
        std::cerr << "Failed to switch QSPI MUX back to CXL." << std::endl;
}

bool CxlCoredumpCollector::readHeader(CoredumpHeader& header)
{
    setReq(req_.cxlCompId, coredumpHeaderAddr, 0x0010,
           TransferFlag::readFlash);
    if (!sendReq())
    {
        std::cerr << "Failed to get coredump header" << std::endl;
        return false;
    }
    return parseHeader(header);
}

bool CxlCoredumpCollector::readPayload(std::vector<uint8_t>& payload,
                                       uint64_t payloadLength)
{
    constexpr int MAX_RETRIES = 3;

    uint32_t offset    = coredumpPayloadAddr;
    uint64_t remaining = payloadLength;
    uint8_t lastProgress = 0;

    std::cout << "collecting coredump data: 0%" << std::flush;

    while (remaining > 0)
    {
        uint16_t chunkLen = static_cast<uint16_t>(
            std::min(static_cast<uint64_t>(chunkSize), remaining));

        setReq(req_.cxlCompId, offset, chunkLen, TransferFlag::readFlash);

        bool hasError = true;
        for (int retry = 0; retry < MAX_RETRIES; ++retry)
        {
            if (retry > 0)
                debugPrint("Retrying (", retry, ") times");

            if (!sendReq())
            {
                debugPrint("Chunk read failed at offset 0x",
                            static_cast<unsigned>(offset));
                continue;
            }
            if (resp_.size() <= CC_OFFSET || resp_[CC_OFFSET] != PLDM_SUCCESS)
            {
                debugPrint("Bad completion_code at offset 0x",
                            static_cast<unsigned>(offset));
                continue;
            }
            if (resp_.size() < DATA_OFFSET + chunkLen)
            {
                debugPrint("Response too short at offset 0x",
                            static_cast<unsigned>(offset));
                continue;
            }
            if (!checkIana(IANA_OFFSET))
            {
                debugPrint("IANA mismatch at offset 0x",
                            static_cast<unsigned>(offset));
                continue;
            }
            payload.insert(payload.end(),
                           resp_.begin() + DATA_OFFSET,
                           resp_.begin() + DATA_OFFSET + chunkLen);
            hasError = false;
            break;
        }

        if (hasError)
        {
            std::cerr << "All retries failed at offset 0x"
                      << std::hex << offset << std::dec << std::endl;
            return false;
        }

        offset    += chunkLen;
        remaining -= chunkLen;

        uint64_t completed = payloadLength - remaining;
        uint8_t progress = calculateProgressPercent(completed, payloadLength);
        if (progress != lastProgress)
        {
            std::cout << "\rcollecting coredump data: "
                      << static_cast<unsigned>(progress)
                      << "%" << std::flush;
            lastProgress = progress;
        }
    }

    std::cout << std::endl;
    return true;
}

void CxlCoredumpCollector::setReq(uint8_t cxlId, uint32_t dataOffset,
                                  uint16_t dataLen, TransferFlag flag)
{
    req_.cxlCompId  = cxlId;
    req_.dataOffset = dataOffset;
    req_.dataLen    = dataLen;
    req_.flag       = static_cast<uint8_t>(flag);
}

bool CxlCoredumpCollector::sendReq()
{
    resp_.clear();
    pldm_instance_db* db = cxlPldmInstanceDb();
    if (!db)
    {
        return false;
    }
    pldm_instance_id_t iid = 0;
    const int allocRc = allocPldmIid(db, eid_, &iid);
    if (allocRc)
    {
        std::cerr << "pldm_instance_id_alloc failed for EID "
                  << static_cast<unsigned>(eid_) << ": " << allocRc
                  << std::endl;
        return false;
    }
    auto freeIid = [db, eid = eid_](pldm_instance_id_t* id) {
        const int freeRc = pldm_instance_id_free(db, eid, *id);
        if (freeRc)
        {
            std::cerr << "pldm_instance_id_free failed for EID "
                      << static_cast<unsigned>(eid) << ": " << freeRc
                      << std::endl;
        }
    };
    std::unique_ptr<pldm_instance_id_t, decltype(freeIid)> iidOwner(&iid,
                                                                   freeIid);
    auto off = toLEBytes<uint32_t>(req_.dataOffset);
    auto len = toLEBytes<uint16_t>(req_.dataLen);
    std::array<uint8_t, 14> request = {
        static_cast<uint8_t>(0x80 | iid), 0x3F, req_.readFlashCmd,
        req_.iana[0], req_.iana[1], req_.iana[2],
        req_.flag, req_.cxlCompId,
        off[0], off[1], off[2], off[3],
        len[0], len[1]
    };

    pldm_transport_af_mctp* raw = nullptr;
    const int initRc = pldm_transport_af_mctp_init(&raw);
    std::unique_ptr<pldm_transport_af_mctp,
                    decltype(&pldm_transport_af_mctp_destroy)>
        context(raw, pldm_transport_af_mctp_destroy);
    if (initRc != PLDM_REQUESTER_SUCCESS || !context)
    {
        std::cerr << "pldm_transport_af_mctp_init failed: rc=" << initRc
                  << '\n';
        return false;
    }
    const int mapRc = pldm_transport_af_mctp_map_tid(context.get(), eid_, eid_);
    if (mapRc != PLDM_REQUESTER_SUCCESS)
    {
        std::cerr << "pldm_transport_af_mctp_map_tid failed for EID "
                  << static_cast<unsigned>(eid_) << ": rc=" << mapRc << '\n';
        return false;
    }
    auto* transport = pldm_transport_af_mctp_core(context.get());
    if (!transport)
    {
        std::cerr << "pldm_transport_af_mctp_core returned null\n";
        return false;
    }

    void* rawResponse = nullptr;
    size_t responseLength = 0;
    const int rc = pldm_transport_send_recv_msg(
        transport, eid_, request.data(), request.size(), &rawResponse,
        &responseLength);
    if (rc != PLDM_REQUESTER_SUCCESS)
    {
        std::cerr << "pldm_transport_send_recv_msg failed: rc=" << rc << '\n';
        return false;
    }
    std::unique_ptr<void, decltype(&std::free)> owner(rawResponse, std::free);
    if (!owner || responseLength < CC_OFFSET + 1)
    {
        std::cerr << "Invalid or short PLDM response: len=" << responseLength
                  << '\n';
        return false;
    }

    const auto* bytes = static_cast<const uint8_t*>(owner.get());
    if (bytes[0] != iid || bytes[1] != 0x3F ||
        bytes[2] != req_.readFlashCmd ||
        bytes[CC_OFFSET] != PLDM_SUCCESS)
    {
        std::cerr << "Unexpected PLDM response header or completion code: cc=0x"
                  << std::hex << static_cast<unsigned>(bytes[CC_OFFSET])
                  << std::dec << '\n';
        return false;
    }
    if (responseLength < DATA_OFFSET)
    {
        std::cerr << "PLDM response shorter than DATA_OFFSET: len="
                  << responseLength << '\n';
        return false;
    }
    resp_.assign(bytes, bytes + responseLength);
    if (!checkIana(IANA_OFFSET))
    {
        std::cerr << "IANA mismatch in response\n";
        resp_.clear();
        return false;
    }
    const auto respDataLen = readLE<uint16_t>(resp_.data(), 7);
    if (respDataLen != req_.dataLen ||
        responseLength < DATA_OFFSET + static_cast<size_t>(req_.dataLen))
    {
        std::cerr << "Response data_len mismatch: expected=" << req_.dataLen
                  << " got=" << respDataLen << '\n';
        resp_.clear();
        return false;
    }
    return true;
}

bool CxlCoredumpCollector::checkIana(size_t offset) const
{
    constexpr uint8_t pat[] = {0x15, 0xA0, 0x00};
    return resp_.size() >= offset + sizeof(pat) &&
           std::memcmp(resp_.data() + offset, pat, sizeof(pat)) == 0;
}

bool CxlCoredumpCollector::parseHeader(CoredumpHeader& header) const
{
    if (resp_.size() <= CC_OFFSET)
    {
        debugPrint("Rx too short to contain completion_code");
        return false;
    }
    if (resp_[CC_OFFSET] != PLDM_SUCCESS)
    {
        debugPrint("PLDM completion_code error: 0x",
                    static_cast<unsigned>(resp_[CC_OFFSET]));
        return false;
    }
    if (resp_.size() < DATA_OFFSET + headerSize)
    {
        debugPrint("Response too short to contain coredump header");
        return false;
    }
    if (!checkIana(IANA_OFFSET))
    {
        debugPrint("IANA mismatch in response");
        return false;
    }

    const uint8_t* d = resp_.data() + DATA_OFFSET;
    header.signature = readLE<uint32_t>(d, 0);
    header.checksum  = readLE<uint32_t>(d, 4);
    header.length    = readLE<uint64_t>(d, 8);

    if (header.length % 4 != 0)
    {
        header.padding   = 1;
        header.paddedLen = ((header.length + 3) / 4) * 4;
    }
    else
    {
        header.padding   = 0;
        header.paddedLen = header.length;
    }
    return true;
}

int main(int argc, char** argv)
{
    int slot = 0;
    std::string cxlDevice;
    std::string coredumpFilename;
    size_t maxFileNum = 0;

    CLI::App app{"OpenBMC CXL coredump collection tool."};
    app.footer("Example: cxl-coredump-collection 1 cxl_1 coredump");

    app.add_option("slot", slot, "Slot number")
        ->required()
        ->check(CLI::Range(1, 8));
    app.add_option("cxl_device", cxlDevice, "CXL device (cxl_1 or cxl_2)")
        ->required()
        ->check(CLI::IsMember({"cxl_1", "cxl_2"}));
    app.add_option("coredump_filename", coredumpFilename,
                   "Output coredump filename prefix; ")
        ->required();
    app.add_option("--maxfilenum", maxFileNum,
                   "Max number of coredump files for each slot and each cxl device")
        ->check(CLI::Range(1, 10));
    app.add_flag("--debug", debugFlag, "Enable debug logs");

    try
    {
        app.parse(argc, argv);
    }
    catch (const CLI::ParseError& e)
    {
        std::cerr << "Error parsing command line arguments: " << e.what() << std::endl;
        return app.exit(e);
    }

    uint8_t wfEid     = static_cast<uint8_t>(slot * 10 + 2);
    uint8_t cxlCompId = (cxlDevice == "cxl_1")
                            ? static_cast<uint8_t>(CompId::cxl1)
                            : static_cast<uint8_t>(CompId::cxl2);

    CxlCoredumpCollector collector{wfEid, cxlCompId};

    // A signal before or during START sends END, so an interrupted START
    // does not leave the QSPI MUX at WF BIC.
    g_collector = &collector;
    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);

    // Intentionally no END when START fails. WF BIC switches the QSPI MUX
    // to WF before it initializes the CXL flash, so a flash init failure
    // keeps the MUX at WF BIC for debugging the flash from the WF BIC
    // console. MuxGuard is constructed only after START succeeds, and
    // g_collector is cleared so a later signal does not send END either.
    if (!collector.switchMuxToWf())
    {
        g_collector = nullptr;
        std::cerr << "Failed to switch slot " << slot
                  << " CXL MUX " << cxlDevice
                  << ", QSPI MUX may remain at WF BIC" << std::endl;
        return 1;
    }

    // From here on, MuxGuard sends END on every return path
    MuxGuard guard{collector};
    // Read Header and check signature
    CoredumpHeader header{};
    if (!collector.readHeader(header))
    {
        std::cerr << "NO coredump header found for slot " << slot
                  << " from CXL flash" << std::endl;
        return 1;
    }
   
    if (header.signature == expectedSig)
    {
        printHeaderInfo(header, true);
    }
    else
    {
        printHeaderInfo(header, false);
        std::cerr << "Invalid coredump header from slot " << slot
                  << " " << cxlDevice << std::endl;
        return 1;
    }
    // Read Payload and verify checksum
    uint64_t payloadSize = header.padding ? header.paddedLen : header.length;
    std::vector<uint8_t> payload;
    payload.reserve(static_cast<size_t>(payloadSize));

    if (!collector.readPayload(payload, payloadSize))
    {
        std::cerr << "Failed to get coredump payload from slot " << slot
                  << " " << cxlDevice << std::endl;
        return 1;
    }

    if (calChecksum(payload) != header.checksum)
    {
        std::cerr << "payload checksum = " << calChecksum(payload)
                  << " expected = "        << header.checksum << std::endl;
        std::cerr << "Checksum mismatch please check PLDM status and retry" << std::endl;
        return 1;
    }
    else
    {
        std::cout << "Checksum verification passed" << std::endl;
    }

    if (maxFileNum > 0)
    {
        removeOldCoredumpFiles(coredumpDir, maxFileNum, slot, cxlDevice);
    }

    // If payload has padding, need to remove the padding part for gdb useage
    try
    {
        if (debugFlag)
        {
            writeBinFile(coredumpFilename + "_verify.bin", payload);
        }
        if (header.padding)
        {
            payload.resize(static_cast<size_t>(header.length));
            writeBinFile(coredumpFilename + "_gdb.bin", payload);
        }
        else
        {
            writeBinFile(coredumpFilename + "_gdb.bin", payload);
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }

    if (debugFlag)
    {
        std::cout << "save " << coredumpFilename + "_verify.bin"
                  << " for checksum verification" << std::endl;
    }
    std::cout << "save " << coredumpFilename + "_gdb.bin"
              << " for gdb analysis" << std::endl;

    return 0;
}

