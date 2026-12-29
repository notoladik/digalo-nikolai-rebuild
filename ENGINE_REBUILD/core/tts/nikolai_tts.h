#pragma once
// Public portable API of the Nikolai TTS rewrite (no SAPI / Windows deps).

#include "synth.h"
#include "lexicon.h"
#include "normalizer.h"
#include "phonetizer.h"
#include "rusvox_morph.h"
#include "unit_db.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ntts {

class Engine {
public:
    bool Open(const std::string& bank, const std::string& excDict, const std::string& abbDict,
              std::string& error, const std::string& voiceOverride = "");
    double VoiceBaseF0() const { return m_db.BaseF0(); }
    int SampleRate() const { return m_db.SampleRate(); }
    bool ExportNvb(const std::string& outPath, std::string& error) const { return m_db.SaveNvb(outPath, error); }
    SynthParams& Params() { return m_params; }
    // Text -> 16 kHz mono int16 PCM.
    bool Synthesize(const std::string& utf8, std::vector<std::int16_t>& pcm, std::string* trace = nullptr,
                    SynthStats* stats = nullptr) const;
    // Same with explicit parameters (thread-safe on a shared, opened Engine).
    bool Synthesize(const std::string& utf8, const SynthParams& params, std::vector<std::int16_t>& pcm,
                    std::string* trace = nullptr, SynthStats* stats = nullptr) const;
    // Text -> phrases (for diagnostics / tests).
    std::vector<PhraseSpec> Analyze(const std::string& utf8, std::string* trace = nullptr,
                                    bool collapseRepeats = true) const;

private:
    UnitDatabase m_db;
    RusvoxMorph m_morph;
    Lexicon m_lex;
    Normalizer m_norm;
    Phonetizer m_phon;
    std::unique_ptr<Synthesizer> m_synth;
    SynthParams m_params;
};

} // namespace ntts

// ---- C API (for SAPI / other adapters) ----
extern "C" {
typedef struct ntts_engine ntts_engine;
ntts_engine* ntts_open(const char* bank, const char* exc, const char* abb, char* err, int errLen);
void ntts_close(ntts_engine* e);
// rate 1.0 = normal tempo; pitch/volume are multipliers; intonation 0 = monotone.
void ntts_set_params(ntts_engine* e, double rate, double pitch, double intonation, double volume);
// Melody shape: accent height (1.0), declination and final level in semitones (2.0, -2.5).
void ntts_set_prosody(ntts_engine* e, double accent, double declination, double finalLowSemitones);
// SAPI4 units: speed (84 = normal, proportional), baseline pitch in Hz (100 = normal).
void ntts_set_sapi4(ntts_engine* e, int speed, int pitchHz);
// SAPI5 units: rate/pitch -10..10 (rate +10 = 3x faster, pitch in semitones), volume 0..100.
void ntts_set_sapi5(ntts_engine* e, int rate, int pitch, int volumePercent);
// Text may contain SAPI4 tags: \Spd=N\ \Pit=N\ \Vol=N\ \Pau=ms\ \Rst\ ; stress: +before vowel or U+0301 after it.
// Returns sample count (16 kHz mono int16), buffer freed by ntts_free.
int ntts_synthesize(ntts_engine* e, const char* utf8, short** samples);
void ntts_free(short* samples);
}
