// Copyright (c) Meta Platforms, Inc. and affiliates.
#include <CLI/CLI.hpp>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <systemd/sd-bus.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include "InterfaceScanner.h"
#include "Log.h"
#include "Modbus.h"
#include "ModbusDevice.h"
#include "Msg.h"
#include "UnixSock.h"

using nlohmann::json;

struct ServiceExclusionBase {
  sd_bus* bus = nullptr;
  std::string serviceName;

  explicit ServiceExclusionBase(const std::string& svcName)
      : serviceName(svcName) {
    if (sd_bus_default_system(&bus) < 0) {
      throw std::runtime_error("Failed to open system bus");
    }
  }
  virtual ~ServiceExclusionBase() {
    sd_bus_unref(bus);
  }

  bool init() {
    if (!isServiceRunning()) {
      return false;
    }
    stopped_ = serviceAction(false);
    return stopped_;
  }
  void deinit() {
    if (stopped_) {
      serviceAction(true);
    }
    stopped_ = false;
  }

 private:
  bool stopped_ = false;

  bool isServiceRunning() {
    auto unitName = serviceName + ".service";
    auto stubbedUnitName =
        std::regex_replace(unitName, std::regex("\\."), "_2e");
    std::string objPath = "/org/freedesktop/systemd1/unit/" + stubbedUnitName;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    char* cstate = nullptr;
    int r = sd_bus_get_property_string(
        bus,
        "org.freedesktop.systemd1",
        objPath.c_str(),
        "org.freedesktop.systemd1.Unit",
        "UnitFileState",
        &error,
        &cstate);
    if (r < 0) {
      sd_bus_error_free(&error);
      return false;
    }
    std::string fileState(cstate);
    free(cstate);
    sd_bus_error_free(&error);
    if (fileState != "enabled") {
      return false;
    }

    error = SD_BUS_ERROR_NULL;
    cstate = nullptr;
    r = sd_bus_get_property_string(
        bus,
        "org.freedesktop.systemd1",
        objPath.c_str(),
        "org.freedesktop.systemd1.Unit",
        "ActiveState",
        &error,
        &cstate);
    if (r < 0) {
      sd_bus_error_free(&error);
      return false;
    }
    std::string activeState(cstate);
    free(cstate);
    sd_bus_error_free(&error);

    if (activeState != "active") {
      return false;
    }
    return true;
  }

 protected:
  virtual bool serviceAction(bool start) = 0;
};

struct RackmonExclusion : public ServiceExclusionBase {
  std::string tty;

  explicit RackmonExclusion(const std::string& ttyPath)
      : ServiceExclusionBase("rackmond"), tty(ttyPath) {}

  // Pause/resume just the port we are about to drive, leaving rackmond
  // polling the rest. The reply says whether rackmond manages this port:
  // if it does not, nothing was paused and there is nothing to wait for
  // or to resume afterwards.
  bool serviceAction(bool start) override {
    json req;
    req["type"] = start ? "resume" : "pause";
    req["device_path"] = tty;
    try {
      rackmonsvc::RackmonClient cli;
      json resp = json::parse(cli.request(req.dump()));
      std::string status;
      bool paused;
      resp.at("status").get_to(status);
      resp.at("data").get_to(paused);
      if (status != "SUCCESS") {
        std::cerr << "ACTION: " << req["type"] << " failed" << std::endl;
        return false;
      }
      return paused;
    } catch (const std::exception& e) {
      std::cerr << "Failed to " << req["type"].get<std::string>()
                << " rackmond on " << tty << ": " << e.what() << std::endl;
      return false;
    }
  }
};

struct PhosphorModbusExclusion : public ServiceExclusionBase {
  static constexpr auto kService = "xyz.openbmc_project.ModbusRTU";
  static constexpr auto kPortNamespace =
      "/xyz/openbmc_project/inventory/system/connector";
  static constexpr auto kPortInterface = "xyz.openbmc_project.Object.Enable";
  static constexpr auto kEnabled = "Enabled";
  static constexpr auto kMapperService = "xyz.openbmc_project.ObjectMapper";
  static constexpr auto kMapperPath = "/xyz/openbmc_project/object_mapper";
  static constexpr auto kMapperInterface = "xyz.openbmc_project.ObjectMapper";
  // How long to wait for the service to report back a value we wrote.
  static constexpr auto kSettleTimeout = std::chrono::seconds(5);
  static constexpr auto kSettlePoll = std::chrono::milliseconds(100);
  std::string ttyName;
  std::vector<std::string> changedPaths;

