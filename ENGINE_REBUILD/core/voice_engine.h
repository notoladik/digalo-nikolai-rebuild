#pragma once

#include "acoustic_index.h"
#include "mode_info.h"
#include "pitch_control.h"
#include "resource_manifest.h"
#include "stad_container.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace nikolai {

// This is deliberately a data/contract layer, not a pretend PCM synthesizer.
// It is the single entry point used by future native, SAPI5 and other hosts.
class VoiceEngine {
public:
    bool Open(const std::filesystem::path& stadPath, std::string& error);
    bool SelectMode(const std::string& selector, std::string& error);

    bool Ready() const { return m_ready; }
    std::size_t SelectedMode() const { return m_selectedMode; }
    const StadContainer& Container() const { return m_container; }
    const ModeInfoTable& Modes() const { return m_modes; }
    const AxmIndex& AcousticIndex() const { return m_axm; }
    const ResourceManifestReport& Resources() const { return m_resources; }
    const PitchControlState& Pitch() const { return m_pitch; }
    bool SetPitchCoefficient(int coefficient, std::string& error);

private:
    StadContainer m_container;
    ModeInfoTable m_modes;
    AxmIndex m_axm;
    ResourceManifestReport m_resources;
    PitchControlState m_pitch;
    std::size_t m_selectedMode = 0;
    bool m_ready = false;
};

struct LegacyBankAudit {
    bool valid = false;
    std::size_t declaredRecords = 0;
    std::size_t parsedRecords = 0;
    std::size_t recordsWithOriginalSignature = 0;
    std::size_t encodedLikeRecords = 0;
    std::size_t zeroLengthRecords = 0;
    std::size_t bytesConsumed = 0;
    std::size_t fileSize = 0;
    double meanRms = 0.0;
    std::string firstKey;
};

// Audits the old generated `key + int16 PCM` file against the original STAD
// payload. It does not reinterpret packed ANA/SEG bytes as audio and therefore
// cannot accidentally bless the source of the distortion.
bool AuditLegacyPcmBank(const std::filesystem::path& bankPath,
                        const StadContainer& original,
                        LegacyBankAudit& result,
                        std::string& error);

} // namespace nikolai
