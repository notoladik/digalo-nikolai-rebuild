#include "acoustic_index.h"

#include <algorithm>
#include <cstring>

namespace nikolai {
namespace {

std::uint32_t ReadU32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

} // namespace

bool AxmIndex::LoadNicolai16(const StadContainer& container, std::string& error) {
    m_entryOffsets.clear();
    m_entryToRecord.clear();
    m_records.clear();
    m_firstRecordOffset = 0;

    const auto& header = container.Header();
    std::vector<std::uint8_t> indexBytes;
    const std::size_t indexBytesSize = kNicolaiAxmIndexCount * sizeof(std::uint32_t);
    if (!container.ReadResolved(header.slot0.sectionId,
                                0,
                                kNicolaiAxmRelativeOffset,
                                indexBytesSize,
                                indexBytes)) {
        error = "Nicolai AXM index is outside STAD slot 0";
        return false;
    }

    m_entryOffsets.resize(kNicolaiAxmIndexCount);
    m_entryToRecord.assign(kNicolaiAxmIndexCount, -1);
    std::uint32_t nextRecordOffset = 0;
    for (std::size_t entry = 0; entry < kNicolaiAxmIndexCount; ++entry) {
        const std::uint32_t offset = ReadU32(indexBytes, entry * sizeof(std::uint32_t));
        m_entryOffsets[entry] = offset;
        if (offset == 0) continue;
        if (nextRecordOffset == 0) {
            nextRecordOffset = offset;
            m_firstRecordOffset = offset;
        }
        if (offset != nextRecordOffset) {
            error = "Nicolai AXM index is not a contiguous 0x18-byte record table";
            m_entryOffsets.clear();
            m_entryToRecord.clear();
            m_firstRecordOffset = 0;
            return false;
        }
        m_entryToRecord[entry] = static_cast<std::int32_t>(m_records.size());
        nextRecordOffset += static_cast<std::uint32_t>(kNicolaiAxmRecordSize);
        std::vector<std::uint8_t> raw;
        const std::uint32_t recordRelativeOffset =
            kNicolaiAxmRelativeOffset + offset;
        if (recordRelativeOffset < kNicolaiAxmRelativeOffset ||
            recordRelativeOffset > header.slot0.size ||
            kNicolaiAxmRecordSize > header.slot0.size - recordRelativeOffset) {
            error = "Nicolai AXM record points outside the AXM resource";
            m_entryOffsets.clear();
            m_entryToRecord.clear();
            m_records.clear();
            m_firstRecordOffset = 0;
            return false;
        }
        if (!container.ReadResolved(header.slot0.sectionId,
                                    0,
                                    recordRelativeOffset,
                                    kNicolaiAxmRecordSize,
                                    raw)) {
            error = "Nicolai AXM record points outside STAD slot 0";
            m_entryOffsets.clear();
            m_entryToRecord.clear();
            m_records.clear();
            m_firstRecordOffset = 0;
            return false;
        }
        AxmRecord record;
        std::copy(raw.begin(), raw.end(), record.raw.begin());
        m_records.push_back(record);
    }

    if (m_records.empty()) {
        error = "Nicolai AXM index has no records";
        m_entryOffsets.clear();
        m_entryToRecord.clear();
        m_firstRecordOffset = 0;
        return false;
    }
    return true;
}

const AxmRecord* AxmIndex::RecordForEntry(std::size_t entry) const {
    if (entry >= m_entryToRecord.size() || m_entryToRecord[entry] < 0) return nullptr;
    return &m_records[static_cast<std::size_t>(m_entryToRecord[entry])];
}

} // namespace nikolai