  explicit PhosphorModbusExclusion(const std::string& tty)
      : ServiceExclusionBase(kService),
        ttyName(std::filesystem::path(tty).filename()) {
    // DBus Object paths cannot have -.
    std::replace(ttyName.begin(), ttyName.end(), '-', '_');
  }

  bool changeProperty(const std::string& path, bool start) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r = sd_bus_set_property(
        bus,
        kService,
        path.c_str(),
        kPortInterface,
        kEnabled,
        &error,
        "b",
        static_cast<int>(start));
    if (r < 0) {
      std::cerr << "Failed to set " << kEnabled << " on " << path << ": "
                << (error.message ? error.message : "unknown error")
                << std::endl;
      sd_bus_error_free(&error);
      return false;
    }
    // The write only queues the change; the port is not ours until the
    // service reports the new value back.
    return waitForProperty(path, start);
  }

  bool stopMonitoring() {
    std::vector<std::string> portPaths;
    if (!getPortPaths(portPaths)) {
      return false;
    }
    for (const auto& path : portPaths) {
      if (std::filesystem::path(path).filename() != ttyName) {
        continue;
      }
      // Someone else already disabled the port. Leave it alone so we do
      // not re-enable it behind their back when we are done.
      bool enabled = false;
      if (!readProperty(path, enabled)) {
        startMonitoring();
        return false;
      }
      if (!enabled) {
        std::cerr << "Port " << path << " already disabled" << std::endl;
        continue;
      }
      // Record the port before writing it: a write which is accepted
      // but does not settle in time may still land, so it has to be
      // undone either way.
      changedPaths.push_back(path);
      if (!changeProperty(path, false)) {
        startMonitoring();
        return false;
      }
    }
    return !changedPaths.empty();
  }

  bool startMonitoring() {
    for (const auto& path : changedPaths) {
      changeProperty(path, true);
    }
    changedPaths.clear();
    return true;
  }

  bool serviceAction(bool start) override {
    return start ? startMonitoring() : stopMonitoring();
  }

 private:
  bool readProperty(const std::string& path, bool& value) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int enabled = 0;
    int r = sd_bus_get_property_trivial(
        bus,
        kService,
        path.c_str(),
        kPortInterface,
        kEnabled,
        &error,
        'b',
        &enabled);
    if (r < 0) {
      std::cerr << "Failed to read " << kEnabled << " on " << path << ": "
                << (error.message ? error.message : "unknown error")
                << std::endl;
      sd_bus_error_free(&error);
      return false;
    }
    sd_bus_error_free(&error);
    value = enabled != 0;
    return true;
  }

  // Poll the property until it reads back as expected. A write which is
  // accepted but never applied would otherwise leave us driving the bus
  // while the service is still polling it.
  bool waitForProperty(const std::string& path, bool expected) {
    auto deadline = std::chrono::steady_clock::now() + kSettleTimeout;
    while (true) {
      bool value = false;
      if (!readProperty(path, value)) {
        return false;
      }
      if (value == expected) {
        return true;
      }
      if (std::chrono::steady_clock::now() >= deadline) {
        std::cerr << "Timed out waiting for " << kEnabled << " on " << path
                  << " to become " << std::boolalpha << expected << std::endl;
        return false;
      }
      std::this_thread::sleep_for(kSettlePoll);
    }
  }

  // Enumerate the serial port connector objects exported under the inventory
  // connector namespace. They live under the service's inventory
  // ObjectManager, so ask the mapper for everything below the connector
  // namespace implementing Object.Enable.
  bool getPortPaths(std::vector<std::string>& portPaths) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    int r = sd_bus_call_method(
        bus,
        kMapperService,
        kMapperPath,
        kMapperInterface,
        "GetSubTreePaths",
        &error,
        &reply,
        "sias",
        kPortNamespace,
        0,
        1,
        kPortInterface);
    if (r < 0) {
      std::cerr << "Failed to enumerate ports under " << kPortNamespace << ": "
                << (error.message ? error.message : "unknown error")
                << std::endl;
      sd_bus_error_free(&error);
      return false;
    }

    r = sd_bus_message_enter_container(reply, SD_BUS_TYPE_ARRAY, "s");
    if (r < 0) {
      sd_bus_error_free(&error);
      sd_bus_message_unref(reply);
      return false;
    }
    const char* objPath = nullptr;
    while (sd_bus_message_read(reply, "s", &objPath) > 0) {
      portPaths.emplace_back(objPath);
    }
    sd_bus_message_exit_container(reply);

    sd_bus_error_free(&error);
    sd_bus_message_unref(reply);
    return true;
  }
};

