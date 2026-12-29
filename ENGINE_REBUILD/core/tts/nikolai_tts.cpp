#include "nikolai_tts.h"

#include "utf8.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <set>

namespace ntts {
namespace {

const std::set<std::u32string>& Proclitics() {
    static const std::set<std::u32string> s = {
        U"без", U"безо", U"в", U"во", U"до", U"за", U"из", U"изо", U"к", U"ко", U"на", U"над", U"не",
        U"ни", U"о", U"об", U"обо", U"от", U"ото", U"по", U"под", U"подо", U"пред", U"при", U"про",
        U"с", U"со", U"у", U"и", U"а", U"но", U"для", U"из-за", U"из-под"};
    return s;
}
const std::set<std::u32string>& Enclitics() {
    static const std::set<std::u32string> s = {U"же", U"ж", U"ли", U"ль", U"бы", U"б", U"ка"};
    return s;
}
const std::set<std::u32string>& QuestionWords() {
    // Exact mtsyc32.dll FUN_10215de0 WH-word tables (0x104e8808, 0x104e88f0, 0x104e89e0) + standard Russian WH-words
    static const std::set<std::u32string> s = {
        U"кто", U"кого", U"кому", U"кем", U"ком",
        U"что", U"што", U"чего", U"чему", U"чем", U"чём",
        U"сколько", U"сколь",
        U"какой", U"какого", U"какому", U"каким", U"каком", U"какая", U"какую", U"какою", U"какое",
        U"какие", U"каких", U"какими",
        U"который", U"которого", U"которому", U"которым", U"котором", U"которая", U"которой", U"которую",
        U"которое", U"которые", U"которых", U"которыми",
        U"каков", U"какова", U"каково", U"каковы",
        U"как", U"зачем", U"почему", U"где", U"когда", U"неужели",
        U"куда", U"откуда", U"чей", U"чья", U"чьё", U"чьи", U"отчего", U"почём"};
    return s;
}
// Exact mtsyc32.dll FUN_10226cf0 DAT_1075fc10: interjections lengthened before punctuation
const std::set<std::u32string>& Interjections() {
    static const std::set<std::u32string> s = {
        U"да", U"нет", U"ох", U"ух", U"эх", U"ах", U"о", U"хо", U"а", U"эй", U"ага", U"ну", U"ура", U"ой", U"ай"};
    return s;
}
// Exact mtsyc32.dll FUN_10216970 DAT_1075d050: words triggering '<<<' emphasis on the following stressed word
const std::set<std::u32string>& EmphTriggers() {
    static const std::set<std::u32string> s = {U"именно", U"но", U"даже"};
    return s;
}
// Exact mtsyc32.dll FUN_10216970 DAT_1075cf80: phrase-final personal pronouns that stay de-accented,
// shifting the nuclear accent '<<' left onto the preceding stressed word ('Я ви́жу тебя', 'Дай мне́ его')
const std::set<std::u32string>& FinalDeaccented() {
    static const std::set<std::u32string> s = {
        U"её", U"его", U"меня", U"мне", U"мной", U"мною", U"тебя", U"тебе", U"тобой", U"тобою",
        U"неё", U"него", U"себя", U"себе", U"собой", U"собою", U"их", U"им", U"ими", U"вас", U"вам", U"вами"};
    return s;
}
// Preferred natural boundaries when auto-splitting long comma-less clauses into IK[13] syntagmas
const std::set<std::u32string>& SyntagmaBreakBefore() {
    static const std::set<std::u32string> s = {
        U"и", U"а", U"но", U"или", U"что", U"чтобы", U"который", U"которая", U"которое", U"которые",
        U"где", U"когда", U"если", U"потому", U"поэтому", U"хотя", U"чтоб", U"пока", U"затем"};
    return s;
}

std::u32string Plain(const std::u32string& w) {
    std::u32string r;
    for (char32_t c : w) if (c != U'+' && c != U'<' && c != U'`') r.push_back(c);
    return r;
}

bool HasMarks(const std::u32string& w) {
    return w.find(U'+') != std::u32string::npos || w.find(U'<') != std::u32string::npos;
}

} // namespace

bool Engine::Open(const std::string& bank, const std::string& exc, const std::string& abb,
                  std::string& error, const std::string& voiceOverride) {
    const std::string& audioBank = voiceOverride.empty() ? bank : voiceOverride;
    if (!m_db.Load(audioBank, error)) return false;
    std::string morphErr;
    if (m_morph.LoadFromBank(bank, morphErr)) {
        m_lex.SetMorph(&m_morph);
        m_norm.SetMorph(&m_morph);
    }
    if (!m_lex.Load(exc, error)) return false;
    if (!abb.empty() && !m_norm.LoadAbbreviations(abb, error)) return false;
    m_synth = std::make_unique<Synthesizer>(m_db);
    return true;
}

std::vector<PhraseSpec> Engine::Analyze(const std::string& utf8, std::string* trace, bool collapseRepeats) const {
    std::vector<PhraseSpec> phrases;
    const auto toks = m_norm.Normalize(utf8);
    std::vector<std::u32string> words;
    auto flush = [&](BreakKind kind, bool nextBreakIsComma) {
        if (words.empty()) return;
        // plain lowercase words for lexicon & morphological matching
        std::vector<std::u32string> plain;
        for (auto& w : words) plain.push_back(Plain(w));
        std::vector<std::vector<WordPron>> perWord(words.size());
        std::vector<bool> forceStressedPrep(words.size(), false);
        std::vector<bool> forceEnclitic(words.size(), false);
        std::vector<bool> forceProclitic(words.size(), false);
        for (std::size_t i = 0; i < words.size();) {
            if (HasMarks(words[i])) { perWord[i] = {Lexicon::ParseMarked(words[i])}; ++i; continue; }
            std::vector<WordPron> m;
            const std::size_t used = m_lex.Match(plain, i, m);
            if (used > 1) {
                for (std::size_t k = 0; k < used; ++k) perWord[i + k] = {m[k]};
                i += used;
                continue;
            }
            // Native tr_file1/2.lst rules (all 349 rules: stress transfers, 59 unstressed clitics, 72 '>' secondary words, phonetic overrides)
            TransferRule tr;
            const std::u32string nextW = (i + 1 < plain.size()) ? plain[i + 1] : U"";
            const bool hasTr = m_morph.LookupTransfer(plain[i], nextW, tr) && !tr.isAbbrev;
            if (hasTr && tr.takesStressFromNext && i + 1 < words.size() && !HasMarks(words[i + 1])) {
                WordPron wp;
                wp.letters = tr.replacement.empty() ? plain[i] : tr.replacement;
                wp.stress = tr.stress;
                wp.fromLexicon = true;
                perWord[i] = {wp};
                forceStressedPrep[i] = true;
                forceEnclitic[i + 1] = true;
                ++i;
                continue;
            }
            if (hasTr && tr.isUnstressed && !Enclitics().count(plain[i])) {
                WordPron wp;
                wp.letters = tr.replacement.empty() ? plain[i] : tr.replacement;
                wp.stress = -1;
                wp.fromLexicon = true;
                perWord[i] = {wp};
                forceProclitic[i] = true;
                ++i;
                continue;
            }
            if (used == 1) {
                perWord[i] = {m[0]};
                if (hasTr && tr.secondary) perWord[i][0].secondary = true;
                ++i;
                continue;
            }
            if (hasTr && tr.stress >= 0) {
                WordPron wp;
                wp.letters = tr.replacement.empty() ? plain[i] : tr.replacement;
                wp.stress = tr.stress;
                wp.secondary = tr.secondary;
                wp.fromLexicon = true;
                perWord[i] = {wp};
                ++i;
                continue;
            }
            // hyphenated compounds
            const auto& w = plain[i];
            if (w.find(U'-') != std::u32string::npos) {
                std::vector<WordPron> parts;
                std::size_t s = 0;
                while (s <= w.size()) {
                    std::size_t e = w.find(U'-', s);
                    if (e == std::u32string::npos) e = w.size();
                    if (e > s) parts.push_back(m_lex.Pronounce(w.substr(s, e - s)));
                    s = e + 1;
                }
                perWord[i] = parts;
            } else {
                perWord[i] = {m_lex.PronounceInContext(plain, i)};
            }
            ++i;
        }

        // group into phonetic words
        std::vector<PhoneticWord> pws;
        std::vector<std::u32string> leadWords; // first raw word of each phonetic word (for syntagma split)
        std::vector<PhoneticWord> pending;     // proclitics
        std::u32string pendingLead;
        static const std::set<std::u32string> weakTail = {U"то", U"либо", U"нибудь", U"ка", U"таки", U"де"};
        int whFocus = -1;
        int liFocus = -1;
        int emphWord = -1;
        bool nextEmph = false;

        for (std::size_t i = 0; i < words.size(); ++i) {
            const auto& prons = perWord[i];
            const auto& pw0 = plain[i];
            const bool explicitStress = HasMarks(words[i]) || forceStressedPrep[i];
            if (EmphTriggers().count(pw0)) nextEmph = true;

            if (forceEnclitic[i] && !pws.empty()) {
                pws.back().parts.push_back(prons[0].letters);
                pws.back().stress.push_back(-1);
                continue;
            }
            if (!explicitStress && (Proclitics().count(pw0) || forceProclitic[i]) && i + 1 < words.size()) {
                if (pending.empty()) pendingLead = pw0;
                PhoneticWord c; c.parts = {prons[0].letters}; c.stress = {-1};
                pending.push_back(c);
                continue;
            }
            if (!explicitStress && Enclitics().count(pw0) && !pws.empty()) {
                pws.back().parts.push_back(prons[0].letters);
                pws.back().stress.push_back(-1);
                if ((pw0 == U"ли" || pw0 == U"ль") && liFocus < 0)
                    liFocus = static_cast<int>(pws.size()) - 1;
                continue;
            }
            PhoneticWord w;
            for (auto& p : pending) { w.parts.push_back(p.parts[0]); w.stress.push_back(-1); }
            const std::u32string lead = pending.empty() ? pw0 : pendingLead;
            pending.clear();
            pendingLead.clear();

            int main = -1;
            bool isSec = false;
            for (std::size_t k = 0; k < prons.size(); ++k) {
                w.parts.push_back(prons[k].letters);
                w.stress.push_back(prons[k].stress);
                const bool weak = k > 0 && weakTail.count(prons[k].letters);
                if (prons[k].stress >= 0 && !weak && (main < 0 || k == prons.size() - 1)) {
                    main = static_cast<int>(w.parts.size() - 1);
                    isSec = prons[k].secondary;
                }
            }
            if (prons.size() > 1 && prons[1].letters.size() && weakTail.count(prons[1].letters)) {
                main = static_cast<int>(w.parts.size() - prons.size());
                isSec = prons[0].secondary;
            }
            // Phrase-final unstressed single-syllable word (e.g. 'Вот это да!', 'Да.') gets primary stress
            if (main < 0 && !w.parts.empty()) {
                const auto& lastP = w.parts.back();
                for (std::size_t k = 0; k < lastP.size(); ++k) {
                    if (IsVowelLetter(lastP[k])) {
                        w.stress.back() = static_cast<int>(k);
                        main = static_cast<int>(w.parts.size()) - 1;
                        isSec = false;
                        break;
                    }
                }
            }
            w.mainPart = main;
            w.secondary = isSec;
            w.display = pw0;
            const int curIdx = static_cast<int>(pws.size());
            if (QuestionWords().count(pw0) && whFocus < 0 && pws.size() <= 1) whFocus = curIdx;
            if (nextEmph && !EmphTriggers().count(pw0) && main >= 0 && !isSec && emphWord < 0) {
                emphWord = curIdx;
                nextEmph = false;
            }
            pws.push_back(std::move(w));
            leadWords.push_back(lead);
        }
        for (auto& p : pending) {  // dangling proclitic: stress it
            PhoneticWord w = p;
            w.stress[0] = -1;
            for (std::size_t k = 0; k < w.parts[0].size(); ++k)
                if (IsVowelLetter(w.parts[0][k])) { w.stress[0] = static_cast<int>(k); break; }
            w.mainPart = 0;
            w.secondary = false;
            w.display = w.parts[0];
            pws.push_back(std::move(w));
            leadWords.push_back(p.parts[0]);
        }

        // Emit one sub-phrase helper (computes exact FUN_10215de0 IK 1..13, focusWord, emphWord, and final de-accented pronouns)
        auto emitSub = [&](std::size_t from, std::size_t to, BreakKind subKind, int forcedIk) {
            if (from >= to) return;
            std::vector<PhoneticWord> sub(pws.begin() + static_cast<long>(from), pws.begin() + static_cast<long>(to));
            PhraseSpec spec;
            spec.phones = m_phon.Phrase(sub, collapseRepeats);
            spec.end = subKind;
            spec.ikHint = forcedIk;

            const int nSub = static_cast<int>(sub.size());
            const int localWh = (whFocus >= static_cast<int>(from) && whFocus < static_cast<int>(to))
                                    ? (whFocus - static_cast<int>(from)) : -1;
            const int localLi = (liFocus >= static_cast<int>(from) && liFocus < static_cast<int>(to))
                                    ? (liFocus - static_cast<int>(from)) : -1;
            const int localEmph = (emphWord >= static_cast<int>(from) && emphWord < static_cast<int>(to))
                                      ? (emphWord - static_cast<int>(from)) : -1;
            spec.emphWord = localEmph;
            spec.interjectionEnd = (nSub >= 1 && Interjections().count(sub.back().display) > 0);

            if (subKind == BreakKind::Question) {
                if (localLi >= 0) {
                    spec.ikHint = 7; // physical.int IK[7]: Russian 'ли' question
                    spec.focusWord = localLi;
                } else if (localWh >= 0) {
                    spec.ikHint = 3; // physical.int IK[3]: wh-question
                    spec.focusWord = localWh;
                }
            } else if (subKind == BreakKind::Exclaim && forcedIk == 0) {
                if (localWh >= 0 || localEmph >= 0) spec.ikHint = 5; // physical.int IK[5]: wh-/emphatic '!'
            } else if ((subKind == BreakKind::Final || subKind == BreakKind::Semicolon) && forcedIk == 0) {
                if (localEmph >= 0) spec.ikHint = 2; // physical.int IK[2]: emphatic '.'/';'
                else spec.ikHint = 1;                // physical.int IK[1]: neutral '.'/';'
            } else if ((subKind == BreakKind::Colon || subKind == BreakKind::CloseParen) && forcedIk == 0) {
                spec.ikHint = 10; // exact FUN_10215de0: ':' and ')' -> IK[10] (gentle falling)
            } else if (subKind == BreakKind::Comma && forcedIk == 0) {
                spec.ikHint = nextBreakIsComma ? 11 : 12; // exact FUN_10215de0: enumeration ',' -> IK[11], single ',' -> IK[12]
            }

            // FUN_10216970 DAT_1075cf80: de-accent trailing personal pronoun ('Я ви́жу тебя', 'Дай мне́ его')
            if (spec.focusWord < 0 && nSub >= 2 && FinalDeaccented().count(sub.back().display)) {
                for (int k = nSub - 2; k >= 0; --k) {
                    if (sub[static_cast<std::size_t>(k)].mainPart >= 0 &&
                        !FinalDeaccented().count(sub[static_cast<std::size_t>(k)].display)) {
                        spec.focusWord = k;
                        break;
                    }
                }
            }

            if (trace) {
                *trace += "phrase:";
                for (auto& w : sub) {
                    *trace += " ";
                    for (std::size_t k = 0; k < w.parts.size(); ++k) {
                        std::u32string s = w.parts[k];
                        if (static_cast<int>(k) == w.mainPart && w.stress[k] >= 0)
                            s.insert(static_cast<std::size_t>(w.stress[k]) + 1, 1, w.secondary ? U'>' : U'\'');
                        *trace += EncodeUtf8(s) + (k + 1 < w.parts.size() ? "_" : "");
                    }
                }
                if (spec.ikHint > 0) *trace += " [IK" + std::to_string(spec.ikHint) + "]";
                *trace += "\n";
            }
            phrases.push_back(std::move(spec));
        };

        // Automatic syntagma break (IK[13]) on long comma-less clauses (>= 7 phonetic words)
        if (pws.size() >= 7 && kind != BreakKind::Smile && kind != BreakKind::SmileStrong &&
            kind != BreakKind::Sad && kind != BreakKind::SadStrong &&
            kind != BreakKind::Tilde && kind != BreakKind::TildeStrong) {
            const std::size_t mid = pws.size() / 2;
            std::size_t split = mid;
            int bestDist = 999;
            for (std::size_t k = 3; k + 2 < pws.size(); ++k) {
                if (SyntagmaBreakBefore().count(leadWords[k])) {
                    const int d = std::abs(static_cast<int>(k) - static_cast<int>(mid));
                    if (d < bestDist) { bestDist = d; split = k; }
                }
            }
            emitSub(0, split, BreakKind::Minor, 13);
            emitSub(split, pws.size(), kind, 0);
        } else {
            emitSub(0, pws.size(), kind, 0);
        }
        words.clear();
    };
    for (std::size_t ti = 0; ti < toks.size(); ++ti) {
        const auto& t = toks[ti];
        if (t.isBreak) {
            // Check if the next break token in the same sentence is also a Comma (enumeration -> IK[11])
            bool nextComma = false;
            if (t.kind == BreakKind::Comma) {
                for (std::size_t k = ti + 1; k < toks.size(); ++k) {
                    if (toks[k].isBreak) {
                        nextComma = (toks[k].kind == BreakKind::Comma);
                        break;
                    }
                }
            }
            flush(t.kind, nextComma);
        } else {
            words.push_back(t.word);
        }
    }
    flush(BreakKind::Final, false);
    if (!phrases.empty()) phrases.back().isLast = true;
    return phrases;
}

namespace {

// Inline SAPI4-style control tags (the ELAN/SAPI4 text dialect):
//   \Spd=N\  speed in SAPI4 units (84 = normal)   \Pit=N\  baseline pitch, Hz
//   \Vol=N\  volume 0..65535                       \Pau=N\  pause, ms
//   \Rst\    reset to the engine parameters        other \Xxx\ tags are skipped
// "\\" is a literal backslash.
struct TextSegment {
    std::string text;
    SynthParams prm;
    double pauseAfterMs = 0;
};

std::vector<TextSegment> SplitTags(const std::string& in, const SynthParams& base) {
    std::vector<TextSegment> segs(1);
    segs[0].prm = base;
    auto cur = [&]() -> TextSegment& { return segs.back(); };
    auto startNew = [&](const SynthParams& p) {
        if (!cur().text.empty() || cur().pauseAfterMs > 0) { segs.push_back(TextSegment{}); }
        cur().prm = p;
    };
    if (!base.inlineTags) { segs[0].text = in; return segs; }
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '\\') { cur().text.push_back(in[i]); continue; }
        if (i + 1 < in.size() && in[i + 1] == '\\') { cur().text.push_back('\\'); ++i; continue; }

