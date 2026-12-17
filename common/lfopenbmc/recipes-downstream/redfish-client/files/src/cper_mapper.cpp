#include <redfish_client/core/cper_mapper.hpp>
#include <phosphor-logging/lg2.hpp>
#include <phosphor-logging/commit.hpp>
#include <xyz/openbmc_project/Logging/Extension/CPER/Processed/common.hpp>
#include <xyz/openbmc_project/Logging/Extension/CPER/Raw/common.hpp>
#include <xyz/openbmc_project/State/CPER/event.hpp>
#include "redfish-binding/LogEntry_EventSeverity.hpp"
#include "redfish-binding/LogEntry_LogDiagnosticDataTypes.hpp"

#include <sodium.h>

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace redfish_client::core {

namespace
{

using EventSeverity = redfish_binding::LogEntry::EventSeverity;
using DiagnosticDataTypes = redfish_binding::LogEntry::LogDiagnosticDataTypes;
using Processed =
    sdbusplus::common::xyz::openbmc_project::logging::extension::cper::Processed;
using Raw =
    sdbusplus::common::xyz::openbmc_project::logging::extension::cper::Raw;
using ContentType =
    sdbusplus::common::xyz::openbmc_project::logging::cper::Types::ContentType;

// Redfish carries `LogEntry.DiagnosticData` as standard padded base64, which is
// what NVIDIA's HMC sends. The whole payload must decode: no ignored
// characters, no extra padding, no trailing data.
std::optional<std::vector<uint8_t>> decodeBase64(std::string_view encoded)
{
    std::vector<uint8_t> decoded(encoded.size() / 4 * 3 + 3);
    size_t decodedLength = 0;
    if (sodium_base642bin(decoded.data(), decoded.size(), encoded.data(),
                          encoded.size(), nullptr, &decodedLength, nullptr,
                          sodium_base64_VARIANT_ORIGINAL) != 0)
    {
        return std::nullopt;
    }
    decoded.resize(decodedLength);
    return decoded;
}

// The raw record, when the vendor embeds it as `DiagnosticData` (NVIDIA's HMC
// does). Only CPER content types qualify; an absent type means a whole record,
// as in `makeProcessed`.
std::optional<Raw::properties_t> makeRaw(
    redfish_binding::LogEntry::LogEntry& entry)
{
    auto& diagnosticData = entry.getDiagnosticData();
    if (!diagnosticData.hasValue())
    {
        return std::nullopt;
    }
    if (auto& diagnosticDataType = entry.getDiagnosticDataType();
        diagnosticDataType.hasValue() &&
        diagnosticDataType.value() != DiagnosticDataTypes::CPER &&
        diagnosticDataType.value() != DiagnosticDataTypes::CPERSection)
    {
        return std::nullopt;
    }

    auto bytes = decodeBase64(diagnosticData.value());
    if (!bytes.has_value())
    {
        lg2::warning("Dropping CPER DiagnosticData that is not valid base64");
        return std::nullopt;
    }
    Raw::properties_t raw{};
    raw.data = std::move(bytes.value());
    return raw;
}

template <typename T>
T makeCPER(const auto& source, const auto& cper)
{
    return T("SOURCE", sdbusplus::object_path(source), "CPER",
             cper.toJson().dump());
}

// Build the `Extension.CPER.Processed` properties from the vendor's Redfish
// LogEntry. The vendor hands us CPER that is already decoded, so this maps
// json onto the extension directly rather than going through
// `Logging.CPER.Processor.Process`, which is the ingress for producers holding
// CPER binary.
Processed::properties_t makeProcessed(redfish_binding::LogEntry::LogEntry& entry,
                                      redfish_binding::LogEntry::CPER& cper)
{
    Processed::properties_t props;

    // Only CPER and CPERSection of the Redfish enum describe CPER content; the
    // rest (Manager, PreOS, OS, OEM) are unrelated diagnostic payloads and
    // never reach here, because `canHandle` gates on the CPER object. Absent
    // or unrecognised means a whole record, which is what an entry carrying a
    // NotificationType is.
    props.diagnostic_data_type = ContentType::CPER;
    if (auto& diagnosticDataType = entry.getDiagnosticDataType();
        diagnosticDataType.hasValue() &&
        diagnosticDataType.value() == DiagnosticDataTypes::CPERSection)
    {
        props.diagnostic_data_type = ContentType::CPERSection;
    }

    // A GUID only applies to one of the two content types, so the vendor omits
    // the inapplicable one. The interface documents an empty string -- also the
    // generated default -- as "not applicable or unavailable".
    if (auto& notificationType = cper.getNotificationType();
        notificationType.hasValue())
    {
        props.notification_type = notificationType.value();
    }
    if (auto& sectionType = cper.getSectionType(); sectionType.hasValue())
    {
        props.section_type = sectionType.value();
    }

    // `Oem` is a{ss}: vendor namespace -> a Redfish json object serialized as a
    // string. `Resource::Oem` declares no typed properties, so every vendor key
    // lands in the binding's leftover map and `toJson` returns it intact.
    if (auto& oem = cper.getOem(); oem.hasValue())
    {
        const auto oemJson = oem.value().toJson();
        if (oemJson.is_object())
        {
            for (const auto& [vendor, value] : oemJson.items())
            {
                props.oem[vendor] = value.dump();
            }
        }
    }

    return props;
}

std::optional<std::string> cperOemNvidiaHandler(const nlohmann::json& entryJson)
{
    try
    {
        const auto& cperOemNvidia = entryJson.at("CPER").at("Oem").at("Nvidia");

        if (cperOemNvidia.contains("Pcie"))
        {
            const auto& pcie = cperOemNvidia["Pcie"];
            if (pcie.contains("DeviceID"))
            {
                const auto& deviceId = pcie["DeviceID"];
                if (deviceId.contains("PrimaryOrDeviceBusNumber") &&
                    deviceId.contains("DeviceNumber") &&
                    deviceId.contains("FunctionNumber"))
                {
                    return std::format(
                        "pcie-b{}-d{}-f{}",
                        deviceId["PrimaryOrDeviceBusNumber"].get<int>(),
                        deviceId["DeviceNumber"].get<int>(),
                        deviceId["FunctionNumber"].get<int>());
                }
            }
        }
        // NvidiaEvent is an OEM event format supported in NVIDIA VERA systems.
        else if (cperOemNvidia.contains("NvidiaEvent"))
        {
            const auto& nvEvent = cperOemNvidia.at("NvidiaEvent");

            if (!nvEvent.contains("EventHeader") || !nvEvent.contains("EventInfo"))
            {
                return std::nullopt;
            }

            const auto& eventHeader = nvEvent.at("EventHeader");
            const auto& eventInfo = nvEvent.at("EventInfo");

            if (!eventHeader.contains("SourceDeviceType"))
            {
                return std::nullopt;
            }

            if (eventHeader["SourceDeviceType"] == "CPU")
            {
                if (!eventInfo.contains("Cpu")) {
                    return std::nullopt;
                }
                if (!eventInfo["Cpu"].contains("SocketNum")) {
                    return std::nullopt;
                }
                return std::format("CPU{}", eventInfo["Cpu"]["SocketNum"].get<int>());
            }
            else if (eventHeader["SourceDeviceType"] == "GPU")
            {
                return std::string("GPU");
            }
        }
    }
    catch (...)
    {
        // silent catch, just return null at end of function.
    }

    return std::nullopt;
}

} // anonymous namespace

bool CperMapper::canHandle(
      redfish_binding::LogEntry::LogEntry& entry) const {
  return entry.getCPER().hasValue();
}

void CperMapper::map(
    redfish_binding::LogEntry::LogEntry& entry) {
  namespace CPER = sdbusplus::error::xyz::openbmc_project::state::CPER;

  auto& maybeCPER = entry.getCPER();
  auto& maybeLinks = entry.getLinks();

  std::string source = [&]() -> std::string {
      if (maybeLinks.hasValue()) {
          auto& origin = maybeLinks.value().getOriginOfCondition();
          if (origin.hasValue() &&
              origin.value().getOdataId().hasValue()) {
              return origin.value().getOdataId().value();
          }
      }

      auto findSource = cperOemNvidiaHandler(entry.toJson());
      if (findSource) {
          return *findSource;
      }

      return "Unknown Source";
  }();

  auto eventSeverity = entry.getSeverity().hasValue()
                           ? entry.getSeverity().value()
                           : EventSeverity::Critical;

  // The CPER metadata rides an extension interface so that bmcweb can render
  // it as a Redfish `CPER` object. The `CPER` AdditionalData string stays for
  // now: consumers that parse it out of `messageArgs` have not migrated to the
  // extension yet.
  auto processed = makeProcessed(entry, maybeCPER.value());
  // The vendor's decode is not the only copy downstream needs: decoders such
  // as NVCPERTool read the binary record, so carry it when the platform asks.
  auto raw = rawRecord == RawRecord::Keep ? makeRaw(entry) : std::nullopt;

  auto commitEvent = [&](auto&& event) {
      event.extend(processed);
      if (raw.has_value())
      {
          event.extend(raw.value());
      }
      lg2::commit(std::move(event));
  };

  if (eventSeverity == EventSeverity::Critical) {
      commitEvent(makeCPER<CPER::GenericCPERFault>(source, maybeCPER.value()));
  } else {
      commitEvent(
          makeCPER<CPER::GenericCPERWarning>(source, maybeCPER.value()));
  }
}

} // redfish_client::core