// Coordinate utility processes before changing monitoring state. Device
// numbers make aliases of the same UART share one lock.
struct ModbusUtilLock {
  int fd = -1;

  explicit ModbusUtilLock(
      const std::string& device,
      const std::string& lockDirectory = "/run") {
    struct stat info{};
    if (::stat(device.c_str(), &info) < 0) {
      throw std::system_error(
          errno, std::generic_category(), "Cannot stat " + device);
    }
    if (!S_ISCHR(info.st_mode)) {
      throw std::runtime_error("Not a character device: " + device);
    }
    const auto path = lockDirectory + "/modbus-util-" +
        std::to_string(major(info.st_rdev)) + "-" +
        std::to_string(minor(info.st_rdev)) + ".lock";
    fd = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
      throw std::system_error(
          errno, std::generic_category(), "Cannot open lock " + path);
    }
    if (::flock(fd, LOCK_EX | LOCK_NB) < 0) {
      const int error = errno;
      ::close(fd);
      fd = -1;
      if (error == EWOULDBLOCK || error == EAGAIN) {
        throw std::runtime_error(
            "Serial port " + device +
            " is busy (another modbus-util is running)");
      }
      throw std::system_error(
          error, std::generic_category(), "Cannot lock " + device);
    }
  }

  ModbusUtilLock(const ModbusUtilLock&) = delete;
  ModbusUtilLock& operator=(const ModbusUtilLock&) = delete;

  ~ModbusUtilLock() {
    ::close(fd);
    // Keep the file: unlinking could let processes lock different inodes.
  }
};

struct ServiceExclusion {
  std::unique_ptr<RackmonExclusion> rackmonLock;
  std::unique_ptr<PhosphorModbusExclusion> modbusLock;
  explicit ServiceExclusion(const std::string& tty)
      : rackmonLock(std::make_unique<RackmonExclusion>(tty)),
        modbusLock(std::make_unique<PhosphorModbusExclusion>(tty)) {
    bool rackmonPaused = rackmonLock->init();
    modbusLock->init();

    if (rackmonPaused) {
      // Wait for the service to settle down after we've paused it.
      std::this_thread::sleep_for(std::chrono::seconds(5));
    }
  }

  ~ServiceExclusion() {
    modbusLock->deinit();
    rackmonLock->deinit();
  }
};

static void devInitialize(rackmon::Modbus& dev, const json& intf) {
  dev.initialize(intf);
  if (!dev.isPresent()) {
    throw std::runtime_error("Device creation failed!");
  }
}

void rawCommand(
    const json& intf,
    const std::string& cmd,
    size_t respLen,
    rackmon::Parity parity,
    int timeout) {
  rackmon::Modbus dev;
  devInitialize(dev, intf);
  rackmon::Msg req;
  rackmon::Msg resp;
  resp.len = respLen;
  for (const char* c = cmd.c_str(); c[0] != '\0' && c[1] != '\0'; c += 2) {
    char v[3] = {c[0], c[1], '\0'};
    req << uint8_t(std::stoi(v, 0, 16));
  }
  try {
    dev.command(req, resp, 0, rackmon::ModbusTime(timeout), parity);
  } catch (std::exception& e) {
    std::cerr << "ERROR: " << e.what() << std::endl;
    return;
  }
  // command would strip out CRC, include it to our output so
  // we have everything to debug in case we are debugging CRC
  // issues.
  resp.len += 2;
  std::cout << resp << std::endl;
}

