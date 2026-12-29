#include "russian_frontend.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>

namespace nikolai {
namespace {

char32_t Lower(char32_t c) {
    if (c >= U'А' && c <= U'Я') return c + 0x20;
    if (c == U'Ё') return U'ё';
    return c;
}

bool IsRussianLetter(char32_t c) {
    c = Lower(c);
    return (c >= U'а' && c <= U'я') || c == U'ё';
}

bool IsVowel(char32_t c) {
    switch (c) {
        case U'а': case U'о': case U'у': case U'ы': case U'э':
        case U'я': case U'ё': case U'ю': case U'и': case U'е': return true;
        default: return false;
    }
}

bool IsVowelLabel(const std::string& label) {
    if (label.empty()) return false;
    return std::string("aouiyeAOUXE").find(label[0]) != std::string::npos;
}

bool DecodeUtf8(const std::string& input, std::u32string& output) {
    output.clear();
    for (std::size_t i = 0; i < input.size();) {
        const auto first = static_cast<std::uint8_t>(input[i]);
        char32_t value = 0;
        std::size_t length = 0;
        if (first < 0x80) { value = first; length = 1; }
        else if ((first & 0xE0) == 0xC0) { value = first & 0x1F; length = 2; }
        else if ((first & 0xF0) == 0xE0) { value = first & 0x0F; length = 3; }
        else if ((first & 0xF8) == 0xF0) { value = first & 0x07; length = 4; }
        else return false;
        if (length > input.size() - i) return false;
        for (std::size_t j = 1; j < length; ++j) {
            const auto next = static_cast<std::uint8_t>(input[i + j]);
            if ((next & 0xC0) != 0x80) return false;
            value = (value << 6) | (next & 0x3F);
        }
        if ((length == 2 && value < 0x80) || (length == 3 && value < 0x800) ||
            (length == 4 && value < 0x10000) || value > 0x10FFFF ||
            (value >= 0xD800 && value <= 0xDFFF)) return false;
        output.push_back(value);
        i += length;
    }
    return true;
}

std::string EncodeUtf8(const std::u32string& input) {
    std::string result;
    for (const auto c : input) {
        if (c < 0x80) result.push_back(static_cast<char>(c));
        else if (c < 0x800) {
            result.push_back(static_cast<char>(0xC0 | (c >> 6)));
            result.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else if (c < 0x10000) {
            result.push_back(static_cast<char>(0xE0 | (c >> 12)));
            result.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            result.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return result;
}

std::u32string FromCp1251(const std::string& bytes) {
    std::u32string result;
    for (const unsigned char byte : bytes) {
        if (byte < 0x80) result.push_back(byte);
        else if (byte == 0xA8) result.push_back(U'Ё');
        else if (byte == 0xB8) result.push_back(U'ё');
        else if (byte >= 0xC0) result.push_back(U'А' + (byte - 0xC0));
        else result.push_back(U' ');
    }
    return result;
}

std::u32string TrimLower(const std::u32string& text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == U' ' || text[begin] == U'\t')) ++begin;
    while (end > begin && (text[end - 1] == U' ' || text[end - 1] == U'\t' ||
                           text[end - 1] == U'\r')) --end;
    std::u32string result(text.begin() + static_cast<std::ptrdiff_t>(begin),
                          text.begin() + static_cast<std::ptrdiff_t>(end));
    for (auto& c : result) c = Lower(c);
    return result;
}

const std::array<std::string, 66>& Labels() {
    static const std::array<std::string, 66> labels = {
        "# ","p ","p'","b ","b'","m ","m'","f ","f'","v ","v'",
        "t ","t'","d ","d'","n ","n'","s ","s'","z ","z'",
        "sh","zh","c ","sc","ch","l ","l'","r ","r'","j ",
        "k ","k'","g ","g'","x ","x'","C ","CH","SC","X ",
        "a0","a1","a3","a4","a5","A0","A1","u0","u1","u4",
        "U0","U4","i0","i1","i4","y0","y1","y4","o0","o1",
        "O0","e0","e4","E0","E4"
    };
    return labels;
}

int Token(const std::string& label) {
    const auto& labels = Labels();
    const auto found = std::find(labels.begin(), labels.end(), label);
    return found == labels.end() ? -1 : static_cast<int>(found - labels.begin());
}

bool Palatalize(std::vector<std::string>& phones) {
    if (phones.empty()) return false;
    auto& last = phones.back();
    if (last.size() != 2 || last[1] != ' ') return false;
    if (std::string("pbmfvtdnszlrkgx").find(last[0]) == std::string::npos)
        return false;
    last[1] = '\'';
    return true;
}

std::string VowelToken(char32_t c, int relativeStress, bool afterSoft) {
    if (c == U'я') c = U'а';
    if (c == U'ё') c = U'о';
    if (c == U'ю') c = U'у';
    if (c == U'о' && relativeStress != 0) c = U'а';
    const char suffix = relativeStress == 0 ? '0' : relativeStress == -1 ? '1' : '4';
    if (c == U'е') return afterSoft ? (relativeStress == 0 ? "E0" : "E4")
                                    : (relativeStress == 0 ? "e0" : "e4");
    if (c == U'э') return relativeStress == 0 ? "e0" : "e4";
    if (c == U'а') return std::string("a") + suffix;
    if (c == U'у') return std::string("u") + suffix;
    if (c == U'и') return std::string("i") + suffix;
    if (c == U'ы') return std::string("y") + suffix;
    if (c == U'о') return "o0";
    return {};
}

bool BuildWord(const std::u32string& pronunciation, std::size_t stressLetter,
               std::vector<std::string>& labels, std::string& error) {
    labels.clear();
    labels.push_back("# ");
    std::vector<std::size_t> vowelPositions;
    for (std::size_t i = 0; i < pronunciation.size(); ++i)
        if (IsVowel(pronunciation[i])) vowelPositions.push_back(i);
    if (vowelPositions.empty()) {
        error = "word has no Russian vowel";
        return false;
    }
    auto stressIt = std::find(vowelPositions.begin(), vowelPositions.end(), stressLetter);
    const std::size_t stressOrdinal = stressIt == vowelPositions.end()
        ? vowelPositions.size() - 1 : static_cast<std::size_t>(stressIt - vowelPositions.begin());
    std::size_t vowelOrdinal = 0;
    for (std::size_t i = 0; i < pronunciation.size(); ++i) {
        const auto c = pronunciation[i];
        if (IsVowel(c)) {
            const int relation = vowelOrdinal == stressOrdinal ? 0
                : vowelOrdinal + 1 == stressOrdinal ? -1 : -2;
            ++vowelOrdinal;
            const bool softening = c == U'и' || c == U'е' || c == U'я' ||
                                   c == U'ё' || c == U'ю';
            const bool afterSoft = softening && Palatalize(labels);
            if ((c == U'я' || c == U'ё' || c == U'ю' || c == U'е') && !afterSoft &&
                (labels.back() == "# " || IsVowelLabel(labels.back()))) {
                labels.push_back("j ");
            }
            const auto vowel = VowelToken(c, relation, afterSoft);
            if (vowel.empty()) { error = "unsupported vowel"; return false; }
            labels.push_back(vowel);
            continue;
        }
        if (c == U'ь') { Palatalize(labels); continue; }
        if (c == U'ъ') continue;
        std::string consonant;
        switch (c) {
            case U'п': consonant="p "; break; case U'б': consonant="b "; break;
            case U'м': consonant="m "; break; case U'ф': consonant="f "; break;
            case U'в': consonant="v "; break; case U'т': consonant="t "; break;
            case U'д': consonant="d "; break; case U'н': consonant="n "; break;
            case U'с': consonant="s "; break; case U'з': consonant="z "; break;
            case U'ш': consonant="sh"; break; case U'ж': consonant="zh"; break;
            case U'ц': consonant="c "; break; case U'щ': consonant="SC"; break;
            case U'ч': consonant="ch"; break; case U'л': consonant="l "; break;
            case U'р': consonant="r "; break; case U'й': consonant="j "; break;
            case U'к': consonant="k "; break; case U'г': consonant="g "; break;
            case U'х': consonant="x "; break;
            default: error = "unsupported Russian letter"; return false;
        }
        labels.push_back(consonant);
    }
    if (labels.size() > 1) {
        auto& last = labels.back();
        if (last == "b ") last = "p ";
        else if (last == "d ") last = "t ";
        else if (last == "g ") last = "k ";
        else if (last == "z ") last = "s ";
        else if (last == "zh") last = "sh";
        else if (last == "v ") last = "f ";
    }
    labels.push_back("# ");
    return true;
}

} // namespace

bool RussianFrontEnd::LoadExceptions(const std::filesystem::path& path,
                                     std::string& error) {
    m_exceptions.clear();
    std::ifstream input(path, std::ios::binary);
    if (!input) { error = "cannot open CP1251 exception dictionary"; return false; }
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '/' || line[0] == ';') continue;
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const auto key = TrimLower(FromCp1251(line.substr(0, colon)));
        if (key.empty()) continue;
        const auto first = line.find('<', colon);
        const auto second = first == std::string::npos ? first : line.find('<', first + 1);
        const auto close = second == std::string::npos ? second : line.find('>', second + 1);
        if (close == std::string::npos) continue;
        const auto head = TrimLower(FromCp1251(line.substr(first + 1, second - first - 1)));
        const auto tail = TrimLower(FromCp1251(line.substr(second + 1, close - second - 1)));
        if (head.empty()) continue;
        Entry entry;
        entry.pronunciation = head + tail;
        entry.stressedLetter = head.size() - 1;
        if (!IsVowel(entry.pronunciation[entry.stressedLetter])) continue;
        m_exceptions.emplace(key, std::move(entry));
    }
    if (!input.eof()) { error = "cannot read exception dictionary"; return false; }
    return true;
}

