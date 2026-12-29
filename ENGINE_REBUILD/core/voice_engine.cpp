#include "voice_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace nikolai {
namespace {

std::uint32_t ReadU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::uint64_t FirstEight(const std::uint8_t* bytes) {
    std::uint64_t value = 0;
    for (int index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(bytes[index]) << (index * 8);
    }
    return value;
}

bool LooksPacked(const std::uint8_t* bytes, std::size_t size) {
    if (size == 0) return false;
    std::size_t packed = 0;
    for (std::size_t index = 0; index < size; ++index) {
        const std::uint8_t value = bytes[index];
        if (value == 0x55 || value == 0xD5 || value == 0xAA || value == 0x2A) ++packed;
    }
    return packed * 2 >= size;
}

} // namespace

bool VoiceEngine::Open(const std::filesystem::path& stadPath, std::string& error) {
    m_ready = false;
    m_selectedMode = 0;
    m_pitch = {};
    m_resources = {};
    if (!m_container.Open(stadPath, error)) return false;
    if (!m_modes.Load(m_container, error)) return false;
    if (!ResourceManifest{}.LoadNicolai16(m_container, m_resources, error)) return false;
    if (!m_axm.LoadNicolai16(m_container, error)) return false;
    m_ready = true;
    return true;
}

bool VoiceEngine::SetPitchCoefficient(int coefficient, std::string& error) {
    if (!m_ready) {
        error = "voice engine is not open";
        return false;
    }
    return nikolai::SetPitchCoefficient(m_pitch, coefficient, error);
}

bool VoiceEngine::SelectMode(const std::string& selector, std::string& error) {
    if (!m_ready || m_modes.Records().empty()) {
        error = "voice engine is not open";
        return false;
    }
    if (selector.empty()) {
        m_selectedMode = 0;
        return true;
    }
    for (std::size_t index = 0; index < m_modes.Records().size(); ++index) {
        const auto& mode = m_modes.Records()[index];
        if (mode.modeName == selector || mode.voiceDescription == selector ||
            mode.modeName.find(selector) != std::string::npos ||
            mode.voiceDescription.find(selector) != std::string::npos) {
            m_selectedMode = index;
            return true;
        }
    }
    error = "mode not found: " + selector;
    return false;
}

bool AuditLegacyPcmBank(const std::filesystem::path& bankPath,
                        const StadContainer& original,
                        LegacyBankAudit& result,
                        std::string& error) {
    result = {};
    std::ifstream file(bankPath, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "cannot open legacy bank " + bankPath.string();
        return false;
    }
    const auto end = file.tellg();
    if (end < 4) {
        error = "legacy bank is too small";
        return false;
    }
    result.fileSize = static_cast<std::size_t>(end);
    std::vector<std::uint8_t> bank(result.fileSize);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bank.data()), static_cast<std::streamsize>(bank.size()));
    if (!file) {
        error = "cannot read legacy bank";
        return false;
    }

    result.declaredRecords = ReadU32(bank, 0);
    std::size_t offset = 4;
    double rmsSum = 0.0;
    struct Signature {
        std::size_t record = 0;
        const std::uint8_t* bytes = nullptr;
        std::size_t size = 0;
    };
    std::unordered_map<std::uint64_t, std::vector<Signature>> signatures;

    for (std::size_t record = 0; record < result.declaredRecords; ++record) {
        if (offset + 20 > bank.size()) {
            error = "legacy bank record header is truncated";
            return false;
        }
        const std::size_t keyOffset = offset;
        std::size_t keyEnd = keyOffset;
        while (keyEnd < keyOffset + 16 && bank[keyEnd] != 0) ++keyEnd;
        if (result.firstKey.empty()) {
            result.firstKey.assign(reinterpret_cast<const char*>(bank.data() + keyOffset), keyEnd - keyOffset);
        }
        offset += 16;
        const std::uint32_t sampleCount = ReadU32(bank, offset);
        offset += 4;
        if (sampleCount == 0) ++result.zeroLengthRecords;
        const std::size_t byteCount = static_cast<std::size_t>(sampleCount) * 2;
        if (byteCount > bank.size() - offset) {
            error = "legacy bank PCM payload is truncated";
            return false;
        }
        ++result.parsedRecords;
        if (sampleCount != 0) {
            long double energy = 0.0;
            const auto* pcm = reinterpret_cast<const std::int16_t*>(bank.data() + offset);
            for (std::size_t sample = 0; sample < sampleCount; ++sample) {
                const long double value = pcm[sample];
                energy += value * value;
            }
            rmsSum += std::sqrt(static_cast<double>(energy / sampleCount));
        }
        if (byteCount >= 64) {
            const auto* payload = bank.data() + offset;
            signatures[FirstEight(payload)].push_back({record, payload, 64});
            if (LooksPacked(payload, byteCount)) ++result.encodedLikeRecords;
        }
        offset += byteCount;
    }
    result.bytesConsumed = offset;
    result.meanRms = result.parsedRecords == 0 ? 0.0 : rmsSum / result.parsedRecords;
    if (result.parsedRecords != result.declaredRecords || offset != bank.size()) {
        error = "legacy bank has an unexpected trailing or missing payload";
        return false;
    }

    std::vector<std::uint8_t> slot0;
    const auto& header = original.Header();
    if (!original.ReadResolved(header.slot0.sectionId, 0, 0, header.slot0.size, slot0)) {
        error = "cannot read original STAD slot 0 for comparison";
        return false;
    }
    std::unordered_map<std::uint64_t, std::vector<const Signature*>> byPrefix;
    for (auto& pair : signatures) {
        for (const auto& signature : pair.second) byPrefix[pair.first].push_back(&signature);
    }
    std::vector<bool> matched(result.parsedRecords, false);
    if (slot0.size() >= 64) {
        for (std::size_t at = 0; at + 64 <= slot0.size(); ++at) {
            const auto found = byPrefix.find(FirstEight(slot0.data() + at));
            if (found == byPrefix.end()) continue;
            for (const Signature* signature : found->second) {
                if (std::memcmp(signature->bytes, slot0.data() + at, 64) == 0) {
                    matched[signature->record] = true;
                    break;
                }
            }
        }
    }
    for (const bool value : matched) {
        if (value) ++result.recordsWithOriginalSignature;
    }
    result.valid = true;
    return true;
}

} // namespace nikolai