        // Native ELAN brace tags recovered from ettsengines5.dll (0x10033200..0x10033554):
        //   \absspeed{N}  \abspitch{N}  \pause{N}  \absgain{N}  \pitch{N}  \speed{N}
        const std::size_t lb = in.find('{', i + 1);
        const std::size_t rb = (lb != std::string::npos) ? in.find('}', lb + 1) : std::string::npos;
        const std::size_t bs = in.find('\\', i + 1);
        if (lb != std::string::npos && rb != std::string::npos && lb - i <= 16 && rb - lb <= 16 &&
            (bs == std::string::npos || lb < bs)) {
            std::string name = in.substr(i + 1, lb - i - 1);
            std::string val = in.substr(lb + 1, rb - lb - 1);
            for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            char* endp = nullptr;
            const long n = !val.empty() ? std::strtol(val.c_str(), &endp, 10) : 0;
            const bool num = !val.empty() && endp && *endp == 0;
            i = rb;
            SynthParams p = cur().prm;
            if (name == "absspeed" && num) { p.rate = std::clamp(n, 20L, 1000L) / 100.0; startNew(p); }
            else if (name == "abspitch" && num) { p.pitch = std::clamp(n, 10L, 500L) / 100.0; startNew(p); }
            else if (name == "speed" && num) { p.rate = base.rate * std::clamp(100L + n, 20L, 500L) / 100.0; startNew(p); }
            else if (name == "pitch" && num) { p.pitch = base.pitch * std::clamp(100L + n, 20L, 500L) / 100.0; startNew(p); }
            else if (name == "absgain" && num) { p.volume = std::clamp(n, 0L, 65535L) / 32767.0; startNew(p); }
            else if (name == "pause" && num) { cur().pauseAfterMs += static_cast<double>(std::clamp(n, 0L, 30000L)); startNew(cur().prm); }
            continue;
        }

