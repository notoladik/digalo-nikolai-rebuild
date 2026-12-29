#include "stad_container.h"
#include "mode_info.h"
#include "acoustic_index.h"

#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: stad_probe <nicolai16.dat>\n");
        return 2;
    }

    nikolai::StadContainer container;
    std::string error;
    if (!container.Open(argv[1], error)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }

    const auto& header = container.Header();
    std::printf("slot0=(0x%08X,file=0x%X,size=0x%X) slot1=(0x%08X,file=0x%X,size=0x%X) file=%llu voices=%zu\n",
                header.slot0.sectionId,
                header.slot0.fileOffset,
                header.slot0.size,
                header.slot1.sectionId,
                header.slot1.fileOffset,
                header.slot1.size,
                static_cast<unsigned long long>(header.fileSize),
                container.Voices().size());
    const auto* nicolai = container.FindVoice("Nicolai");
    std::printf("Nicolai index=%zu\n", nicolai ? nicolai->index : 0);
    std::size_t resolved = 0;
    const bool pointerOk = container.Resolve(header.slot1.sectionId, 1, 0x2DF90, 16, resolved);
    std::vector<std::uint8_t> copied;
    const bool copyOk = container.ReadResolved(header.slot1.sectionId, 1, 0x2DF90, 16, copied);
    const bool badPointerRejected = !container.Resolve(header.slot1.sectionId,
                                                       1,
                                                       header.slot1.size,
                                                       1,
                                                       resolved);
    std::printf("resolve(slot1,0x2DF90,16)=%s file=0x%zX read_resolved=%s\n",
                pointerOk ? "ok" : "failed", resolved, copyOk ? "ok" : "failed");

    nikolai::ModeInfoTable modes;
    std::string modeError;
    const bool modesOk = modes.Load(container, modeError);
    std::printf("mode_info=%s relative=0x%zX records=%zu\n",
                modesOk ? "ok" : modeError.c_str(), modes.RelativeOffset(), modes.Records().size());
    for (std::size_t index = 0; index < modes.Records().size(); ++index) {
        const auto& mode = modes.Records()[index];
        std::printf("  mode[%zu] name=\"%s\" voice=\"%s\" description=\"%s\"\n",
                    index, mode.modeName.c_str(), mode.voiceName.c_str(), mode.voiceDescription.c_str());
    }
    nikolai::AxmIndex axm;
    std::string axmError;
    const bool axmOk = axm.LoadNicolai16(container, axmError);
    std::printf("axm_index=%s entries=%zu records=%zu first_offset=0x%X last_offset=0x%X\n",
                axmOk ? "ok" : axmError.c_str(),
                axm.EntryCount(),
                axm.RecordCount(),
                axm.FirstRecordOffset(),
                axm.LastRecordOffset());
    const bool firstRecordOk = axmOk && axm.RecordForEntry(1) != nullptr;
    std::printf("invalid_range_rejected=%s\n", badPointerRejected ? "yes" : "no");
    return nicolai && nicolai->index == 46 && pointerOk && copyOk &&
                   badPointerRejected && modesOk && axmOk && firstRecordOk ? 0 : 1;
}
