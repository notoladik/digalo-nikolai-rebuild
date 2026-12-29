#pragma once

#include "stad_container.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nikolai {

// These are section-relative addresses recovered from the original
// CStadModeInfo resource resolver for the Nicolai 16aci voice.
constexpr std::uint32_t kNicolaiDscResource = 0x42938C;
constexpr std::uint32_t kNicolaiRglResource = 0x441ABC;
constexpr std::uint32_t kNicolaiAxmResource = 0x42DCD4;
constexpr std::uint32_t kNicolaiSegResource = 0x4540A4;
constexpr std::uint32_t kNicolaiAnaResource = 0x4691C8;

// Parent links read from the native resource descriptors by the original
// x86 resolver probe.  They are kept as offsets, not host pointers.
constexpr std::uint32_t kNicolaiDscParent = 0x00000000;
constexpr std::uint32_t kNicolaiAxmParent = 0x42B96C;
constexpr std::uint32_t kNicolaiRglParent = 0x42BA8C;
constexpr std::uint32_t kNicolaiSegParent = 0x42BBAC;
constexpr std::uint32_t kNicolaiAnaParent = 0x453E64;

struct ResourceManifestEntry {
    std::string name;
    std::uint32_t relativeOffset = 0;
    std::uint32_t parentRelativeOffset = 0;
    std::string parentName;
    bool resolved = false;
    bool referencedDirectlyByRgl = false;
    std::vector<std::size_t> rglReferenceOffsets;
};

struct ResourceManifestReport {
    std::size_t rglBytesScanned = 0;
    std::size_t rglReferencePairs = 0;
    std::size_t rglUniqueReferencePairs = 0;
    std::vector<ResourceManifestEntry> resources;
};

// Inspects the original descriptor graph without treating any resource as
// PCM. The RGL is scanned only for bounded (section id, relative offset)
// pairs; the known resources are then resolved independently and reported.
class ResourceManifest {
public:
    bool LoadNicolai16(const StadContainer& container,
                       ResourceManifestReport& report,
                       std::string& error) const;
};

} // namespace nikolai