        const std::size_t e = bs;
        if (e == std::string::npos || e - i > 24) { cur().text.push_back(' '); continue; }
        std::string tag = in.substr(i + 1, e - i - 1);
        i = e;
        std::string name, val;
        const std::size_t eq = tag.find('=');
        name = tag.substr(0, eq);
        if (eq != std::string::npos) val = tag.substr(eq + 1);
        for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        long n = 0;
        bool num = false;
        if (!val.empty()) { char* endp = nullptr; n = std::strtol(val.c_str(), &endp, 10); num = endp && *endp == 0; }
        SynthParams p = cur().prm;
        if (name == "spd" && num) { p.SetSapi4Speed(static_cast<int>(std::clamp(n, -600L, 290L))); startNew(p); }
        else if (name == "pit" && num) { p.SetSapi4Pitch(static_cast<int>(std::clamp(n, 30L, 500L))); startNew(p); }
        else if (name == "vol" && num) { p.volume = std::clamp(n, 0L, 65535L) / 65535.0; startNew(p); }
        else if (name == "rst") { startNew(base); }
        else if (name == "pau" && num) { cur().pauseAfterMs += static_cast<double>(std::clamp(n, 0L, 30000L)); startNew(cur().prm); }
        else cur().text.push_back(' ');
    }
    return segs;
}

