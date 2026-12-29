#include "lexicon.h"

#include "utf8.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>

namespace ntts {
namespace {

std::u32string Trim(const std::u32string& s) {
    std::size_t b = 0, e = s.size();
    while (b < e && (s[b] == U' ' || s[b] == U'\t' || s[b] == U'\r')) ++b;
    while (e > b && (s[e - 1] == U' ' || s[e - 1] == U'\t' || s[e - 1] == U'\r')) --e;
    return s.substr(b, e - b);
}

std::vector<std::u32string> SplitWords(const std::u32string& s) {
    std::vector<std::u32string> r;
    std::u32string cur;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char32_t c = s[i];
        const bool sep = c == U' ' || c == U'\t' || (c == U'#' && i + 1 < s.size() && s[i + 1] == U'#');
        if (sep) {
            if (c == U'#') ++i;
            if (!cur.empty()) r.push_back(cur);
            cur.clear();
        } else if (c != U'#') {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) r.push_back(cur);
    return r;
}

int CommonWordStress(const std::u32string& w) {
    // High-frequency Russian words often omitted from exc_rus.txt (exception-only lexicon).
    // Value is the 0-based character index of the stressed vowel.
    static const std::map<std::u32string, int> kCommon = {
        // Numerals & ordinals
        {U"один", 2}, {U"одна", 3}, {U"одно", 3}, {U"одну", 3}, {U"одни", 3},
        {U"одного", 5}, {U"одному", 5}, {U"одним", 3}, {U"одном", 3}, {U"одной", 3},
        {U"второй", 4}, {U"вторая", 4}, {U"второе", 4}, {U"второго", 4}, {U"второму", 4},
        {U"втором", 4}, {U"вторым", 4}, {U"вторую", 4}, {U"вторые", 4},
        {U"шестой", 4}, {U"шестая", 4}, {U"шестое", 4}, {U"шестого", 4}, {U"шестому", 4},
        {U"шестом", 4}, {U"шестым", 4}, {U"шестую", 4}, {U"шестые", 4},
        {U"седьмой", 5}, {U"седьмая", 5}, {U"седьмое", 5}, {U"седьмого", 5}, {U"седьмому", 5},
        {U"седьмом", 5}, {U"седьмым", 5}, {U"седьмую", 5},
        {U"восьмой", 5}, {U"восьмая", 5}, {U"восьмое", 5}, {U"восьмого", 5}, {U"восьмому", 5},
        {U"восьмом", 5}, {U"восьмым", 5}, {U"восьмую", 5},
        {U"сороковой", 7}, {U"сороковая", 7}, {U"сороковое", 7}, {U"сорокового", 7}, {U"сороковом", 7},
        {U"четыре", 3}, {U"пятьдесят", 7}, {U"шестьдесят", 8}, {U"семьдесят", 1}, {U"восемьдесят", 1},
        {U"девяносто", 5}, {U"тысяча", 1}, {U"тысячи", 1}, {U"тысяч", 1},
        // Question words & pronouns
        {U"какой", 3}, {U"какая", 3}, {U"какое", 3}, {U"какие", 3}, {U"какого", 3},
        {U"какому", 3}, {U"каким", 3}, {U"каких", 3}, {U"какую", 3}, {U"какой", 3},
        {U"такой", 3}, {U"такая", 3}, {U"такое", 3}, {U"такие", 3}, {U"такого", 3},
        {U"другой", 4}, {U"другая", 4}, {U"другое", 4}, {U"другие", 4}, {U"другого", 4},
        {U"почему", 5}, {U"зачем", 3}, {U"когда", 4}, {U"тогда", 4}, {U"всегда", 5},
        {U"никогда", 6}, {U"иногда", 5}, {U"куда", 3}, {U"сюда", 3}, {U"туда", 3},
        {U"откуда", 3}, {U"оттуда", 3}, {U"сколько", 2},
        {U"меня", 3}, {U"тебя", 3}, {U"себя", 3}, {U"его", 2}, {U"ему", 2},
        {U"тебе", 3}, {U"себе", 3}, {U"моя", 2}, {U"мои", 2}, {U"моего", 4},
        {U"твоя", 3}, {U"твои", 3}, {U"своя", 3}, {U"свои", 3}, {U"него", 3}, {U"нему", 3},
        // Frequent conversational words
        {U"привет", 4}, {U"пока", 3}, {U"спасибо", 4}, {U"пожалуйста", 3},
        {U"хорошо", 5}, {U"хорошая", 3}, {U"хороший", 3}, {U"хорошее", 3}, {U"хорошие", 3},
        {U"давай", 3}, {U"давайте", 3}, {U"сейчас", 4}, {U"потом", 3}, {U"теперь", 3},
        {U"опять", 2}, {U"домой", 3}, {U"совсем", 4}, {U"вообще", 5}, {U"сегодня", 3},
        {U"вчера", 4}, {U"завтра", 1}, {U"конечно", 3}, {U"наверное", 3}, {U"понятно", 3},
        {U"потому", 5}, {U"поэтому", 2}, {U"большой", 5}, {U"большая", 5}, {U"большое", 5},
        {U"большие", 5}, {U"декабря", 6}, {U"января", 5}, {U"февраля", 6}, {U"октября", 6},
        {U"ноября", 5}, {U"сентября", 7}, {U"апреля", 3}, {U"июня", 2}, {U"июля", 2},
        {U"году", 3}, {U"годов", 3}, {U"годах", 3}, {U"минут", 3}, {U"минуту", 3},
        {U"минута", 3}, {U"минуты", 3}, {U"секунд", 3}, {U"секунду", 3}, {U"секунда", 3},
        {U"человек", 5}, {U"сказал", 4}, {U"сказала", 4}, {U"сказать", 4}, {U"дела", 3}, {U"делаю", 1},
        {U"говорю", 5}, {U"говоришь", 5}, {U"говорит", 5}, {U"говорим", 5}, {U"говорите", 5},
        {U"говорят", 5}, {U"говорить", 5}, {U"говорил", 5}, {U"говорила", 5},
        {U"хочу", 3}, {U"могу", 3}, {U"иду", 2}, {U"бегу", 3}, {U"сижу", 3},
        {U"стою", 3}, {U"лежу", 3}, {U"люблю", 4}, {U"смотрю", 5}, {U"понял", 1}, {U"поняла", 5},
    };
    auto it = kCommon.find(w);
    return it != kCommon.end() ? it->second : -1;
}

int DefaultStress(const std::u32string& w) {
    std::vector<int> v;
    for (int i = 0; i < static_cast<int>(w.size()); ++i)
        if (IsVowelLetter(w[static_cast<std::size_t>(i)])) v.push_back(i);
    if (v.empty()) return -1;
    if (v.size() == 1) return v[0];
    // Very rough Russian default: common endings first, then penultimate.
    auto ends = [&](const char32_t* suf) {
        const std::u32string s(suf);
        return w.size() > s.size() && w.compare(w.size() - s.size(), s.size(), s) == 0;
    };
    if (ends(U"ость") || ends(U"ание") || ends(U"ения") || ends(U"ировать") || ends(U"ами"))
        return v[v.size() >= 3 ? v.size() - 3 + (ends(U"ами") ? 1 : 0) : 0];
    if (ends(U"ать") || ends(U"ять") || ends(U"ить") || ends(U"еть")) return v[v.size() - 1];
    return v[v.size() - 2];
}

} // namespace

WordPron Lexicon::ParseMarked(const std::u32string& marked) {
    WordPron r;
    bool plusPending = false;
    for (char32_t c : marked) {
        if (c == U'+') { plusPending = true; continue; }
        if (c == U'<' || c == U'`' || c == U'\'' || c == 0x301) {
            if (!r.letters.empty() && IsVowelLetter(r.letters.back()) && (r.stress < 0 || c == U'<'))
                r.stress = static_cast<int>(r.letters.size()) - 1;
            continue;
        }
        if (!IsLetter(c) && c != U'-') continue;
        const char32_t l = Lower(c);
        if (plusPending && IsVowelLetter(l)) { r.stress = static_cast<int>(r.letters.size()); }
        plusPending = false;
        r.letters.push_back(l);
    }
    if (r.stress < 0) {
        for (std::size_t i = 0; i < r.letters.size(); ++i)
            if (r.letters[i] == U'ё') { r.stress = static_cast<int>(i); break; }
    }
    return r;
}

bool Lexicon::Load(const std::string& path, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "cannot open exception dictionary " + path; return false; }
    std::string raw;
    std::map<std::u32string, int> stemVotes;
    while (std::getline(in, raw)) {
        if (raw.size() < 3 || raw[0] == '/') continue;
        const std::u32string line = FromCp1251(raw);
        const auto colon = line.find(U':');
        if (colon == std::u32string::npos) continue;
        const auto open = line.find(U'<', colon);
        const auto close = line.rfind(U'>');
        if (open == std::u32string::npos || close == std::u32string::npos || close <= open) continue;
        const bool ignoreCase = line.find(U"/i", close) != std::u32string::npos;
        const auto keyWords = SplitWords(LowerStr(Trim(line.substr(0, colon))));
        const auto pronWords = SplitWords(line.substr(open + 1, close - open - 1));
        if (keyWords.empty() || keyWords.size() != pronWords.size()) continue;
        std::vector<WordPron> prons;
        for (const auto& pw : pronWords) {
            auto p = ParseMarked(pw);
            p.fromLexicon = true;
            prons.push_back(std::move(p));
        }
        std::u32string key;
        for (std::size_t i = 0; i < keyWords.size(); ++i) {
            if (i) key.push_back(U' ');
            key += keyWords[i];
        }
        auto it = m_entries.find(key);
        if (it != m_entries.end() && !ignoreCase) continue;  // keep the generic entry
        m_entries[key] = prons;
        m_maxWords = std::max(m_maxWords, keyWords.size());
        if (keyWords.size() == 1 && keyWords[0].find(U'-') != std::u32string::npos && prons[0].letters == keyWords[0]) {
            // hyphenated entry: also learn each part
            std::u32string marked = pronWords[0];
            std::size_t a = 0;
            while (a <= marked.size()) {
                std::size_t e = marked.find(U'-', a);
                if (e == std::u32string::npos) e = marked.size();
                WordPron part = ParseMarked(marked.substr(a, e - a));
                if (part.stress >= 0 && CountVowels(part.letters) > 1) m_sorted.emplace_back(part.letters, part.stress);
                a = e + 1;
            }
        }
        for (std::size_t k = 0; k < keyWords.size(); ++k)
            if (prons[k].stress >= 0 && prons[k].letters == keyWords[k] && (keyWords.size() == 1 || CountVowels(keyWords[k]) > 1))
                m_sorted.emplace_back(keyWords[k], prons[k].stress);
    }
    std::sort(m_sorted.begin(), m_sorted.end());
    m_sorted.erase(std::unique(m_sorted.begin(), m_sorted.end(),
                               [](auto& x, auto& y) { return x.first == y.first; }), m_sorted.end());
    if (m_entries.empty()) { error = "exception dictionary is empty"; return false; }
    return true;
}

