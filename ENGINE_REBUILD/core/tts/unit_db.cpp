#include "unit_db.h"

#include "alaw_audio.h"
#include "segment_decoder.h"

#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace ntts {

const std::array<const char*, kPhoneCount>& PhoneLabels() {
    static const std::array<const char*, kPhoneCount> labels = {
        "# ","p ","p'","b ","b'","m ","m'","f ","f'","v ","v'",
        "t ","t'","d ","d'","n ","n'","s ","s'","z ","z'",
        "sh","zh","c ","sc","ch","l ","l'","r ","r'","j ",
        "k ","k'","g ","g'","x ","x'","C ","CH","SC","X ",
        "a0","a1","a3","a4","a5","A0","A1","u0","u1","u4",
        "U0","U4","i0","i1","i4","y0","y1","y4","o0","o1",
        "O0","e0","e4","E0","E4"};
    return labels;
}

int PhoneByLabel(const std::string& label) {
    std::string l = label;
    if (l.size() == 1) l += ' ';
    const auto& t = PhoneLabels();
    for (int i = 0; i < kPhoneCount; ++i)
        if (l == t[static_cast<std::size_t>(i)]) return i;
    return -1;
}

bool IsVowelPhone(int ph) { return ph >= 41 && ph < kPhoneCount; }

bool IsSoftPhone(int ph) {
    switch (ph) {
        case 2: case 4: case 6: case 8: case 10: case 12: case 14: case 16:
        case 18: case 20: case 27: case 29: case 30: case 32: case 34: case 36:
        case 24: case 25: case 38: case 39: return true;
        default: return false;
    }
}

namespace {
struct Pair { int voiceless, voiced; };
const Pair kPairs[] = {
    {1, 3}, {2, 4}, {7, 9}, {8, 10}, {11, 13}, {12, 14}, {17, 19}, {18, 20},
    {21, 22}, {31, 33}, {32, 34}, {23, 37}, {25, 38}, {24, 39}, {35, 40}, {36, 40}};
}

bool IsVoicedObstruent(int ph) {
    for (const auto& p : kPairs) if (p.voiced == ph) return true;
    return false;
}
bool IsVoicelessObstruent(int ph) {
    for (const auto& p : kPairs) if (p.voiceless == ph) return true;
    return false;
}
int DevoicedPhone(int ph) {
    for (const auto& p : kPairs) if (p.voiced == ph) return p.voiceless;
    return ph;
}
int VoicedPhone(int ph) {
    for (const auto& p : kPairs) if (p.voiceless == ph) return p.voiced;
    return ph;
}
int HardPhone(int ph) {
    switch (ph) {
        case 2: case 4: case 6: case 8: case 10: case 12: case 14: case 16:
        case 18: case 20: case 27: case 29: case 32: case 34: case 36: return ph - 1;
        default: return ph;
    }
}
int SoftPhone(int ph) {
    switch (ph) {
        case 1: case 3: case 5: case 7: case 9: case 11: case 13: case 15:
        case 17: case 19: case 26: case 28: case 31: case 33: case 35: return ph + 1;
        default: return ph;
    }
}

