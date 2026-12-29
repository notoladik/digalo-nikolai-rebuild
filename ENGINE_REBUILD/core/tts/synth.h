#pragma once
// Prosody (durations, F0 contour) and pitch-synchronous overlap-add
// rendering over the recovered epoch frames.

#include "normalizer.h"
#include "phonetizer.h"
#include "unit_db.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ntts {

// The bank's units are recorded slowly (~4 syl/s); rate = 1.0 means a
// normal reading tempo, i.e. the units are played kTempoCalibration times faster.
constexpr double kTempoCalibration = 1.3;

enum class ProsodyStyle {
    Classic, // Original ELAN rusvox (mtsyc32.dll + physical.int + wordstr.par, BaseF0=83 Hz, Band=0.95)
    Modern,  // Classic-grounded IK[1..13] + ELAN rhythm with smooth musical pitch curves (BaseF0=83 Hz)
};

struct SynthParams {
    ProsodyStyle prosodyStyle = ProsodyStyle::Classic;
    double rate = 1.0;        // >1 faster, 1.0 = normal tempo (calibrated)
    double pitch = 1.0;       // F0 multiplier
    double baseF0 = 0.0;      // Hz (0 = auto: 83 Hz Classic / 98 Hz Modern)
    double intonation = 1.0;  // whole contour range multiplier, 0 = monotone
    double accent = 1.0;      // height of word accents before the phrase end
    double declination = 2.0; // semitones the phrase drifts down over its length (Modern)
    double finalLow = -2.5;   // semitones, where statements end (Modern)
    double finalLengthening = 1.2; // stretch of the last stressed vowel in statements
    double volume = 1.0;
    bool energySmoothing = true;
    bool enableStretch = true; // stretch repeated vowels/consonants ('привеееет', 'ссссс', 'ррррр')
    bool inlineTags = true;   // parse \\Spd=..\\-style SAPI4 tags (SAPI5 adapter turns it off)
    double leadInMs = 50.0;   // silence before the first phrase of a Synthesize call

    // Host-unit conversions recovered directly from mtsyc32.dll & ettsengines5.dll:
    //  - SAPI4 speed (mtsyc32.dll FUN_10008850 / FUN_100088c0, .rdata 0x1023a2e0..f8):
    //      internal_dur = 170.0 - speed * (49.0 / 89.0), normal panel speed = 84 -> 123.7528%
    //      inverse: speed = (170 - internal_dur) * (89.0 / 49.0), clamped [-600, 290]
    //  - SAPI4 pitch: baseline in Hz (BasePitch default 100)
    static constexpr int kSapi4NormalSpeed = 84;
    static constexpr int kSapi4NormalPitch = 100;
    static constexpr double kSapi4DurOffset = 170.0;
    static constexpr double kSapi4DurSlope = 49.0 / 89.0;  // 0x1023a2e4 = 0.5505618f
    static constexpr double kSapi4NormalDur = kSapi4DurOffset - kSapi4NormalSpeed * kSapi4DurSlope;
    void SetSapi4Speed(int speed) {
        const double clamped = speed < -600 ? -600.0 : speed > 290 ? 290.0 : double(speed);
        const double dur = kSapi4DurOffset - clamped * kSapi4DurSlope;
        rate = dur > 10.0 ? (kSapi4NormalDur / dur) : (kSapi4NormalDur / 10.0);
    }
    void SetSapi4Pitch(int hz) { pitch = hz > 0 ? double(hz) / kSapi4NormalPitch : 1.0; }
    int Sapi4Speed() const {
        const double dur = rate > 0.05 ? (kSapi4NormalDur / rate) : 500.0;
        const int s = int((kSapi4DurOffset - dur) / kSapi4DurSlope + (kSapi4DurOffset >= dur ? 0.5 : -0.5));
        return s < -600 ? -600 : s > 290 ? 290 : s;
    }
    int Sapi4Pitch() const { return int(pitch * kSapi4NormalPitch + 0.5); }
    // SAPI5: rate/pitch -10..10 (verified against ettsengines5.dll .rdata 0x10014198..b0):
    //   rate  -> 3^(r/10)  (step 1.116 / 0.8961)
    //   pitch -> 2^(p/24)  (half-semitone per step: 1.0293 / 0.97153, +/-5 st at +/-10)
    void SetSapi5Rate(int r);
    void SetSapi5Pitch(int steps);
    void SetSapi5Volume(int percent) { volume = percent < 0 ? 0.0 : percent > 100 ? 1.0 : percent / 100.0; }
};

struct PhraseSpec {
    std::vector<PhoneInfo> phones;
    BreakKind end = BreakKind::Final;
    int focusWord = -1;       // phonetic word index carrying nuclear accent (IK-2/3/7 or de-accented final pronoun)
    int emphWord = -1;        // phonetic word index carrying '<<<' emphasis (after 'именно'/'но'/'даже')
    int ikHint = 0;           // explicit rusvox IK override (0 = auto; 1..13 from physical.int)
    bool interjectionEnd = false; // FUN_10226cf0 DAT_1075fc10 interjection before break ('да', 'нет', 'ага', 'ура'...)
    bool isLast = false;
    bool glue = false;        // continues without a break (split by an inline tag)
};

struct SynthStats {
    std::size_t units = 0, substitutions = 0, insertedPauses = 0, voicedGrains = 0, unvoicedGrains = 0;
};

class Synthesizer {
public:
    explicit Synthesizer(const UnitDatabase& db) : m_db(db) {}
    // Appends the phrase audio (and its trailing pause) to pcm.
    void RenderPhrase(const PhraseSpec& phrase, const SynthParams& params,
                      std::vector<float>& pcm, SynthStats& stats, std::string* trace = nullptr) const;

    // Ensures every adjacent pair has a unit, substituting close phones or
    // inserting a short pause. Exposed for diagnostics.
    void Repair(std::vector<PhoneInfo>& phones, SynthStats& stats) const;

private:
    const UnitDatabase& m_db;
};

} // namespace ntts