bool EndsWithPunct(const std::string& t) {
    for (std::size_t i = t.size(); i-- > 0;) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (std::strchr(".!?,;:)(~", c)) return true;
        return c == 0xA6 && i >= 2 && static_cast<unsigned char>(t[i - 2]) == 0xE2;  // …
    }
    return true;  // empty
}

bool HasSpeech(const std::string& t) {
    for (unsigned char c : t) if (std::isalnum(c) || c >= 0x80) return true;
    return false;
}

} // namespace

bool Engine::Synthesize(const std::string& utf8, std::vector<std::int16_t>& out, std::string* trace,
                        SynthStats* statsOut) const {
    return Synthesize(utf8, m_params, out, trace, statsOut);
}

bool Engine::Synthesize(const std::string& utf8, const SynthParams& params, std::vector<std::int16_t>& out,
                        std::string* trace, SynthStats* statsOut) const {
    out.clear();
    if (!m_synth) return false;
    std::vector<float> pcm;
    SynthStats stats;
    const double sr = static_cast<double>(m_db.SampleRate());
    const double srMs = sr / 1000.0;
    pcm.insert(pcm.end(), static_cast<std::size_t>(std::max(0.0, params.leadInMs) * srMs), 0.f);
    const auto segs = SplitTags(utf8, params);
    for (std::size_t si = 0; si < segs.size(); ++si) {
        const auto& sg = segs[si];
        const bool lastSeg = si + 1 == segs.size();
        if (HasSpeech(sg.text)) {
            auto phrases = Analyze(sg.text, trace, sg.prm.enableStretch);
            if (!phrases.empty() && !lastSeg) {
                auto& lp = phrases.back();
                lp.isLast = false;
                if (!EndsWithPunct(sg.text) && sg.pauseAfterMs <= 0) { lp.glue = true; lp.end = BreakKind::Minor; }
            }
            std::vector<float> part;
            for (const auto& p : phrases) m_synth->RenderPhrase(p, sg.prm, part, stats, trace);
            const float g = static_cast<float>(sg.prm.volume);
            for (auto& v : part) v *= g;
            pcm.insert(pcm.end(), part.begin(), part.end());
        }
        if (sg.pauseAfterMs > 0) pcm.insert(pcm.end(), static_cast<std::size_t>(sg.pauseAfterMs * srMs), 0.f);
    }
    // DC removal + soft limiter (exact 0.995 pole at 16 kHz, scaled cleanly for 44.1 kHz)
    const double dcPole = (m_db.SampleRate() == kSampleRate) ? 0.995 : std::pow(0.995, 16000.0 / sr);
    double prev = 0, prevOut = 0;
    out.resize(pcm.size());
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        const double x = pcm[i];
        const double y = x - prev + dcPole * prevOut;
        prev = x; prevOut = y;
        double v = y * 1.6;
        const double lim = 30000.0;
        if (std::abs(v) > lim * 0.8) v = (v > 0 ? 1 : -1) * (lim * 0.8 + (lim * 0.2) * std::tanh((std::abs(v) - lim * 0.8) / (lim * 0.2)));
        out[i] = static_cast<std::int16_t>(std::lround(std::clamp(v, -32767.0, 32767.0)));
    }
    if (statsOut) *statsOut = stats;
    return !out.empty();
}

} // namespace ntts

