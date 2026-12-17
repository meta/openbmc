#pragma once

#include <redfish_client/core/log_entry_mapper.hpp>

namespace redfish_client::core {

class CperMapper : public LogEntryMapper {
public:
  // Whether to carry the vendor's binary record (`DiagnosticData`) on the
  // event as `Extension.CPER.Raw`. Off by default: only platforms whose CPERs
  // include crashdumps (Vera onwards) need the binary downstream.
  enum class RawRecord
  {
      Drop,
      Keep
  };

  explicit CperMapper(RawRecord rawRecord = RawRecord::Drop) :
      rawRecord(rawRecord)
  {}

  bool canHandle(
    redfish_binding::LogEntry::LogEntry& entry) const override;

  void map(redfish_binding::LogEntry::LogEntry& entry) override;

private:
  RawRecord rawRecord;
};

} // redfish_client::core
