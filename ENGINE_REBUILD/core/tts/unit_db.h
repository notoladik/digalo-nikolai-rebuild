#pragma once
// Nikolai 16 kHz diphone database: phone set, decoded source audio and the
// pitch-mark (epoch) frames recovered from SEG packets.
//
// SEG mark grammar (verified on all 2665 packets: mark count == field A and
// the remainder after the last mark is one final frame of 36..304 samples):
//   fieldC < 0 : the unit starts with -C unvoiced marks spaced 160 samples
//   fieldC > 0 : the unit starts with C voiced periods taken from the tail
//   then the tail continues with runs:
//     negative v      -> -v unvoiced marks (160 samples each)
//     positive n, ... -> n voiced periods (the first one may carry a minus
//                        sign, it is a voicing-onset flag, use |value|)
//   fieldB is the mark index where the right phone of the diphone starts.
// Voiced marks fall on the negative glottal peak (+1..3 samples).

#include "stad_container.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ntts {

constexpr int kPhoneCount = 66;
constexpr int kSampleRate = 16000;
constexpr int kUnvoicedStep = 160;

enum PhoneId : std::uint8_t {
    PH_SIL = 0
};

const std::array<const char*, kPhoneCount>& PhoneLabels();
int PhoneByLabel(const std::string& label);   // -1 if unknown
bool IsVowelPhone(int ph);
bool IsSoftPhone(int ph);                      // palatalised consonant or j/ch/sc
bool IsVoicedObstruent(int ph);
bool IsVoicelessObstruent(int ph);
int DevoicedPhone(int ph);                     // b->p, z'->s', C->c ... or ph
int VoicedPhone(int ph);                       // p->b, c->C, ch->CH ... or ph
int HardPhone(int ph);                         // p'->p ... or ph
int SoftPhone(int ph);                         // p->p' ... or ph (if exists)

struct Frame {
    std::int32_t pos = 0;     // mark position inside the unit, samples
    std::int32_t len = 0;     // distance to the next mark (or unit end)
    std::int32_t period = 0;  // pitch period, 0 for an unvoiced frame
};

struct Unit {
    bool present = false;
    std::uint8_t left = 0, right = 0;
    std::size_t start = 0;    // first sample in the decoded stream
    std::int32_t length = 0;  // samples
    std::int32_t boundary = 0;// first frame of the right phone
    std::vector<Frame> frames;
    float rms = 0.f;
};

class UnitDatabase {
public:
    bool Load(const std::string& bankPath, std::string& error);
    bool SaveNvb(const std::string& outPath, std::string& error) const;
    const Unit* Find(int left, int right) const {
        if (left < 0 || right < 0 || left >= kPhoneCount || right >= kPhoneCount) return nullptr;
        const Unit& u = m_units[static_cast<std::size_t>(left * kPhoneCount + right)];
        return u.present ? &u : nullptr;
    }
    bool Has(int left, int right) const { return Find(left, right) != nullptr; }
    const std::int16_t* Samples(const Unit& u) const { return m_pcm.data() + u.start; }
    std::size_t UnitCount() const { return m_count; }
    double BaseF0() const { return m_baseF0; }
    int SampleRate() const { return m_sampleRate; }

private:
    bool LoadNvb(const std::string& bankPath, std::string& error);

    std::vector<std::int16_t> m_pcm;
    std::vector<Unit> m_units;
    std::size_t m_count = 0;
    double m_baseF0 = 83.0;
    int m_sampleRate = kSampleRate;
};

} // namespace ntts
