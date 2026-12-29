#pragma once

#include "stad_container.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace nikolai {

// Current Nikolai 16aci AXM geometry recovered from the original resource
// loader. The index is sparse: zero means that an acoustic unit is absent.
constexpr std::uint32_t kNicolaiAxmRelativeOffset = 0x42DCD4;
constexpr std::size_t kNicolaiAxmIndexCount = 4356;
constexpr std::size_t kNicolaiAxmRecordSize = 0x18;

struct AxmRecord {
    std::array<std::uint8_t, kNicolaiAxmRecordSize> raw{};
};

class AxmIndex {
public:
    bool LoadNicolai16(const StadContainer& container, std::string& error);

    std::size_t EntryCount() const { return m_entryToRecord.size(); }
    std::size_t RecordCount() const { return m_records.size(); }
    std::uint32_t FirstRecordOffset() const { return m_firstRecordOffset; }
    std::uint32_t LastRecordOffset() const {
        return m_records.empty() ? 0 : FirstRecordOffset() +
                                             static_cast<std::uint32_t>((m_records.size() - 1) * kNicolaiAxmRecordSize);
    }
    std::uint32_t EntryOffset(std::size_t entry) const {
        return entry < m_entryOffsets.size() ? m_entryOffsets[entry] : 0;
    }
    const AxmRecord* RecordForEntry(std::size_t entry) const;
    const std::vector<AxmRecord>& Records() const { return m_records; }

private:
    std::vector<std::uint32_t> m_entryOffsets;
    std::vector<std::int32_t> m_entryToRecord;
    std::vector<AxmRecord> m_records;
    std::uint32_t m_firstRecordOffset = 0;
};

} // namespace nikolai
