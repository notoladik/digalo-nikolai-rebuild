#pragma once
// Russian letter-to-phone rules targeting the Nikolai DSC phone set:
// vowel reduction by stress position (0 stressed, 1 first pretonic/initial,
// 3 far pretonic schwa, 5/4 post-tonic schwa), palatalisation, j-glides,
// cluster simplification, final devoicing and regressive voicing
// assimilation across the whole phrase (including c/ch/sc/x -> C/CH/SC/X).

#include <cstdint>
#include <string>
#include <vector>

namespace ntts {

// One phonetic word: a stressed word plus attached clitics.
struct PhoneticWord {
    std::vector<std::u32string> parts;  // orthographic components (lowercase)
    std::vector<int> stress;            // stressed vowel index per part, -1 none
    int mainPart = -1;                  // part carrying the word stress
    bool secondary = false;             // '>' secondary stress (full vowel, lighter physical.int gt/Len0)
    std::u32string display;
};

struct PhoneInfo {
    int ph = 0;
    int word = -1;            // phonetic word index in the phrase, -1 for #
    bool stressed = false;    // primary '<' stressed vowel
    bool secondary = false;   // secondary '>' stressed vowel (tr_file1.lst)
    bool wordFinal = false;   // last phone of its phonetic word
    int repeat = 1;           // >1 for expressive stretching ('привеееет', 'ссссс', 'ррррр')
};

class Phonetizer {
public:
    // Converts a phrase into phones framed by "# ... #".
    // collapseRepeats=true uses smooth PSOLA stretch ('привеееет' -> 1 vowel with repeat=4);
    // collapseRepeats=false matches original mtsyc32.dll (keeps repeated letters as consecutive phones).
    std::vector<PhoneInfo> Phrase(const std::vector<PhoneticWord>& words, bool collapseRepeats = true) const;
    static std::string Labels(const std::vector<PhoneInfo>& phones);

private:
    void Word(const PhoneticWord& w, int index, bool collapseRepeats, std::vector<PhoneInfo>& out) const;
};

} // namespace ntts