bool UnitDatabase::LoadNvb(const std::string& bankPath, std::string& error) {
    std::ifstream in(bankPath, std::ios::binary);
    if (!in) { error = "cannot open NVB bank " + bankPath; return false; }

    struct NvbHeader {
        char magic[4];
        std::uint32_t sampleRate;
        float baseF0;
        std::uint32_t unitCount;
        std::uint32_t pcmSampleCount;
        std::uint32_t reserved[3];
    } hdr{};
    static_assert(sizeof(NvbHeader) == 32, "NvbHeader must be 32 bytes");
    if (!in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) {
        error = "truncated NVB header";
        return false;
    }
    if (std::memcmp(hdr.magic, "NVB1", 4) != 0) {
        error = "invalid NVB magic";
        return false;
    }
    if (hdr.sampleRate < 8000u || hdr.sampleRate > 48000u) {
        error = "unsupported NVB sampleRate (expected 8000..48000)";
        return false;
    }
    if (hdr.unitCount == 0 || hdr.unitCount > static_cast<std::uint32_t>(kPhoneCount * kPhoneCount) ||
        hdr.pcmSampleCount == 0 || hdr.pcmSampleCount > 400u * 1024u * 1024u) {
        error = "invalid NVB unit or PCM count";
        return false;
    }

    m_sampleRate = static_cast<int>(hdr.sampleRate);
    m_baseF0 = (hdr.baseF0 >= 40.0f && hdr.baseF0 <= 800.0f) ? static_cast<double>(hdr.baseF0) : 83.0;
    m_units.assign(static_cast<std::size_t>(kPhoneCount * kPhoneCount), Unit{});
    m_count = 0;

    struct NvbUnitHdr {
        std::uint8_t left;
        std::uint8_t right;
        std::uint16_t frameCount;
        std::uint32_t start;
        std::uint32_t length;
        std::uint32_t boundary;
        float rms;
    };
    static_assert(sizeof(NvbUnitHdr) == 20, "NvbUnitHdr must be 20 bytes");

    for (std::uint32_t ui = 0; ui < hdr.unitCount; ++ui) {
        NvbUnitHdr uh{};
        if (!in.read(reinterpret_cast<char*>(&uh), sizeof(uh))) {
            error = "truncated NVB unit header";
            return false;
        }
        std::vector<Frame> frames(uh.frameCount);
        if (uh.frameCount > 0 && !in.read(reinterpret_cast<char*>(frames.data()),
                                          static_cast<std::streamsize>(uh.frameCount * sizeof(Frame)))) {
            error = "truncated NVB frames";
            return false;
        }
        if (uh.left >= kPhoneCount || uh.right >= kPhoneCount || uh.length == 0 ||
            static_cast<std::uint64_t>(uh.start) + uh.length > hdr.pcmSampleCount) {
            continue;
        }
        Unit u;
        u.present = true;
        u.left = uh.left;
        u.right = uh.right;
        u.start = uh.start;
        u.length = static_cast<std::int32_t>(uh.length);
        u.frames = std::move(frames);
        if (u.frames.empty()) u.frames.push_back(Frame{0, u.length, 0});
        u.boundary = std::clamp<std::int32_t>(static_cast<std::int32_t>(uh.boundary), 0,
                                              static_cast<std::int32_t>(u.frames.size()));
        u.rms = uh.rms;
        m_units[static_cast<std::size_t>(uh.left * kPhoneCount + uh.right)] = std::move(u);
        ++m_count;
    }

    m_pcm.resize(hdr.pcmSampleCount);
    if (!in.read(reinterpret_cast<char*>(m_pcm.data()),
                 static_cast<std::streamsize>(hdr.pcmSampleCount * sizeof(std::int16_t)))) {
        error = "truncated NVB PCM data";
        return false;
    }
    if (m_count == 0) { error = "no units loaded from NVB"; return false; }
    return true;
}

bool UnitDatabase::SaveNvb(const std::string& outPath, std::string& error) const {
    if (m_count == 0 || m_pcm.empty()) {
        error = "unit database is empty";
        return false;
    }
    std::ofstream out(outPath, std::ios::binary);
    if (!out) {
        error = "cannot create NVB file " + outPath;
        return false;
    }
    struct NvbHeader {
        char magic[4];
        std::uint32_t sampleRate;
        float baseF0;
        std::uint32_t unitCount;
        std::uint32_t pcmSampleCount;
        std::uint32_t reserved[3];
    };
    struct NvbUnitHdr {
        std::uint8_t left;
        std::uint8_t right;
        std::uint16_t frameCount;
        std::uint32_t start;
        std::uint32_t length;
        std::uint32_t boundary;
        float rms;
    };
    std::vector<const Unit*> presentUnits;
    presentUnits.reserve(m_count);
    std::vector<std::int16_t> packedPcm;
    std::vector<std::uint32_t> unitStarts;
    for (const auto& u : m_units) {
        if (!u.present || u.length <= 0) continue;
        presentUnits.push_back(&u);
        unitStarts.push_back(static_cast<std::uint32_t>(packedPcm.size()));
        const std::int16_t* s = Samples(u);
        packedPcm.insert(packedPcm.end(), s, s + u.length);
    }
    NvbHeader hdr{};
    std::memcpy(hdr.magic, "NVB1", 4);
    hdr.sampleRate = static_cast<std::uint32_t>(m_sampleRate);
    hdr.baseF0 = static_cast<float>(m_baseF0);
    hdr.unitCount = static_cast<std::uint32_t>(presentUnits.size());
    hdr.pcmSampleCount = static_cast<std::uint32_t>(packedPcm.size());
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    for (std::size_t i = 0; i < presentUnits.size(); ++i) {
        const Unit& u = *presentUnits[i];
        NvbUnitHdr uh{};
        uh.left = u.left;
        uh.right = u.right;
        uh.frameCount = static_cast<std::uint16_t>(std::min<std::size_t>(u.frames.size(), 65535));
        uh.start = unitStarts[i];
        uh.length = static_cast<std::uint32_t>(u.length);
        uh.boundary = static_cast<std::uint32_t>(std::max(0, u.boundary));
        uh.rms = u.rms;
        out.write(reinterpret_cast<const char*>(&uh), sizeof(uh));
        if (uh.frameCount > 0) {
            out.write(reinterpret_cast<const char*>(u.frames.data()),
                      static_cast<std::streamsize>(uh.frameCount * sizeof(Frame)));
        }
    }
    out.write(reinterpret_cast<const char*>(packedPcm.data()),
              static_cast<std::streamsize>(packedPcm.size() * sizeof(std::int16_t)));
    if (!out) {
        error = "failed writing NVB file " + outPath;
        return false;
    }
    return true;
}

