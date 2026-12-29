#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace nikolai {

struct PronouncedWord {
    std::string spellingUtf8;
    std::vector<std::uint8_t> phones;
    std::vector<std::string> phoneLabels;
    bool usedException = false;
};

// Small portable Russian diagnostic front end. It uses stress marks in the
// original CP1251 exception dictionary and fails on unsupported letters.
// It is not yet the original ELAN text analysis engine.
class RussianFrontEnd {
public:
    bool LoadExceptions(const std::filesystem::path& path, std::string& error);
    bool PronounceText(const std::string& utf8,
                       std::vector<PronouncedWord>& words,
                       std::string& error) const;

private:
    struct Entry {
        std::u32string pronunciation;
        std::size_t stressedLetter = 0;
    };
    std::unordered_map<std::u32string, Entry> m_exceptions;
};

} // namespace nikolai
