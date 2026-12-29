#include "phonetizer.h"

#include "unit_db.h"
#include "utf8.h"

#include <algorithm>

namespace ntts {
namespace {

struct L {
    char32_t c;
    bool stressed = false;
    bool partStart = false;  // first letter of a clitic/hyphen component
    bool partEnd = false;    // last letter of a component
    int repeat = 1;          // >1 for expressive stretching ('привеееет', 'ссссс', 'ррррр')
};

bool IsPlosiveLetter(char32_t c) {
    return c == U'п' || c == U'б' || c == U'т' || c == U'д' || c == U'к' || c == U'г';
}

using Letters = std::vector<L>;

bool Match(const Letters& w, std::size_t i, const std::u32string& pat) {
    if (i + pat.size() > w.size()) return false;
    for (std::size_t k = 0; k < pat.size(); ++k) {
        if (w[i + k].c != pat[k]) return false;
        if (k > 0 && w[i + k].partStart) return false;  // do not match across components
    }
    return true;
}

// Replace pat at i by rep, keeping stress/part flags of the first/last letters.
void Replace(Letters& w, std::size_t i, std::size_t n, const std::u32string& rep) {
    const bool start = w[i].partStart;
    const bool end = w[i + n - 1].partEnd;
    int stressedAt = -1;
    int vowelOrd = 0;
    for (std::size_t k = 0; k < n; ++k) {
        if (w[i + k].stressed) { stressedAt = vowelOrd; break; }
        if (IsVowelLetter(w[i + k].c)) ++vowelOrd;
    }
    Letters r;
    for (std::size_t k = 0; k < rep.size(); ++k) r.push_back(L{rep[k]});
    if (r.empty()) { w.erase(w.begin() + static_cast<long>(i), w.begin() + static_cast<long>(i + n)); return; }
    r.front().partStart = start;
    r.back().partEnd = end;
    if (stressedAt >= 0) {
        // put stress on the vowel of the replacement (if any)
        int ord = 0;
        for (auto& x : r) if (IsVowelLetter(x.c)) { if (ord++ == stressedAt) { x.stressed = true; break; } }
    }
    w.erase(w.begin() + static_cast<long>(i), w.begin() + static_cast<long>(i + n));
    w.insert(w.begin() + static_cast<long>(i), r.begin(), r.end());
}

bool PartIs(const Letters& w, std::size_t i, std::size_t n) {
    return w[i].partStart && w[i + n - 1].partEnd;
}

void WholeWordRules(Letters& w) {
    struct R { const char32_t* from; const char32_t* to; };
    static const R rules[] = {
        {U"что", U"што"}, {U"чтобы", U"штобы"}, {U"ничто", U"ништо"}, {U"конечно", U"конешно"},
        {U"скучно", U"скушно"}, {U"нарочно", U"нарошно"}, {U"яичница", U"яишница"},
        {U"сегодня", U"севодня"}, {U"сегодняшний", U"севодняшний"}, {U"солнце", U"сонце"},
        {U"здравствуйте", U"здраствуйте"}, {U"здравствуй", U"здраствуй"}, {U"чувство", U"чуство"},
        {U"лестница", U"лесница"}, {U"счастье", U"щастье"}, {U"бог", U"бох"}};
    for (std::size_t i = 0; i < w.size(); ++i) {
        if (!w[i].partStart) continue;
        for (const auto& r : rules) {
            const std::u32string f(r.from);
            if (Match(w, i, f) && PartIs(w, i, f.size())) { Replace(w, i, f.size(), r.to); break; }
        }
    }
}

bool EndsPart(const Letters& w, std::size_t i, std::size_t n) { return w[i + n - 1].partEnd; }

void ClusterRules(Letters& w, bool collapseRepeats) {
    // genitive -ого/-его -> -ово/-ево (not in много, строго, дорого ...)
    static const std::u32string keep[] = {U"много", U"немного", U"строго", U"нестрого", U"дорого",
                                          U"недорого", U"убого", U"полого", U"отлого", U"разлого"};
    std::size_t start = 0;
    for (std::size_t i = 0; i < w.size(); ++i) {
        if (w[i].partStart) start = i;
        if (!w[i].partEnd || i < 2 || i - start < 2) continue;
        if ((w[i - 2].c == U'о' || w[i - 2].c == U'е') && w[i - 1].c == U'г' && w[i].c == U'о') {
            std::u32string word;
            for (std::size_t k = start; k <= i; ++k) word.push_back(w[k].c);
            if (word.size() < 3 || std::find(std::begin(keep), std::end(keep), word) != std::end(keep)) continue;
            w[i - 1].c = U'в';
        }
    }
    struct R { const char32_t* from; const char32_t* to; bool atEnd; };
    static const R rules[] = {
        {U"ться", U"ца", true}, {U"тся", U"ца", true},
        {U"стч", U"щ", false}, {U"сч", U"щ", false}, {U"зч", U"щ", false}, {U"жч", U"щ", false},
        {U"тч", U"ч", false}, {U"дч", U"ч", false},
        {U"вств", U"ств", false}, {U"стн", U"сн", false}, {U"здн", U"зн", false},
        {U"стл", U"сл", false}, {U"лнц", U"нц", false}, {U"рдц", U"рц", false},
        {U"рдч", U"рч", false}, {U"ндск", U"нск", false}, {U"нтск", U"нск", false},
        {U"стск", U"ск", false}, {U"тск", U"цк", false}, {U"дск", U"цк", false},
        {U"тств", U"цтв", false}, {U"дств", U"цтв", false},
        {U"сш", U"ш", false}, {U"зш", U"ш", false}, {U"сж", U"ж", false}, {U"зж", U"ж", false},
        {U"гк", U"хк", false}, {U"гч", U"хч", false}};
    for (std::size_t i = 0; i < w.size(); ++i) {
        for (const auto& r : rules) {
            const std::u32string f(r.from);
            if (!Match(w, i, f)) continue;
            if (r.atEnd && !EndsPart(w, i, f.size())) continue;
            Replace(w, i, f.size(), r.to);
            break;
        }
    }
    // geminates & expressive repeats:
    //  - repeated vowels ('ааааа', 'привеееет'): collapse into one stressed vowel with repeat count
    //  - 3+ repeated plosives ('пппппривет', 'кккккак', 'тттттак'): keep separate bursts for fun stutter!
    //  - 3+ repeated continuant consonants ('ссссс', 'шшшшш', 'ррррр', 'ммммм'): collapse with repeat count
    //  - standard orthographic double consonants: keep only right after stressed vowel & before vowel
    for (std::size_t i = 0; i + 1 < w.size();) {
        if (w[i].c != w[i + 1].c || w[i + 1].partStart || w[i].c == U'ь' || w[i].c == U'ъ') {
            ++i;
            continue;
        }
        std::size_t j = i + 1;
        while (j < w.size() && w[j].c == w[i].c && !w[j].partStart) ++j;
        const int run = static_cast<int>(j - i);

        if (IsVowelLetter(w[i].c)) {
            if (collapseRepeats && run >= 3) {
                const bool end = w[j - 1].partEnd;
                w[i].repeat = std::min(run, 16);
                w[i].stressed = true;
                w[i].partEnd = end;
                w.erase(w.begin() + static_cast<long>(i + 1), w.begin() + static_cast<long>(j));
                ++i;
            } else {
                // Keep 2-vowel sequences ('синее', 'зоопарк') or original-mode repeated vowels ('ааааа', 'привеееет')
                i = j;
            }
            continue;
        }
        if (collapseRepeats && IsPlosiveLetter(w[i].c) && run >= 3) {
            // Mark repeated plosive bursts ('пппппривет', 'кккккак', 'бббббум') with repeat=-1 sentinel
            // so Phrase() inserts crisp burst releases (#) between consecutive stops!
            for (std::size_t k = i; k < j; ++k) w[k].repeat = -1;
            i = j;
            continue;
        }
        if (collapseRepeats && !IsPlosiveLetter(w[i].c) && run >= 3) {
            const bool end = w[j - 1].partEnd;
            w[i].repeat = std::min(run, 16);
            w[i].partEnd = end;
            w.erase(w.begin() + static_cast<long>(i + 1), w.begin() + static_cast<long>(j));
            ++i;
            continue;
        }
        if (!collapseRepeats && run >= 3) {
            // Original mtsyc32.dll mode: keep consecutive repeated consonants intact (e.g. 'ссссс' -> s s s s s)
            i = j;
            continue;
        }
        // Standard 2-letter geminate ('группа', 'шоссе', 'кораллы')
        const bool afterStress = i > 0 && w[i - 1].stressed;
        const bool beforeVowel = i + 2 < w.size() && IsVowelLetter(w[i + 2].c);
        if (afterStress && beforeVowel) {
            i = j;
            continue;
        }
        const bool end = w[i + 1].partEnd;
        w.erase(w.begin() + static_cast<long>(i));
        if (end) w[i].partEnd = true;
        ++i;
    }
}

int ConsonantPhone(char32_t c) {
    switch (c) {
        case U'п': return PhoneByLabel("p "); case U'б': return PhoneByLabel("b ");
        case U'м': return PhoneByLabel("m "); case U'ф': return PhoneByLabel("f ");
        case U'в': return PhoneByLabel("v "); case U'т': return PhoneByLabel("t ");
        case U'д': return PhoneByLabel("d "); case U'н': return PhoneByLabel("n ");
        case U'с': return PhoneByLabel("s "); case U'з': return PhoneByLabel("z ");
        case U'ш': return PhoneByLabel("sh"); case U'ж': return PhoneByLabel("zh");
        case U'ц': return PhoneByLabel("c "); case U'щ': return PhoneByLabel("sc");
        case U'ч': return PhoneByLabel("ch"); case U'л': return PhoneByLabel("l ");
        case U'р': return PhoneByLabel("r "); case U'й': return PhoneByLabel("j ");
        case U'к': return PhoneByLabel("k "); case U'г': return PhoneByLabel("g ");
        case U'х': return PhoneByLabel("x ");
        default: return -1;
    }
}

bool AlwaysHard(char32_t c) { return c == U'ж' || c == U'ш' || c == U'ц'; }
bool AlwaysSoft(char32_t c) { return c == U'ч' || c == U'щ' || c == U'й'; }
bool SofteningVowel(char32_t c) { return c == U'е' || c == U'ё' || c == U'и' || c == U'ю' || c == U'я'; }
bool IotatedVowel(char32_t c) { return c == U'е' || c == U'ё' || c == U'ю' || c == U'я'; }

enum class VPos { Stressed, Pre1, PreFar, Post };

int P(const char* l) { return PhoneByLabel(l); }

int VowelPhone(char32_t c, VPos pos, bool soft, bool hardSibilant, bool initial, bool partFinal, bool afterJot) {
    const bool st = pos == VPos::Stressed;
    if (soft) {
        switch (c) {
            case U'а': case U'я':
                if (st) return P("A0");
                if (pos == VPos::Pre1 || pos == VPos::PreFar) return P("i1");
                // Word-final post-tonic 'я' ('хорошая', 'какая', 'чудесная', 'время'): open 'A1';
                // word-internal post-tonic 'я' ('тысячи', 'месяцы'): standard reduced 'i4'.
                return partFinal ? P("A1") : P("i4");
            case U'е': case U'э':
                if (st) return P("E0");
                if (pos == VPos::Pre1 || pos == VPos::PreFar) return P("i1");
                // Post-tonic final '-ое'/'-ее' ('большое', 'синее'): after j, open 'A1' sounds like natural Russian [-jə]
                // rather than narrow 'j E4' ("большои" / "синии")!
                if (partFinal && afterJot) return P("A1");
                return partFinal ? P("E4") : P("i4");
            case U'о': case U'ё':
                if (st) return P("O0");
                return (pos == VPos::Pre1 || pos == VPos::PreFar) ? P("i1") : P("i4");
            case U'у': case U'ю':
                return st ? P("U0") : P("U4");
            case U'и': case U'ы':
                // FUN_10213150 L466717 DAT_1075ced0 ('УЫИЕО'): all pre-tonic/initial 'и' use 'i1', post-tonic 'i4'
                return st ? P("i0") : (pos == VPos::Pre1 || pos == VPos::PreFar || initial) ? P("i1") : P("i4");
            default: return -1;
        }
    }
    switch (c) {
        case U'а': case U'о': case U'я': case U'ё':
            if (st) return (c == U'о' || c == U'ё') ? P("o0") : P("a0");
            if (pos == VPos::Pre1 || initial) return P("a1");
            if (pos == VPos::PreFar) return P("a3");
            return P("a5");
        case U'у': case U'ю':
            if (st) return P("u0");
            // FUN_10213150 L466717 DAT_1075ced0: all pre-tonic/initial 'у' use 'u1', post-tonic 'u4'
            return (pos == VPos::Pre1 || pos == VPos::PreFar || initial) ? P("u1") : P("u4");
        case U'ы': case U'и':
            if (st) return P("y0");
            // FUN_10213150 L466717 DAT_1075ced0: all pre-tonic/initial 'ы' use 'y1', post-tonic 'y4'
            return (pos == VPos::Pre1 || pos == VPos::PreFar || initial) ? P("y1") : P("y4");
        case U'э': case U'е':
            if (st) return P("e0");
            if (hardSibilant) return (pos == VPos::Pre1 || pos == VPos::PreFar) ? P("y1") : P("y4");
            return P("e4");
        default: return -1;
    }
}

} // namespace

void Phonetizer::Word(const PhoneticWord& pw, int index, bool collapseRepeats, std::vector<PhoneInfo>& out) const {
    Letters w;
    for (std::size_t p = 0; p < pw.parts.size(); ++p) {
        const auto& part = pw.parts[p];
        std::size_t compFirst = w.size();
        for (std::size_t k = 0; k < part.size(); ++k) {
            if (part[k] == U'-') {
                if (w.size() > compFirst) { w[compFirst].partStart = true; w.back().partEnd = true; }
                compFirst = w.size();
                continue;
            }
            L l{part[k]};
            l.stressed = static_cast<int>(p) == pw.mainPart && static_cast<int>(k) == pw.stress[p];
            w.push_back(l);
        }
        if (w.size() > compFirst) { w[compFirst].partStart = true; w.back().partEnd = true; }
    }
    if (w.empty()) return;
    WholeWordRules(w);
    ClusterRules(w, collapseRepeats);

    // vowel ordinals relative to stress
    std::vector<int> vowelIdx;
    int stressedOrdinal = -1;
    for (std::size_t i = 0; i < w.size(); ++i) {
        if (IsVowelLetter(w[i].c)) {
            if (w[i].stressed) stressedOrdinal = static_cast<int>(vowelIdx.size());
            vowelIdx.push_back(static_cast<int>(i));
        }
    }

    const std::size_t outStart = out.size();
    int ordinal = 0;
    for (std::size_t i = 0; i < w.size(); ++i) {
        const char32_t c = w[i].c;
        const int prevPh = out.size() > outStart ? out.back().ph : -1;
        if (IsVowelLetter(c)) {
            const int ord = ordinal++;
            VPos pos;
            if (stressedOrdinal < 0) pos = VPos::PreFar;
            else if (ord == stressedOrdinal) pos = VPos::Stressed;
            else if (ord == stressedOrdinal - 1) pos = VPos::Pre1;
            else if (ord < stressedOrdinal) pos = VPos::PreFar;
            else pos = VPos::Post;
            if (stressedOrdinal < 0) pos = (ord == 0 ? VPos::Pre1 : VPos::PreFar);

            const bool afterVowelOrStart = prevPh < 0 || IsVowelPhone(prevPh) || w[i].partStart;
            const bool afterSign = i > 0 && (w[i - 1].c == U'ь' || w[i - 1].c == U'ъ');
            bool soft = false;
            bool afterJot = false;
            if (IotatedVowel(c) && (afterVowelOrStart || afterSign)) {
                out.push_back(PhoneInfo{P("j "), index});
                soft = true;
                afterJot = true;
            } else if (c == U'и' && afterSign) {
                out.push_back(PhoneInfo{P("j "), index});
                soft = true;
                afterJot = true;
            } else if (prevPh >= 0 && !IsVowelPhone(prevPh)) {
                soft = IsSoftPhone(out.back().ph);
                afterJot = (out.back().ph == P("j "));
            }
            const char32_t prevLetter = i > 0 ? w[i - 1].c : 0;
            const bool hardSib = i > 0 && AlwaysHard(prevLetter) && !w[i].partStart;
            if (hardSib) soft = false;
            char32_t vc = c;
            // и after a hard consonant across a clitic boundary -> ы (в игре)
            if (c == U'и' && w[i].partStart && prevPh >= 0 && !IsVowelPhone(prevPh) && !IsSoftPhone(prevPh)) vc = U'ы';
            if (c == U'и' && hardSib) vc = U'ы';
            if (vc == U'и' && !hardSib) soft = true;  // plain и is always the front vowel
            const bool initial = (ord == 0 && (prevPh < 0)) ;
            const bool partFinal = w[i].partEnd;
            int ph = VowelPhone(vc, pos, soft, hardSib, initial, partFinal, afterJot);
            if (ph < 0) continue;
            PhoneInfo pi{ph, index};
            pi.stressed = (pos == VPos::Stressed) && !pw.secondary;
            pi.secondary = (pos == VPos::Stressed) && pw.secondary;
            pi.repeat = w[i].repeat;
            out.push_back(pi);
            continue;
        }
        if (c == U'ь' || c == U'ъ') {
            if (c == U'ь' && out.size() > outStart) {
                auto& last = out.back();
                last.ph = SoftPhone(last.ph);
            }
            continue;
        }
        int ph = ConsonantPhone(c);
        if (ph < 0) continue;
        // palatalisation by the following vowel / soft sign within the component
        if (!AlwaysHard(c) && !AlwaysSoft(c) && i + 1 < w.size() && !w[i + 1].partStart) {
            const char32_t n = w[i + 1].c;
            if (SofteningVowel(n) || n == U'ь') ph = SoftPhone(ph);
        }
        PhoneInfo cpi{ph, index};
        cpi.repeat = w[i].repeat;
        out.push_back(cpi);
    }
    if (out.size() > outStart) out.back().wordFinal = true;

    // assimilative softness: н before ч/щ, с/з/н before soft т/д/н
    for (std::size_t i = outStart; i + 1 < out.size(); ++i) {
        const int a = out[i].ph, b = out[i + 1].ph;
        const char* la = PhoneLabels()[static_cast<std::size_t>(a)];
        const char* lb = PhoneLabels()[static_cast<std::size_t>(b)];
        if (la[0] == 'n' && la[1] == ' ' && (b == P("ch") || b == P("sc"))) out[i].ph = P("n'");
        if ((la[0] == 's' || la[0] == 'z' || la[0] == 'n') && la[1] == ' ' &&
            (lb[0] == 't' || lb[0] == 'd' || lb[0] == 'n') && lb[1] == '\'') out[i].ph = SoftPhone(a);
    }
    // word-final devoicing
    if (out.size() > outStart) {
        auto& last = out.back();
        if (IsVoicedObstruent(last.ph)) last.ph = DevoicedPhone(last.ph);
    }
}

std::vector<PhoneInfo> Phonetizer::Phrase(const std::vector<PhoneticWord>& words, bool collapseRepeats) const {
    std::vector<PhoneInfo> out;
    out.push_back(PhoneInfo{0, -1});
    for (std::size_t i = 0; i < words.size(); ++i) Word(words[i], static_cast<int>(i), collapseRepeats, out);
    out.push_back(PhoneInfo{0, -1});

    // Insert crisp burst-release pauses (#) between 3+ repeated plosives ('пппппривет', 'кккккак', 'дддддела')
    // BEFORE voicing assimilation so stops before # devoice cleanly and have valid (C -> #) release units!
    for (std::size_t i = 1; i + 1 < out.size(); ++i) {
        if (out[i].repeat < 0 && out[i + 1].repeat < 0 && HardPhone(out[i].ph) == HardPhone(out[i + 1].ph)) {
            out[i].repeat = 1;
            out.insert(out.begin() + static_cast<long>(i + 1), PhoneInfo{0, -2, false, false, false, 1});
            ++i;
        } else if (out[i].repeat < 0) {
            out[i].repeat = 1;
        }
    }
    for (auto& pi : out) if (pi.repeat < 0) pi.repeat = 1;

    // regressive voicing assimilation, right to left (also devoice obstruents right before pause #)
    for (std::size_t i = out.size() - 1; i-- > 1;) {
        const int next = out[i + 1].ph;
        int& cur = out[i].ph;
        if (next == 0 || IsVoicelessObstruent(next)) {
            if (IsVoicedObstruent(cur)) cur = DevoicedPhone(cur);
        } else if (IsVoicedObstruent(next) && next != P("v ") && next != P("v'")) {
            if (IsVoicelessObstruent(cur)) cur = VoicedPhone(cur);
        }
    }
    // post-tonic hard schwa before a pause or a vowel uses the final variant;
    // soft post-tonic A1 has no A1-># release unit, so map phrase-final A1 to unstressed A0 (open soft [a])!
    for (std::size_t i = 1; i + 1 < out.size(); ++i) {
        if (out[i].ph == P("a5") && (out[i + 1].ph == 0 || IsVowelPhone(out[i + 1].ph))) out[i].ph = P("a4");
        if (out[i].ph == P("A1") && out[i + 1].ph == 0) out[i].ph = P("A0");
    }
    return out;
}

std::string Phonetizer::Labels(const std::vector<PhoneInfo>& phones) {
    std::string s;
    for (const auto& p : phones) {
        std::string l = PhoneLabels()[static_cast<std::size_t>(p.ph)];
        if (l[1] == ' ') l.pop_back();
        s += l;
        if (p.stressed) s += "*";
        else if (p.secondary) s += ">";
        s += ' ';
    }
    return s;
}

} // namespace ntts