void readCommand(
    const json& intf,
    uint8_t deviceAddr,
    uint16_t registerOffset,
    uint16_t registerCount,
    rackmon::Parity parity,
    int timeout) {
  rackmon::Modbus dev;
  devInitialize(dev, intf);
  std::vector<uint16_t> regs(registerCount);
  rackmon::ReadHoldingRegistersReq req(
      deviceAddr, registerOffset, registerCount);
  rackmon::ReadHoldingRegistersResp resp(deviceAddr, regs);
  try {
    dev.command(req, resp, 0, rackmon::ModbusTime(timeout), parity);
  } catch (std::exception& e) {
    std::cerr << "ERROR: " << e.what() << std::endl;
    return;
  }
  for (size_t i = 0; i < regs.size(); i++) {
    std::cout << "0x" << std::hex << std::setfill('0') << std::setw(4)
              << regs[i] << " ";
  }
  std::cout << std::endl;
}

void writeCommand(
    const json& intf,
    uint8_t deviceAddr,
    uint16_t registerOffset,
    std::vector<uint16_t>& values,
    rackmon::Parity parity,
    int timeout) {
  rackmon::Modbus dev;
  devInitialize(dev, intf);
  try {
    if (values.size() == 1) {
      rackmon::WriteSingleRegisterReq req(
          deviceAddr, registerOffset, values[0]);
      rackmon::WriteSingleRegisterResp resp(deviceAddr, registerOffset);
      dev.command(req, resp, 0, rackmon::ModbusTime(timeout), parity);
    } else {
      rackmon::WriteMultipleRegistersReq req(deviceAddr, registerOffset);
      for (uint16_t val : values) {
        req << val;
      }
      rackmon::WriteMultipleRegistersResp resp(
          deviceAddr, registerOffset, values.size());
      dev.command(req, resp, 0, rackmon::ModbusTime(timeout), parity);
    }
  } catch (std::exception& e) {
    std::cerr << "ERROR: " << e.what() << std::endl;
    return;
  }
}

json getJSON(const std::string& fileName) {
  std::ifstream ifs(fileName);
  json contents;
  try {
    ifs >> contents;
  } catch (const nlohmann::json::parse_error& ex) {
    logError << "Error loading: " << fileName << " byte: " << ex.byte
             << std::endl;
    throw;
  }
  ifs.close();
  return contents;
};

rackmon::RegisterMapDatabase loadDatabase(const std::string& regMapPath) {
  rackmon::RegisterMapDatabase db;
  if (std::filesystem::is_directory(regMapPath)) {
    for (auto const& dir_entry :
         std::filesystem::directory_iterator{regMapPath}) {
      db.load(getJSON(dir_entry.path().string()));
    }
  } else {
    db.load(getJSON(regMapPath));
  }
  return db;
}

void dataCommand(
    const json& intf,
    const std::string& regMapPath,
    bool readData) {
  auto dev = std::make_shared<rackmon::Modbus>();
  devInitialize(*dev, intf);
  rackmon::RegisterMapDatabase db = loadDatabase(regMapPath);

  rackmon::ModbusDeviceInventory devices;
  rackmon::InterfaceScanner scanner(
      dev, devices, db, rackmon::PollThreadTime(0), true);
  scanner.fullScan();
  json jdata;
  auto allDevices = devices.getAllModbusDevices();
  if (readData) {
    scanner.updateDeviceRegisters();
    std::transform(
        allDevices.begin(),
        allDevices.end(),
        std::back_inserter(jdata),
        [](const auto& kv) { return kv->getValueData(); });
  } else {
    std::transform(
        allDevices.begin(),
        allDevices.end(),
        std::back_inserter(jdata),
        [](const auto& kv) { return kv->getInfo(); });
  }
  std::string sdata = jdata.dump(4);
  std::cout << sdata << std::endl;
}

