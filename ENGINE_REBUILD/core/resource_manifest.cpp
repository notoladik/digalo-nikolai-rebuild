#include "resource_manifest.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>

namespace nikolai {
namespace {

// The next resolved resource starts at SEG. This keeps the scan inside the
// RGL block and prevents SEG/ANA payload bytes from being misread as RGL
// pointers.
constexpr std::size_t kRglInspectionBytes =
    static_cast<std::size_t>(kNicolaiSegResource - kNicolaiRglResource);

std::uint32_t ReadU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

} // namespace

bool ResourceManifest::LoadNicolai16(const StadContainer& container,
                                     ResourceManifestReport& report,
                                     std::string& error) const {
    report = {};
    const auto& header = container.Header();
    std::vector<std::uint8_t> rgl;
    const std::size_t available = header.slot0.size > kNicolaiRglResource
        ? static_cast<std::size_t>(header.slot0.size - kNicolaiRglResource)
        : 0;
    const std::size_t scanLength = std::min(kRglInspectionBytes, available);
    if (scanLength < 8 || !container.ReadResolved(header.slot0.sectionId, 0,
                                                  kNicolaiRglResource,
                                                  scanLength, rgl)) {
        error = "cannot resolve Nicolai RGL resource";
        return false;
    }
    report.rglBytesScanned = rgl.size();

    std::set<std::pair<std::uint32_t, std::uint32_t>> uniquePairs;
    for (std::size_t at = 0; at + 8 <= rgl.size(); at += 4) {
        const std::uint32_t sectionId = ReadU32(rgl, at);
        const std::uint32_t relativeOffset = ReadU32(rgl, at + 4);
        if (sectionId != header.slot0.sectionId || relativeOffset >= header.slot0.size) {
            continue;
        }
        ++report.rglReferencePairs;
        uniquePairs.emplace(sectionId, relativeOffset);
    }
    report.rglUniqueReferencePairs = uniquePairs.size();

    const struct KnownResource {
        const char* name;
        std::uint32_t relativeOffset;
        std::uint32_t parentRelativeOffset;
        const char* parentName;
    } known[] = {
        {"DSC", kNicolaiDscResource, kNicolaiDscParent, "<root>"},
        {"RGL", kNicolaiRglResource, kNicolaiRglParent, "DSC"},
        {"AXM", kNicolaiAxmResource, kNicolaiAxmParent, "DSC"},
        {"SEG", kNicolaiSegResource, kNicolaiSegParent, "AXM"},
        {"ANA", kNicolaiAnaResource, kNicolaiAnaParent, "SEG"},
    };
    for (const auto& item : known) {
        std::vector<std::uint8_t> marker;
        const bool resolved = container.ReadResolved(header.slot0.sectionId, 0,
                                                      item.relativeOffset, 1,
                                                      marker);
        if (!resolved) {
            error = std::string("known Nicolai resource is outside STAD: ") + item.name;
            return false;
        }
        if (item.parentRelativeOffset != 0) {
            std::vector<std::uint8_t> parentMarker;
            if (!container.ReadResolved(header.slot0.sectionId, 0,
                                        item.parentRelativeOffset, 1,
                                        parentMarker)) {
                error = std::string("parent of known Nicolai resource is outside STAD: ") +
                        item.name;
                return false;
            }
        }
        std::vector<std::size_t> references;
        for (std::size_t at = 0; at + 8 <= rgl.size(); at += 4) {
            if (ReadU32(rgl, at) == header.slot0.sectionId &&
                ReadU32(rgl, at + 4) == item.relativeOffset) {
                references.push_back(at);
            }
        }
        report.resources.push_back({item.name, item.relativeOffset,
                                    item.parentRelativeOffset, item.parentName, true,
                                    !references.empty(), std::move(references)});
    }
    return true;
}

} // namespace nikolai
