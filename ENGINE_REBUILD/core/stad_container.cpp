#include "stad_container.h"

#include <algorithm>
#include <fstream>

namespace nikolai {
namespace {

std::uint32_t ReadU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::string FixedString(const std::vector<std::uint8_t>& data,
                        std::size_t offset,
                        std::size_t size) {
    const auto begin = data.begin() + static_cast<std::ptrdiff_t>(offset);
    const auto end = begin + static_cast<std::ptrdiff_t>(size);
    const auto nul = std::find(begin, end, 0);
    return std::string(begin, nul);
}

} // namespace

bool StadContainer::Open(const std::filesystem::path& path, std::string& error) {
    m_header = {};
    m_voices.clear();
    m_data.clear();

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "cannot open " + path.string();
        return false;
    }

    const auto end = file.tellg();
    if (end < 0 || end < 0x20) {
        error = "file is too small for a STAD header";
        return false;
    }
    const std::size_t fileSize = static_cast<std::size_t>(end);
    std::vector<std::uint8_t> data(fileSize);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!file) {
        error = "cannot read " + path.string();
        return false;
    }

    m_header.slot0.size = ReadU32(data, 0);
    m_header.slot1.size = ReadU32(data, 4);
    m_header.slot0.sectionId = ReadU32(data, 8);
    m_header.slot0.fileOffset = ReadU32(data, 12);
    m_header.slot1.sectionId = ReadU32(data, 16);
    m_header.slot1.fileOffset = ReadU32(data, 20);
    m_header.tableOffset = 0x20;
    m_header.fileSize = fileSize;

    // STAD-2004 stores fixed-size voice names immediately after the 0x20-byte
    // root header. The actual voice data is reached through section-relative
    // pointers and is not assumed to be PCM here.
    const std::size_t maxTableBytes = std::min<std::size_t>(0x400, fileSize - m_header.tableOffset);
    const std::size_t voiceCount = maxTableBytes / 16;
    for (std::size_t i = 0; i < voiceCount; ++i) {
        const std::string name = FixedString(data, m_header.tableOffset + i * 16, 16);
        if (!name.empty()) m_voices.push_back({i, name});
    }

    if (m_header.slot0.sectionId == 0 ||
        m_header.slot0.sectionId != m_header.slot1.sectionId ||
        m_header.slot0.fileOffset > fileSize ||
        m_header.slot1.fileOffset > fileSize ||
        m_header.slot0.size > fileSize - m_header.slot0.fileOffset ||
        m_header.slot1.size > fileSize - m_header.slot1.fileOffset) {
        error = "invalid STAD section map";
        return false;
    }
    if (!FindVoice("Nicolai")) {
        error = "STAD container has no Nicolai voice entry";
        return false;
    }
    m_data = std::move(data);
    return true;
}

const StadVoice* StadContainer::FindVoice(const std::string& name) const {
    for (const auto& voice : m_voices) {
        if (voice.name == name) return &voice;
    }
    return nullptr;
}

bool StadContainer::Resolve(std::uint32_t sectionId,
                            std::uint32_t slot,
                            std::uint32_t relativeOffset,
                            std::size_t length,
                            std::size_t& fileOffset) const {
    const StadSegment* segment = nullptr;
    if (slot == 0) {
        segment = &m_header.slot0;
    } else if (slot == 1) {
        segment = &m_header.slot1;
    } else {
        return false;
    }
    if (segment->sectionId != sectionId || relativeOffset > segment->size) {
        return false;
    }
    if (length > static_cast<std::size_t>(segment->size - relativeOffset)) {
        return false;
    }
    fileOffset = static_cast<std::size_t>(segment->fileOffset) + relativeOffset;
    return fileOffset <= m_data.size() && length <= m_data.size() - fileOffset;
}

bool StadContainer::ReadResolved(std::uint32_t sectionId,
                                  std::uint32_t slot,
                                  std::uint32_t relativeOffset,
                                  std::size_t length,
                                  std::vector<std::uint8_t>& output) const {
    output.clear();
    std::size_t fileOffset = 0;
    if (!Resolve(sectionId, slot, relativeOffset, length, fileOffset)) {
        return false;
    }
    output.insert(output.end(), m_data.begin() + static_cast<std::ptrdiff_t>(fileOffset),
                  m_data.begin() + static_cast<std::ptrdiff_t>(fileOffset + length));
    return true;
}

} // namespace nikolai