int main(int argc, char* argv[]) {
  ::google::InitGoogleLogging(argv[0]);
  std::map<std::string, rackmon::Parity> parityMap = {
      {"ODD", rackmon::Parity::ODD},
      {"EVEN", rackmon::Parity::EVEN},
      {"NONE", rackmon::Parity::NONE},
  };

  CLI::App app("Modbus Raw Interface");

  std::string tty{};
  app.add_option("--tty", tty, "TTY Interface to use")->required();
  int minDelay = 2;
  app.add_option(
         "--min-delay", minDelay, "Minimum delay (ms) between transactions")
      ->capture_default_str();
  CLI::App* raw =
      app.add_subcommand("raw", "Execute a Raw command like 0d0300000001");
  std::string cmd{};
  raw->add_option("command", cmd, "Command to send (hex)")->required();
  size_t respLen = 0;
  raw->add_option(
         "-x,--expected-bytes",
         respLen,
         "Expected response length (including 2b CRC)")
      ->required();
  std::string parityStr = "EVEN";
  raw->add_option("--parity", parityStr, "Parity")
      ->check(CLI::IsMember({"ODD", "EVEN", "NONE"}))
      ->capture_default_str();
  int baudrate = 19200;
  raw->add_option("--baudrate", baudrate, "Baudrate")->capture_default_str();
  int timeout = 0;
  raw->add_option("-t,--timeout", timeout, "Transaction Timeout (ms)")
      ->capture_default_str();

  CLI::App* data = app.add_subcommand("data", "Get Data from device");
  std::string regMapPath{};
  data->add_option("-r,--regmap", regMapPath, "Register Map JSON")->required();

  CLI::App* discover =
      app.add_subcommand("discover", "Discover devices without reading data");
  std::string discoverRegMapPath{};
  discover->add_option("-r,--regmap", discoverRegMapPath, "Register Map JSON")
      ->required();

  auto addCommonOpts = [&](CLI::App* sub,
                           int& addr,
                           int& reg,
                           std::string& par,
                           int& baud,
                           int& tout) {
    sub->add_option("addr", addr, "Device address")->required();
    sub->add_option("register", reg, "Register offset")->required();
    sub->add_option("--parity", par, "Parity")
        ->check(CLI::IsMember({"ODD", "EVEN", "NONE"}))
        ->capture_default_str();
    sub->add_option("--baudrate", baud, "Baudrate")->capture_default_str();
    sub->add_option("-t,--timeout", tout, "Transaction Timeout (ms)")
        ->capture_default_str();
  };

  int rAddr = 0, rReg = 0, rBaud = 19200, rTimeout = 0, rCount = 1;
  std::string rParity = "EVEN";
  CLI::App* read = app.add_subcommand("read", "Read holding register(s)");
  addCommonOpts(read, rAddr, rReg, rParity, rBaud, rTimeout);
  read->add_option("-c,--count", rCount, "Number of registers to read")
      ->capture_default_str();

  int wAddr = 0, wReg = 0, wBaud = 19200, wTimeout = 0;
  std::vector<uint16_t> wValues;
  std::string wParity = "EVEN";
  CLI::App* write = app.add_subcommand("write", "Write holding register(s)");
  addCommonOpts(write, wAddr, wReg, wParity, wBaud, wTimeout);
  write->add_option("values", wValues, "Value(s) to write")->required();

  CLI11_PARSE(app, argc, argv);

  try {
    // Release the UART lock after ServiceExclusion attempts to restore
    // monitoring.
    ModbusUtilLock portLock(tty);
    // Scoped to the try so that any failure destroys it, resuming
    // monitoring, before we report the error and exit.
    ServiceExclusion serviceExclusion(tty);
    json intf;
    intf["device_path"] = tty;
    if (*raw) {
      intf["baudrate"] = baudrate;
      intf["min_delay"] = minDelay;
      rackmon::Parity parity = parityMap.at(parityStr);
      rawCommand(intf, cmd, respLen, parity, timeout);
    } else if (*data) {
      intf["baudrate"] = 19200;
      intf["min_delay"] = 3;
      dataCommand(intf, regMapPath, true);
    } else if (*discover) {
      intf["baudrate"] = 19200;
      intf["min_delay"] = 3;
      dataCommand(intf, discoverRegMapPath, false);
    } else if (*read) {
      intf["baudrate"] = rBaud;
      intf["min_delay"] = minDelay;
      readCommand(intf, rAddr, rReg, rCount, parityMap.at(rParity), rTimeout);
    } else if (*write) {
      intf["baudrate"] = wBaud;
      intf["min_delay"] = minDelay;
      writeCommand(intf, wAddr, wReg, wValues, parityMap.at(wParity), wTimeout);
    }
  } catch (const std::exception& e) {
    // Do not let this escape main: std::terminate would skip the
    // exclusion's destructor and leave monitoring paused.
    std::cerr << "ERROR: " << e.what() << std::endl;
    return 1;
  }

  return 0;
}
