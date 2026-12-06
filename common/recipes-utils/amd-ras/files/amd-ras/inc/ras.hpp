#ifndef RAS_H
#define RAS_H


#include "cper.hpp"
#include <boost/asio/steady_timer.hpp>
#include <boost/asio.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>
#include <filesystem>
#include <fstream>
#include <gpiod.hpp>
#include <mutex>
#include <charconv>
#include <nlohmann/json.hpp>
#include <phosphor-logging/log.hpp>
#include <regex>
#include <sdbusplus/asio/connection.hpp>
#include <sdbusplus/asio/object_server.hpp>

extern "C" {
#include "apml.h"
#include "esmi_cpuid_msr.h"
#include "esmi_mailbox.h"
#ifdef APML_NDA
#include "esmi_mailbox_nda.h"
#endif
#include "esmi_rmi.h"
}

#define GENOA_FAMILY_ID (0x19)
#define TURIN_FAMILY_ID (0x1A)
#define MCA_POLLING_PERIOD (3)
#define DRAM_CECC_POLLING_PERIOD (5)
#define PCIE_AER_POLLING_PERIOD (7)

#define MCA_ERR (0)
#define DRAM_CECC_ERR (1)
#define PCIE_ERR (2)
#define POLLING_MODE (0)
#define INTERRUPT_MODE (1)
#define ERROR_THRESHOLD_VAL (1)

#define PCIE_ERROR_THRESHOLD (32)
#define DRAM_CECC_ERROR_THRESHOLD (16)
#define MCA_ERROR_THRESHOLD (8)
#define FATAL_ERROR (1)
#define MCA_ERR_OVERFLOW (8)
#define DRAM_CECC_ERR_OVERFLOW (16)
#define PCIE_ERR_OVERFLOW (32)

#define APML_INIT_DONE_FILE ("/tmp/apml_init_complete")
#define SBRMI_CONTROL_REGISTER (0x1)

#define BLOCK_ID_1 (1)
#define BLOCK_ID_2 (2)
#define BLOCK_ID_3 (3)
#define BLOCK_ID_23 (23)
#define BLOCK_ID_24 (24)
#define BLOCK_ID_33 (33)
#define BLOCK_ID_36 (36)
#define BLOCK_ID_37 (37)
#define BLOCK_ID_38 (38)
#define BLOCK_ID_39 (39)
#define BLOCK_ID_40 (40)
#if defined(FBOSSLITE)
#define COMMAND_NUM_OF_CPU "echo -n 1"
#else
#define COMMAND_NUM_OF_CPU ("/sbin/fw_printenv -n num_of_cpu")
#endif
#define COMMAND_LEN (3)
#define MAX_MCA_BANKS (32)
#define TWO_SOCKET (2)
#define SHIFT_24 (24)
#define SHIFT_32 (32)
#define CMD_BUFF_LEN (256)
#define BASE_16 (16)
#define MAX_RETRIES (10)
#if defined(FIRERANGE_CPU)
/* Fire Range platform uses SBRMIx06 for RAS Status register (PPR 3.14) */
#define RAS_STATUS_REGISTER (0x06)
#else
#define RAS_STATUS_REGISTER (0x4C)
#endif
#define index_file ("/var/lib/amd-ras/current_index")
#define config_file ("/var/lib/amd-ras/config_file")
#if defined(FBOSSLITE)
#define COMMAND_BOARD_ID ("/usr/bin/weutil 2>/dev/null | awk -F': *' '/^Product Name:/{p=$2} /^Product Serial Number:/{s=$2} END{if(p || s) print p, s}'")
#else
#define COMMAND_BOARD_ID ("/sbin/fw_printenv -n board_id")
#endif
#define BAD_DATA (0xBAADDA7A)
#define PCIE_VENDOR_ID (0x1022)
#define RUNTIME_MCA_ERR ("RUNTIME_MCA_ERROR")
#define RUNTIME_PCIE_ERR ("RUNTIME_PCIE_ERROR")
#define RUNTIME_DRAM_ERR ("RUNTIME_DRAM_ERROR")
#define FATAL_ERR ("FATAL")
#define EVENT_SUBSCRIPTION_FILE ("/var/lib/bmcweb/eventservice_config.json")

#define WARM_RESET (0)
#define COLD_RESET (1)
#define NO_RESET (2)

#define MI300A_MODEL_NUMBER (0x90)
#define MI300C_MODEL_NUMBER (0x80)
#define EMBFRG_MODEL_NUMBER (0x44)
#define TURIN_UMC_HW_ID (0x96)
#define MASK_11_TO_0 (0xFFF)
#define MASK_0X0F (0x0F)

