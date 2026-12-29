#pragma once
// Stress lexicon built from the original CP1251 exc_rus.txt.
// Format: "key :  <pron> /i" where inside <...> a '<' (or '`') right after a
// vowel marks stress, "##" separates words, and up to five key words map to
// the same number of pronunciation words.

#include "rusvox_morph.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace ntts {

struct WordPron {
    std::u32string letters;   // lowercase orthographic pronunciation
    int stress = -1;          // index of the stressed vowel letter, -1 = none
    bool secondary = false;   // '>' secondary stress from tr_file1.lst (unreduced vowel, lighter F0/dur)
    bool fromLexicon = false;
};

class Lexicon {
public:
    bool Load(const std::string& path, std::string& error);
    void SetMorph(const RusvoxMorph* morph) { m_morph = morph; }

    // Longest multi-word match starting at words[0] (max 5 words).
    // Returns number of consumed words (0 if nothing matched).
    std::size_t Match(const std::vector<std::u32string>& words, std::size_t at,
                      std::vector<WordPron>& out) const;

    // Pronunciation for a single word: lexicon, then native rusvox d.dat morphology,
    // then ё, then stem analogy, then a default rule.
    WordPron Pronounce(const std::u32string& word) const;
    // Context-aware pronunciation using surrounding phrase words for homograph disambiguation
    // ('два го́рода' vs 'большие города́', 'у до́ма' vs 'новые дома́', 'нет воды́' vs 'тёплые во́ды').
    WordPron PronounceInContext(const std::vector<std::u32string>& phraseWords, std::size_t at) const;

    std::size_t Size() const { return m_entries.size(); }

    // Parses text with inline stress marks ('<' or '`' after a vowel,
    // '+' before a vowel). Exposed for the abbreviation table and user text.
    static WordPron ParseMarked(const std::u32string& marked);

private:
    int GuessStressByStem(const std::u32string& w) const;

    const RusvoxMorph* m_morph = nullptr;
    std::unordered_map<std::u32string, std::vector<WordPron>> m_entries;
    std::vector<std::pair<std::u32string, int>> m_sorted;  // single words
    std::size_t m_maxWords = 1;
};

} // namespace ntts
