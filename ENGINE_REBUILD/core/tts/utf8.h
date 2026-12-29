#pragma once
// Small UTF-8 / CP1251 / letter-class helpers shared by the text pipeline.

#include <cstdint>
#include <string>

namespace ntts {

inline std::u32string DecodeUtf8(const std::string& in) {
    std::u32string out;
    for (std::size_t i = 0; i < in.size();) {
        const auto b = static_cast<unsigned char>(in[i]);
        char32_t v; std::size_t n;
        if (b < 0x80) { v = b; n = 1; }
        else if ((b & 0xE0) == 0xC0) { v = b & 0x1F; n = 2; }
        else if ((b & 0xF0) == 0xE0) { v = b & 0x0F; n = 3; }
        else if ((b & 0xF8) == 0xF0) { v = b & 0x07; n = 4; }
        else { ++i; out.push_back(U' '); continue; }
        if (i + n > in.size()) break;
        bool ok = true;
        for (std::size_t j = 1; j < n; ++j) {
            const auto c = static_cast<unsigned char>(in[i + j]);
            if ((c & 0xC0) != 0x80) { ok = false; break; }
            v = (v << 6) | (c & 0x3F);
        }
        if (!ok) { ++i; out.push_back(U' '); continue; }
        out.push_back(v);
        i += n;
    }
    return out;
}

inline std::string EncodeUtf8(const std::u32string& in) {
    std::string r;
    for (const char32_t c : in) {
        if (c < 0x80) r.push_back(static_cast<char>(c));
        else if (c < 0x800) {
            r.push_back(static_cast<char>(0xC0 | (c >> 6)));
            r.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else if (c < 0x10000) {
            r.push_back(static_cast<char>(0xE0 | (c >> 12)));
            r.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            r.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else {
            r.push_back(static_cast<char>(0xF0 | (c >> 18)));
            r.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
            r.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            r.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return r;
}

inline std::u32string FromCp1251(const std::string& bytes) {
    std::u32string r;
    r.reserve(bytes.size());
    for (const unsigned char b : bytes) {
        if (b < 0x80) r.push_back(b);
        else if (b == 0xA8) r.push_back(U'Ё');
        else if (b == 0xB8) r.push_back(U'ё');
        else if (b >= 0xC0) r.push_back(static_cast<char32_t>(U'А' + (b - 0xC0)));
        else if (b == 0x96 || b == 0x97) r.push_back(U'-');
        else r.push_back(U' ');
    }
    return r;
}

inline bool IsCyrUpper(char32_t c) { return (c >= U'А' && c <= U'Я') || c == U'Ё'; }
inline bool IsCyrLower(char32_t c) { return (c >= U'а' && c <= U'я') || c == U'ё'; }
inline bool IsCyr(char32_t c) { return IsCyrUpper(c) || IsCyrLower(c); }
inline bool IsLatUpper(char32_t c) { return c >= U'A' && c <= U'Z'; }
inline bool IsLatLower(char32_t c) { return c >= U'a' && c <= U'z'; }
inline bool IsLat(char32_t c) { return IsLatUpper(c) || IsLatLower(c); }
inline bool IsDigit(char32_t c) { return c >= U'0' && c <= U'9'; }
inline bool IsLetter(char32_t c) { return IsCyr(c) || IsLat(c); }

inline char32_t Lower(char32_t c) {
    if (c >= U'А' && c <= U'Я') return c + 0x20;
    if (c == U'Ё') return U'ё';
    if (IsLatUpper(c)) return c + 0x20;
    return c;
}

inline std::u32string LowerStr(std::u32string s) {
    for (auto& c : s) c = Lower(c);
    return s;
}

inline bool IsVowelLetter(char32_t c) {
    switch (Lower(c)) {
        case U'а': case U'о': case U'у': case U'ы': case U'э':
        case U'я': case U'ё': case U'ю': case U'и': case U'е': return true;
        default: return false;
    }
}

inline int CountVowels(const std::u32string& w) {
    int n = 0;
    for (auto c : w) n += IsVowelLetter(c) ? 1 : 0;
    return n;
}

} // namespace ntts
