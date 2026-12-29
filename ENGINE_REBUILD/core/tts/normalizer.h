#pragma once
// Text normalisation: abbreviations (original abb_rus.txt), numbers,
// ordinals, symbols, Latin words and letter-spelled acronyms are expanded
// to Russian words; punctuation becomes prosodic break tokens.

#include "rusvox_morph.h"

#include <string>
#include <vector>

namespace ntts {

enum class BreakKind {
    None, Minor, Comma, Colon, CloseParen, Semicolon, Final, Question, Exclaim, Ellipsis,
    Smile, SmileStrong, Sad, SadStrong, Tilde, TildeStrong
};

struct TextToken {
    bool isBreak = false;
    BreakKind kind = BreakKind::None;
    std::u32string word;   // lowercase Cyrillic, may contain '-' and '+'/'<' stress marks
    bool spelled = false;  // acronym read letter by letter
};

class Normalizer {
public:
    bool LoadAbbreviations(const std::string& path, std::string& error);
    void SetMorph(const RusvoxMorph* morph) { m_morph = morph; }
    std::vector<TextToken> Normalize(const std::string& utf8) const;

    static std::u32string Cardinal(long long n, int gender = 0);       // 0 masc, 1 fem, 2 neut
    static std::u32string Ordinal(long long n, const std::u32string& suffix);
    std::u32string CardinalCase(long long n, MorphCase cas, MorphGender gender, bool animate) const;

private:
    struct Abbr { std::u32string key, keyLower, value; bool letterOnly, upper; };
    std::u32string ExpandAbbreviations(const std::u32string& text) const;
    std::u32string TripleCase(int n, MorphCase cas, MorphGender gender, bool animate) const;
    const RusvoxMorph* m_morph = nullptr;
    std::vector<Abbr> m_abbr;
};

} // namespace ntts