struct ntts_engine { ntts::Engine e; };

extern "C" {
ntts_engine* ntts_open(const char* bank, const char* exc, const char* abb, char* err, int errLen) {
    auto* h = new ntts_engine;
    std::string error;
    if (!h->e.Open(bank ? bank : "", exc ? exc : "", abb ? abb : "", error)) {
        if (err && errLen > 0) { std::strncpy(err, error.c_str(), static_cast<std::size_t>(errLen - 1)); err[errLen - 1] = 0; }
        delete h;
        return nullptr;
    }
    return h;
}
void ntts_close(ntts_engine* e) { delete e; }
void ntts_set_sapi4(ntts_engine* e, int speed, int pitchHz) {
    if (!e) return;
    e->e.Params().SetSapi4Speed(speed);
    e->e.Params().SetSapi4Pitch(pitchHz);
}
void ntts_set_sapi5(ntts_engine* e, int rate, int pitch, int volumePercent) {
    if (!e) return;
    e->e.Params().SetSapi5Rate(rate);
    e->e.Params().SetSapi5Pitch(pitch);
    e->e.Params().SetSapi5Volume(volumePercent);
}
void ntts_set_params(ntts_engine* e, double rate, double pitch, double intonation, double volume) {
    if (!e) return;
    auto& p = e->e.Params();
    p.rate = rate; p.pitch = pitch; p.intonation = intonation; p.volume = volume;
}
int ntts_synthesize(ntts_engine* e, const char* utf8, short** samples) {
    if (!e || !utf8 || !samples) return -1;
    std::vector<std::int16_t> pcm;
    if (!e->e.Synthesize(utf8, pcm)) return -1;
    *samples = new short[pcm.size()];
    std::memcpy(*samples, pcm.data(), pcm.size() * sizeof(short));
    return static_cast<int>(pcm.size());
}
void ntts_set_prosody(ntts_engine* e, double accent, double declination, double finalLow) {
    if (!e) return;
    auto& p = e->e.Params();
    p.accent = accent; p.declination = declination; p.finalLow = finalLow;
}
void ntts_free(short* s) { delete[] s; }
}