bool UnitDatabase::Load(const std::string& bankPath, std::string& error) {
    {
        std::ifstream peek(bankPath, std::ios::binary);
        char magic[4] = {};
        if (peek && peek.read(magic, 4) && std::memcmp(magic, "NVB1", 4) == 0) {
            return LoadNvb(bankPath, error);
        }
    }
    m_sampleRate = kSampleRate;
    m_baseF0 = 83.0;
    nikolai::StadContainer bank;
    if (!bank.Open(bankPath, error)) return false;
    nikolai::SegmentDecodeReport rep;
    if (!nikolai::SegmentDecoder().LoadNicolai16(bank, rep, error)) return false;

    const auto& h = bank.Header();
    std::vector<std::uint8_t> ana;
    const std::size_t anaSize = h.slot0.size - nikolai::kNicolaiAnaRelativeOffset;
    if (!bank.ReadResolved(h.slot0.sectionId, 0, nikolai::kNicolaiAnaRelativeOffset, anaSize, ana)) {
        error = "cannot read ANA audio";
        return false;
    }
    m_pcm.resize(ana.size());
    for (std::size_t i = 0; i < ana.size(); ++i) m_pcm[i] = nikolai::DecodeALaw(ana[i]);

    m_units.assign(static_cast<std::size_t>(kPhoneCount * kPhoneCount), Unit{});
    m_count = 0;
    for (const auto& p : rep.entries) {
        const int left = p.axmUnit & 0xff, right = p.axmUnit >> 8;
        if (left >= kPhoneCount || right >= kPhoneCount) continue;
        const std::int64_t first = p.prefix0;
        const std::int64_t end = std::llabs(static_cast<long long>(p.prefix1));
        if (first < 0 || end <= first || static_cast<std::size_t>(end) > m_pcm.size()) continue;

        Unit u;
        u.left = static_cast<std::uint8_t>(left);
        u.right = static_cast<std::uint8_t>(right);
        u.start = static_cast<std::size_t>(first);
        u.length = static_cast<std::int32_t>(end - first);

        std::vector<std::pair<std::int32_t, std::int32_t>> marks; // pos, period
        std::int32_t pos = 0;
        auto unvoiced = [&](int k) { for (int i = 0; i < k; ++i) { marks.push_back({pos, 0}); pos += kUnvoicedStep; } };
        auto voiced = [&](std::size_t from, std::size_t n) {
            for (std::size_t i = from; i < from + n && i < p.tail.size(); ++i) {
                const std::int32_t per = std::abs(static_cast<int>(p.tail[i]));
                marks.push_back({pos, per});
                pos += per;
            }
        };
        std::size_t i = 0;
        if (p.fieldC < 0) unvoiced(-p.fieldC);
        else { voiced(0, static_cast<std::size_t>(p.fieldC)); i = static_cast<std::size_t>(p.fieldC); }
        while (i < p.tail.size()) {
            const int v = p.tail[i];
            if (v < 0) { unvoiced(-v); ++i; }
            else { voiced(i + 1, static_cast<std::size_t>(v)); i += 1 + static_cast<std::size_t>(v); }
        }
        // keep only marks inside the unit
        for (std::size_t k = 0; k < marks.size(); ++k) {
            if (marks[k].first >= u.length) break;
            Frame f;
            f.pos = marks[k].first;
            f.period = marks[k].second;
            const std::int32_t next = (k + 1 < marks.size()) ? marks[k + 1].first : u.length;
            f.len = std::max<std::int32_t>(1, std::min(next, u.length) - f.pos);
            u.frames.push_back(f);
        }
        if (u.frames.empty()) u.frames.push_back(Frame{0, u.length, 0});
        u.frames.back().len = u.length - u.frames.back().pos;
        u.boundary = std::clamp<std::int32_t>(p.fieldB, 0, static_cast<std::int32_t>(u.frames.size()));

        double e = 0;
        const std::int16_t* s = m_pcm.data() + u.start;
        for (std::int32_t k = 0; k < u.length; ++k) e += static_cast<double>(s[k]) * s[k];
        u.rms = static_cast<float>(std::sqrt(e / u.length));
        u.present = true;
        m_units[static_cast<std::size_t>(left * kPhoneCount + right)] = std::move(u);
        ++m_count;
    }
    if (m_count == 0) { error = "no diphone units decoded"; return false; }
    return true;
}

} // namespace ntts