std::size_t Lexicon::Match(const std::vector<std::u32string>& words, std::size_t at,
                           std::vector<WordPron>& out) const {
    const std::size_t maxN = std::min(m_maxWords, words.size() - at);
    for (std::size_t n = maxN; n >= 1; --n) {
        std::u32string key;
        for (std::size_t i = 0; i < n; ++i) {
            if (i) key.push_back(U' ');
            key += words[at + i];
        }
        auto it = m_entries.find(key);
        if (it != m_entries.end()) { out = it->second; return n; }
        if (n == 1) break;
    }
    return 0;
}

int Lexicon::GuessStressByStem(const std::u32string& w) const {
    // Analogy: the dictionary word of similar length sharing the longest
    // prefix (typically another form of the same lemma) lends its stress
    // position, if that position is a vowel in w as well.
    const std::size_t minStem = w.size() >= 5 ? 4 : 3;
    for (std::size_t L = w.size() - 1; L >= minStem; --L) {
        const std::u32string stem = w.substr(0, L);
        if (CountVowels(stem) == 0) break;
        auto it = std::lower_bound(m_sorted.begin(), m_sorted.end(), std::make_pair(stem, -1));
        int best = -1, bestDiff = 99;
        std::map<int, int> votes;
        for (int seen = 0; it != m_sorted.end() && seen < 2000; ++it, ++seen) {
            if (it->first.compare(0, stem.size(), stem) != 0) break;
            const int diff = std::abs(static_cast<int>(it->first.size()) - static_cast<int>(w.size()));
            if (diff > 2) continue;
            static const std::u32string endings[] = {U"", U"а", U"я", U"о", U"е", U"ь", U"й", U"ы", U"и", U"у",
                U"ый", U"ий", U"ой", U"ая", U"яя", U"ое", U"ее", U"ть", U"ти", U"чь", U"ия", U"ие", U"ться", U"ись", U"ся"};
            const std::u32string rest = it->first.substr(stem.size());
            if (std::find(std::begin(endings), std::end(endings), rest) == std::end(endings)) continue;
            const int st = it->second;
            if (st >= static_cast<int>(w.size()) || !IsVowelLetter(w[static_cast<std::size_t>(st)])) continue;
            votes[st] += 3 - diff;
            if (diff < bestDiff) { bestDiff = diff; best = st; }
        }
        if (!votes.empty()) {
            auto top = std::max_element(votes.begin(), votes.end(), [](auto& x, auto& y) { return x.second < y.second; });
            return top->first;
        }
        if (L == minStem) break;
    }
    return -1;
}

