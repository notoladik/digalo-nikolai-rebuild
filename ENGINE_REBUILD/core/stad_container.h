#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nikolai {

struct StadVoice {
    std::size_t index = 0;
    std::string name;
};

struct StadSegment {
    std::uint32_t sectionId = 0;
    std::uint32_t fileOffset = 0;
    std::uint32_t size = 0;
};

struct StadHeader {
    // The first six DWORDs describe two address-space slots. The original
    // runtime keeps them in one 0x60-byte map record and resolves a pointer
    // with (sectionId, slot, relativeOffset).
    StadSegment slot0;
    StadSegment slot1;
    std::uint32_t tableOffset = 0;
    std::uint64_t fileSize = 0;
};

class StadContainer {
public:
    bool Open(const std::filesystem::path& path, std::string& error);

    const StadHeader& Header() const { return m_header; }
    const std::vector<StadVoice>& Voices() const { return m_voices; }

    const StadVoice* FindVoice(const std::string& name) const;

    // Resolve a STAD pointer to an absolute file range. This mirrors the
    // bounds check in FUN_10008980 without exposing raw pointers.
    bool Resolve(std::uint32_t sectionId,
                 std::uint32_t slot,
                 std::uint32_t relativeOffset,
                 std::size_t length,
                 std::size_t& fileOffset) const;

    // Copy a checked section-relative range into an owned buffer.
    bool ReadResolved(std::uint32_t sectionId,
                      std::uint32_t slot,
                      std::uint32_t relativeOffset,
                      std::size_t length,
                      std::vector<std::uint8_t>& output) const;

private:
    StadHeader m_header;
    std::vector<StadVoice> m_voices;
    std::vector<std::uint8_t> m_data;
};

} // namespace nikolai