bool RussianFrontEnd::PronounceText(const std::string& utf8,
                                    std::vector<PronouncedWord>& words,
                                    std::string& error) const {
    words.clear();
    std::u32string text;
    if (!DecodeUtf8(utf8, text)) { error = "text is not valid UTF-8"; return false; }
    std::size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && !IsRussianLetter(text[at])) ++at;
        const auto start = at;
        while (at < text.size() && IsRussianLetter(text[at])) ++at;
        if (start == at) continue;
        std::u32string spelling(text.begin() + static_cast<std::ptrdiff_t>(start),
                                text.begin() + static_cast<std::ptrdiff_t>(at));
        for (auto& c : spelling) c = Lower(c);
        const auto found = m_exceptions.find(spelling);
        const auto& pronounced = found == m_exceptions.end()
            ? spelling : found->second.pronunciation;
        std::size_t stress = pronounced.size();
        if (found != m_exceptions.end()) stress = found->second.stressedLetter;
        else {
            for (std::size_t i = 0; i < pronounced.size(); ++i)
                if (pronounced[i] == U'ё') { stress = i; break; }
            if (stress == pronounced.size())
                for (std::size_t i = 0; i < pronounced.size(); ++i)
                    if (IsVowel(pronounced[i])) stress = i;
        }
        PronouncedWord word;
        word.spellingUtf8 = EncodeUtf8(spelling);
        word.usedException = found != m_exceptions.end();
        if (!BuildWord(pronounced, stress, word.phoneLabels, error)) {
            error = word.spellingUtf8 + ": " + error;
            words.clear();
            return false;
        }
        for (const auto& label : word.phoneLabels) {
            const auto token = Token(label);
            if (token < 0) {
                error = word.spellingUtf8 + ": DSC has no token " + label;
                words.clear();
                return false;
            }
            word.phones.push_back(static_cast<std::uint8_t>(token));
        }
        words.push_back(std::move(word));
    }
    if (words.empty()) { error = "text has no Russian words"; return false; }
    return true;
}

} // namespace nikolai