WordPron Lexicon::PronounceInContext(const std::vector<std::u32string>& phraseWords, std::size_t at) const {
    if (at >= phraseWords.size()) return {};
    const std::u32string& word = phraseWords[at];
    WordPron r;
    auto it = m_entries.find(word);
    if (it != m_entries.end() && it->second.size() == 1) return it->second[0];

    // Prolonged vowel (3+ identical vowels in a row, e.g. 'привеееет', 'урааааа'):
    // stress it automatically! (2-letter runs like 'синее', 'хорошее', 'зоопарк' stay normal words.)
    for (std::size_t i = 0; i + 2 < word.size(); ++i) {
        if (IsVowelLetter(word[i]) && word[i] == word[i + 1] && word[i] == word[i + 2]) {
            r.letters = word;
            r.stress = static_cast<int>(i);
            return r;
        }
    }
    // If the word has 3+ repeated consonants ('пппппривет', 'дддддела', 'сссссупер'),
    // look up stress on the deduplicated base word and map the stress index back!
    bool hasLongRun = false;
    for (std::size_t i = 0; i + 2 < word.size(); ++i) {
        if (word[i] == word[i + 1] && word[i] == word[i + 2]) { hasLongRun = true; break; }
    }
    if (hasLongRun) {
        std::u32string base;
        std::vector<int> origIdx;
        for (std::size_t i = 0; i < word.size();) {
            std::size_t j = i + 1;
            while (j < word.size() && word[j] == word[i]) ++j;
            if (j - i >= 3) {
                base.push_back(word[i]);
                origIdx.push_back(static_cast<int>(i));
            } else {
                for (std::size_t k = i; k < j; ++k) {
                    base.push_back(word[k]);
                    origIdx.push_back(static_cast<int>(k));
                }
            }
            i = j;
        }
        if (base != word && !base.empty()) {
            std::vector<std::u32string> tmp = phraseWords;
            tmp[at] = base;
            WordPron bp = PronounceInContext(tmp, at);
            if (bp.stress >= 0 && bp.stress < static_cast<int>(origIdx.size())) {
                r.letters = word;
                r.stress = origIdx[static_cast<std::size_t>(bp.stress)];
                return r;
            }
        }
    }

    // Native nicolai16.dat rusvox morphological dictionary (63,294 stems + context homograph disambiguation + safe 'ё')
    if (m_morph && m_morph->Loaded()) {
        int morphStress = -1;
        std::u32string morphLetters;
        if (m_morph->ResolveInContext(phraseWords, at, morphStress, morphLetters)) {
            r.letters = morphLetters;
            r.stress = morphStress;
            r.fromLexicon = true;
            // Explicit 'ё' in user input always keeps stress
            for (std::size_t i = 0; i < word.size(); ++i)
                if (word[i] == U'ё') { r.letters = word; r.stress = static_cast<int>(i); break; }
            return r;
        }
    }

    r.letters = word;
    const int common = CommonWordStress(word);
    if (common >= 0 && common < static_cast<int>(word.size())) { r.stress = common; return r; }
    for (std::size_t i = 0; i < word.size(); ++i)
        if (word[i] == U'ё') { r.stress = static_cast<int>(i); return r; }
    if (CountVowels(word) <= 1) {
        for (std::size_t i = 0; i < word.size(); ++i)
            if (IsVowelLetter(word[i])) { r.stress = static_cast<int>(i); break; }
        return r;
    }
    r.stress = GuessStressByStem(word);
    if (r.stress < 0) r.stress = DefaultStress(word);
    return r;
}

WordPron Lexicon::Pronounce(const std::u32string& word) const {
    const std::vector<std::u32string> one = {word};
    return PronounceInContext(one, 0);
}

} // namespace ntts
