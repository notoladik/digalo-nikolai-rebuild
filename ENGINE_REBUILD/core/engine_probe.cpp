#include "voice_engine.h"

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2 || argc > 4) {
        std::fprintf(stderr, "usage: engine_probe <nicolai16.dat> [legacy_pcm_bank.bin] [mode selector]\n");
        return 2;
    }

    nikolai::VoiceEngine engine;
    std::string error;
    if (!engine.Open(argv[1], error)) {
        std::fprintf(stderr, "open failed: %s\n", error.c_str());
        return 1;
    }
    if (argc == 4 && !engine.SelectMode(argv[3], error)) {
        std::fprintf(stderr, "select failed: %s\n", error.c_str());
        return 1;
    }

    const auto& header = engine.Container().Header();
    const auto& modes = engine.Modes().Records();
    const auto& axm = engine.AcousticIndex();
    std::printf("engine=ready voice=Nicolai sample_rate=16000 selected_mode=%zu\n",
                engine.SelectedMode());
    if (!engine.SetPitchCoefficient(500, error)) {
        std::fprintf(stderr, "pitch setup failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("pitch coefficient=%d internal_delta=%d\n",
                engine.Pitch().coefficient, engine.Pitch().internalDelta);
    std::printf("stad slot0_size=0x%X slot1_size=0x%X file_size=%llu\n",
                header.slot0.size, header.slot1.size,
                static_cast<unsigned long long>(header.fileSize));
    std::printf("modes=%zu axm_entries=%zu axm_records=%zu\n",
                modes.size(), axm.EntryCount(), axm.RecordCount());
    const auto& resources = engine.Resources();
    std::printf("resource_manifest rgl_scan=0x%zX refs=%zu unique_refs=%zu\n",
                resources.rglBytesScanned, resources.rglReferencePairs,
                resources.rglUniqueReferencePairs);
    for (const auto& resource : resources.resources) {
        std::printf("resource[%s] rel=0x%X parent=%s:0x%X resolved=%s rgl_direct=%s\n",
                    resource.name.c_str(), resource.relativeOffset,
                    resource.parentName.c_str(), resource.parentRelativeOffset,
                    resource.resolved ? "yes" : "no",
                    resource.referencedDirectlyByRgl ? "yes" : "no");
        if (!resource.rglReferenceOffsets.empty()) {
            std::printf("  rgl_pointer_offsets=");
            for (const auto offset : resource.rglReferenceOffsets) {
                std::printf("0x%zX ", offset);
            }
            std::putchar('\n');
        }
    }
    for (std::size_t index = 0; index < modes.size(); ++index) {
        std::printf("mode[%zu] engine=\"%s\" name=\"%s\" description=\"%s\"\n",
                    index, modes[index].engineName.c_str(), modes[index].modeName.c_str(),
                    modes[index].voiceDescription.c_str());
    }

    if (argc >= 3) {
        nikolai::LegacyBankAudit audit;
        if (!nikolai::AuditLegacyPcmBank(argv[2], engine.Container(), audit, error)) {
            std::fprintf(stderr, "legacy bank audit failed: %s\n", error.c_str());
            return 1;
        }
        std::printf("legacy_bank valid=yes records=%zu signature_hits=%zu encoded_like=%zu mean_rms=%.1f bytes=%zu/%zu\n",
                    audit.parsedRecords, audit.recordsWithOriginalSignature,
                    audit.encodedLikeRecords, audit.meanRms,
                    audit.bytesConsumed, audit.fileSize);
        const bool shapeMismatch = audit.parsedRecords != axm.RecordCount();
        std::printf("legacy_bank verdict=%s\n",
                    shapeMismatch
                        ? "legacy_flat_bank_rejected_for_clean_engine"
                        : (audit.encodedLikeRecords > audit.parsedRecords / 4
                               ? "needs_packed_format_decode"
                               : "needs_further_validation"));
    }
    return 0;
}
