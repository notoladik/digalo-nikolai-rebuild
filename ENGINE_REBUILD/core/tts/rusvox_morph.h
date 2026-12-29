#pragma once
// Native ELAN rusvox morphological analyzer, stress dictionary, clitic stress-transfer
// rules (tr_file1/2.lst), and declined numeral tables (digit1..4.ini) read directly
// from nicolai16.dat STAD SLOT0 (63,294 Russian stems + full Zaliznyak paradigms).

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ntts {

enum class MorphPos : std::uint8_t {
    Unknown = 0,
    NounSg = 1,
    NounPl = 2,
    AdjFull = 3,
    AdjShort = 4,
    AdjComp = 5,
    VerbPres = 6,
    VerbPastPart = 7,
    NumPron = 8,
    Indecl = 9,
    Direct = 10,
};

enum class MorphCase : std::uint8_t {
    Unknown = 0,
    Nom = 1,
    Gen = 2,
    Dat = 3,
    Acc = 4,
    Ins = 5,
    Prep = 6,
};

enum class MorphGender : std::uint8_t {
    Unknown = 0,
    Masc = 1,
    Fem = 2,
    Neut = 3,
    Pl = 4,
};

struct MorphAnalysis {
    MorphPos pos = MorphPos::Unknown;
    MorphCase cas = MorphCase::Unknown;
    MorphGender gender = MorphGender::Unknown;
    bool animate = false;
    bool plural = false;
    int stressChar = -1;     // 0-based char index of stressed vowel in the word
    int yoChar = -1;         // 0-based char index where 'е' corresponds to 'ё' in d.dat (-1 if none)
    int flxFormIdx = 0;      // 1-based form index in non_verb/vverb flx table
};

struct TransferRule {
    std::u32string replacement; // replacement letters (lowercase)
    int stress = -1;            // vowel index carrying '<' or '>' stress (-1 = unstressed clitic)
    bool secondary = false;     // '>' secondary stress (physical.int gtFirst/gtMid/gtLast & Len[0])
    bool isUnstressed = false;  // no '<' or '>' in tr_file1.lst (unstressed proclitic/enclitic)
    bool isAbbrev = false;      // short abbreviation in tr_file1.lst ('м', 'см', 'руб', etc.)
    bool takesStressFromNext = false; // e.g. 'без вести' -> 'бе<з вести' (de-stress next word!)
};

class RusvoxMorph {
public:
    bool LoadFromBank(const std::string& bankPath, std::string& error);
    bool Loaded() const { return m_loaded; }

    // Full morphological analysis of a lowercase Cyrillic word (also checks TitleCase proper nouns).
    std::vector<MorphAnalysis> AnalyzeWord(const std::u32string& lowerWord) const;

    // Context-aware resolution for a single word at index `at` inside a phrase:
    // uses preceding prepositions, numerals, and adjectives to disambiguate homographs
    // (e.g. 'два го́рода' vs 'большие города́', 'у до́ма' vs 'новые дома́', 'нет воды́' vs 'тёплые во́ды').
    // Returns true if found in nicolai16.dat d.dat; writes stressChar and optional safe 'ё' restoration.
    bool ResolveInContext(const std::vector<std::u32string>& phraseWords, std::size_t at,
                          int& stressChar, std::u32string& outLetters) const;

    // Lookup clitic / stress-transfer rule from tr_file1.lst + tr_file2.lst (349 rules).
    bool LookupTransfer(const std::u32string& lowerWord, const std::u32string& lowerNext,
                        TransferRule& out) const;

    // Infer grammatical (case, gender, animate, plural) of a noun word for numeral agreement.
    // Uses preceding preposition (if any) to narrow ambiguous noun forms.
    bool InferNounGrammar(const std::u32string& lowerNoun, const std::u32string& lowerPrev,
                          MorphCase& cas, MorphGender& gender, bool& animate, bool& plural) const;

    // Pre-stressed cardinal word lookup directly from digit1..4.ini in nicolai16.dat.
    // Returns UTF-32 text with '<' stress marks (empty if not available).
    std::u32string DigitUnit(int digit, int rusvoxCaseSlot, int genderAnimSlot) const;
    std::u32string DigitTen(int tenDigit, int rusvoxCaseSlot) const;
    std::u32string DigitHundred(int hunDigit, int rusvoxCaseSlot) const;
    std::u32string DigitTeen(int teenVal, int rusvoxCaseSlot) const;

private:
    struct DIndEntry {
        std::string maxKeyNorm; // CP866 with ё->е
        std::uint32_t count = 0;
    };
    struct StemHit {
        std::string rawStem;    // raw CP866 (preserves ё = 0xF1)
        std::uint8_t meta[8] = {};
        std::uint8_t metaLen = 0;
        int yoIdx = -1;
    };
    struct TrEntry {
        std::u32string nextWord; // empty = unconditional
        TransferRule rule;
    };

    bool LookupF1(const std::string& endingCp866, std::vector<std::pair<std::uint8_t, std::uint8_t>>& out) const;
    void LookupDDat(const std::string& stemCp866, std::vector<StemHit>& out) const;
    std::uint8_t GetTypeChar(int pos, int stype, int formIdx) const;

    static std::string ToCp866(const std::u32string& s);
    static std::u32string FromCp866(const std::string& s);
    static std::string NormYoCp866(const std::string& s);

    bool m_loaded = false;
    std::vector<std::uint8_t> m_f1;
    std::vector<std::uint8_t> m_f2;
    std::vector<std::uint8_t> m_nv1;
    std::vector<std::uint8_t> m_nv2;
    std::vector<std::uint8_t> m_vv1;
    std::vector<std::uint8_t> m_vv2;
    std::vector<std::uint8_t> m_types;
    std::vector<std::uint8_t> m_ddat;
    std::vector<DIndEntry> m_dind;
    std::vector<std::uint8_t> m_dig1;
    std::vector<std::uint8_t> m_dig2;
    std::vector<std::uint8_t> m_dig3;
    std::vector<std::uint8_t> m_dig4;
    std::unordered_map<std::u32string, std::vector<TrEntry>> m_tr;
};

} // namespace ntts