#define SYS_RESET ("SYS_RST")
#define RSMRST ("RSMRST")
#define BIT_MASK (1)
namespace boost {
    namespace asio {
        using deadline_timer = steady_timer;
    }
}
void RunTimeErrorPolling();
oob_status_t SetMcaOobConfig();
oob_status_t SetPcieOobConfig();
oob_status_t McaErrThresholdEnable();
oob_status_t PcieErrThresholdEnable();
void RunTimeErrorInfoCheck(uint8_t, uint8_t);
void write_to_cper_file(std::string);
void ErrorPollingHandler(uint8_t, uint16_t);
void CreateDbusInterface();
void performPlatformInitialization();
void startFrgApmlStatusPoll(boost::asio::io_context& io);

// v2 libgpiod func declarations
bool requestGPIOEvents_up(
    const std::string& name, const std::function<void()>& handler,
    std::optional<gpiod::line_request>& gpioLine,
    boost::asio::posix::stream_descriptor& gpioEventDescriptor);

bool harvest_ras_errors(uint8_t, std::string);

void P0AlertEventHandler_up();
void P1AlertEventHandler_up();
void P0PmicAfEventHandler_up();
void P0PmicGlEventHandler_up();
void P1PmicAfEventHandler_up();
void P1PmicGlEventHandler_up();
void HPMFPGALockoutEventHandler_up();

template <typename T>
void calculate_time_stamp(const std::shared_ptr<T>&);
template <typename T>
void write_to_cper_file(const std::shared_ptr<T>&,const std::string& , uint16_t);
template <typename T>
void dump_cper_header_section(const std::shared_ptr<T>&, uint16_t, uint32_t,
                              const std::string&);
template <typename T>
void dump_error_descriptor_section(const std::shared_ptr<T>&, uint16_t,
                                   const std::string&, uint32_t*);
template <typename T>
void dump_proc_error_section(const std::shared_ptr<T>&, uint8_t,
                             struct ras_rt_valid_err_inst, uint8_t, uint16_t,
                             uint32_t*, uint64_t*);
template <typename T>
void dump_pcie_error_info_section(const std::shared_ptr<T>&, uint16_t,
                                  uint16_t);
template <typename T>
void dump_proc_error_info_section(const std::shared_ptr<T>&, uint8_t, uint16_t,
                                  uint64_t*, uint32_t);
void exportCrashdumpToDBus(int, const ERROR_TIME_STAMP&);
oob_status_t read_register(uint8_t , uint32_t, uint8_t* );
void write_register(uint8_t, uint32_t, uint32_t);
template <typename T>
T getProperty(sdbusplus::bus_t& bus, const char* service, const char* path,
              const char* interface, const char* propertyName);

extern boost::asio::io_context io;
extern std::vector<uint8_t> BlockId;
extern std::optional<gpiod::line_request> P0_apmlAlertLine_up;
extern std::optional<gpiod::line_request> P1_apmlAlertLine_up;
extern std::optional<gpiod::line_request> P0_pmicAfAlertLine_up;
extern std::optional<gpiod::line_request> P0_pmicGlAlertLine_up;
extern std::optional<gpiod::line_request> P1_pmicAfAlertLine_up;
extern std::optional<gpiod::line_request> P1_pmicGlAlertLine_up;
extern std::optional<gpiod::line_request> HPMFPGALockoutAlertLine_up;

extern boost::asio::posix::stream_descriptor P0_apmlAlertEvent_up;
extern boost::asio::posix::stream_descriptor P1_apmlAlertEvent_up;
extern boost::asio::posix::stream_descriptor P0_pmicAfAlertEvent_up;
extern boost::asio::posix::stream_descriptor P0_pmicGlAlertEvent_up;
extern boost::asio::posix::stream_descriptor P1_pmicAfAlertEvent_up;
extern boost::asio::posix::stream_descriptor P1_pmicGlAlertEvent_up;
extern boost::asio::posix::stream_descriptor HPMFPGALockoutAlertEvent_up;

extern boost::asio::deadline_timer* McaErrorPollingEvent;
extern boost::asio::deadline_timer* DramCeccErrorPollingEvent;
extern boost::asio::deadline_timer* PcieAerErrorPollingEvent;

extern uint8_t p0_info;
extern uint8_t p1_info;
extern int num_of_proc;

extern unsigned int board_id;
extern uint64_t RecordId;

extern uint32_t p0_ucode;
extern uint32_t p1_ucode;
extern uint64_t p0_ppin;
extern uint64_t p1_ppin;

extern uint32_t p0_eax, p0_ebx, p0_ecx, p0_edx;
extern uint32_t p1_eax, p1_ebx, p1_ecx, p1_edx;
extern uint32_t err_count;
extern uint8_t ProgId;
extern uint32_t FamilyId;
extern uint32_t ModelId;
extern bool apmlInitialized;
constexpr std::string_view kRasDir = "/var/lib/amd-ras/";
constexpr std::string_view dramCeccErrorFile =
    "/var/lib/amd-ras/dram_cecc_error.json";

extern std::vector<std::pair<std::string, uint64_t>> P0_DimmEccCount;
extern std::vector<std::pair<std::string, uint64_t>> P1_DimmEccCount;

#endif
