#include "normalizer.h"

#include "utf8.h"

#include <algorithm>
#include <fstream>

namespace ntts {
namespace {

const char32_t* kUnitsM[] = {U"ноль", U"один", U"два", U"три", U"четыре", U"пять", U"шесть",
                             U"семь", U"восемь", U"девять"};
const char32_t* kTeens[] = {U"десять", U"одиннадцать", U"двенадцать", U"тринадцать", U"четырнадцать",
                            U"пятнадцать", U"шестнадцать", U"семнадцать", U"восемнадцать", U"девятнадцать"};
const char32_t* kTens[] = {U"", U"", U"двадцать", U"тридцать", U"сорок", U"пятьдесят", U"шестьдесят",
                           U"семьдесят", U"восемьдесят", U"девяносто"};
const char32_t* kHundreds[] = {U"", U"сто", U"двести", U"триста", U"четыреста", U"пятьсот", U"шестьсот",
                               U"семьсот", U"восемьсот", U"девятьсот"};

const char32_t* kOrdUnits[] = {U"", U"первый", U"второй", U"третий", U"четвёртый", U"пятый", U"шестой",
                               U"седьмой", U"восьмой", U"девятый"};
const char32_t* kOrdTeens[] = {U"десятый", U"одиннадцатый", U"двенадцатый", U"тринадцатый", U"четырнадцатый",
                               U"пятнадцатый", U"шестнадцатый", U"семнадцатый", U"восемнадцатый", U"девятнадцатый"};
const char32_t* kOrdTens[] = {U"", U"", U"двадцатый", U"тридцатый", U"сороковой", U"пятидесятый",
                              U"шестидесятый", U"семидесятый", U"восьмидесятый", U"девяностый"};
const char32_t* kOrdHundreds[] = {U"", U"сотый", U"двухсотый", U"трёхсотый", U"четырёхсотый", U"пятисотый",
                                  U"шестисотый", U"семисотый", U"восьмисотый", U"девятисотый"};
const char32_t* kGenPrefix[] = {U"", U"", U"двух", U"трёх", U"четырёх", U"пяти", U"шести", U"семи",
                                U"восьми", U"девяти"};

int PluralForm(long long n) {
    n = n < 0 ? -n : n;
    const long long a = n % 100, b = n % 10;
    if (a >= 11 && a <= 14) return 2;
    if (b == 1) return 0;
    if (b >= 2 && b <= 4) return 1;
    return 2;
}

void Append(std::u32string& out, const std::u32string& w) {
    if (w.empty()) return;
    if (!out.empty()) out.push_back(U' ');
    out += w;
}

std::u32string Triple(int n, int gender) {
    std::u32string r;
    Append(r, kHundreds[n / 100]);
    const int t = n % 100;
    if (t >= 10 && t < 20) { Append(r, kTeens[t - 10]); return r; }
    Append(r, kTens[t / 10]);
    const int u = t % 10;
    if (u == 0) return r;
    if (u == 1) Append(r, gender == 1 ? U"одна" : gender == 2 ? U"одно" : U"один");
    else if (u == 2) Append(r, gender == 1 ? U"две" : U"два");
    else Append(r, kUnitsM[u]);
    return r;
}

const char32_t* LetterNameCyr(char32_t c) {
    switch (Lower(c)) {
        case U'а': return U"а"; case U'б': return U"бэ"; case U'в': return U"вэ"; case U'г': return U"гэ";
        case U'д': return U"дэ"; case U'е': return U"е"; case U'ё': return U"ё"; case U'ж': return U"жэ";
        case U'з': return U"зэ"; case U'и': return U"и"; case U'й': return U"й"; case U'к': return U"ка";
        case U'л': return U"эль"; case U'м': return U"эм"; case U'н': return U"эн"; case U'о': return U"о";
        case U'п': return U"пэ"; case U'р': return U"эр"; case U'с': return U"эс"; case U'т': return U"тэ";
        case U'у': return U"у"; case U'ф': return U"эф"; case U'х': return U"ха"; case U'ц': return U"цэ";
        case U'ч': return U"чэ"; case U'ш': return U"ша"; case U'щ': return U"ща"; case U'ъ': return U"";
        case U'ы': return U"ы"; case U'ь': return U""; case U'э': return U"э"; case U'ю': return U"ю";
        case U'я': return U"я"; default: return U"";
    }
}

const char32_t* LetterNameLat(char32_t c) {
    switch (Lower(c)) {
        case U'a': return U"эй"; case U'b': return U"би"; case U'c': return U"си"; case U'd': return U"ди";
        case U'e': return U"и"; case U'f': return U"эф"; case U'g': return U"джи"; case U'h': return U"эйч";
        case U'i': return U"ай"; case U'j': return U"джей"; case U'k': return U"кей"; case U'l': return U"эль";
        case U'm': return U"эм"; case U'n': return U"эн"; case U'o': return U"оу"; case U'p': return U"пи";
        case U'q': return U"кью"; case U'r': return U"ар"; case U's': return U"эс"; case U't': return U"ти";
        case U'u': return U"ю"; case U'v': return U"ви"; case U'w': return U"дабл-ю"; case U'x': return U"экс";
        case U'y': return U"уай"; case U'z': return U"зед"; default: return U"";
    }
}

// Spell an acronym as ONE smooth phonetic word stressed only on its last letter name ('эс-эс-эс-э+р', 'эф-эс-бэ+').
std::u32string Spell(const std::u32string& w, bool latin) {
    std::u32string r;
    for (char32_t c : w) {
        const std::u32string name = latin ? LetterNameLat(c) : LetterNameCyr(c);
        if (name.empty()) continue;
        if (!r.empty()) r.push_back(U'-');
        r += name;
    }
    // stress the last vowel of the last letter name
    for (std::size_t i = r.size(); i-- > 0;)
        if (IsVowelLetter(r[i])) { r.insert(i, 1, U'+'); break; }
    return r;
}

// Rough English-to-Russian transliteration for Latin words.
std::u32string Transliterate(const std::u32string& in) {
    const std::u32string w = LowerStr(in);
    std::u32string r;
    auto isV = [](char32_t c) { return c == U'a' || c == U'e' || c == U'i' || c == U'o' || c == U'u' || c == U'y'; };
    for (std::size_t i = 0; i < w.size(); ++i) {
        const char32_t c = w[i];
        const char32_t n = i + 1 < w.size() ? w[i + 1] : 0;
        auto two = [&](const char32_t* s) { return c == s[0] && n == s[1]; };
        if (two(U"sh")) { r += U"ш"; ++i; continue; }
        if (two(U"ch")) { r += U"ч"; ++i; continue; }
        if (two(U"th")) { r += U"т"; ++i; continue; }
        if (two(U"ph")) { r += U"ф"; ++i; continue; }
        if (two(U"oo")) { r += U"у"; ++i; continue; }
        if (two(U"ee")) { r += U"и"; ++i; continue; }
        if (two(U"ck")) { r += U"к"; ++i; continue; }
        if (two(U"qu")) { r += U"кв"; ++i; continue; }
        if (two(U"ou")) { r += U"ау"; ++i; continue; }
        if (two(U"ai") || two(U"ay")) { r += U"эй"; ++i; continue; }
        switch (c) {
            case U'a': r += U"а"; break; case U'b': r += U"б"; break;
            case U'c': r += (n == U'e' || n == U'i' || n == U'y') ? U"с" : U"к"; break;
            case U'd': r += U"д"; break;
            case U'e': if (!(i + 1 == w.size() && i > 1)) r += (i == 0 ? U"э" : U"е"); break;
            case U'f': r += U"ф"; break;
            case U'g': r += (n == U'e' || n == U'i') ? U"дж" : U"г"; break;
            case U'h': if (i == 0 || isV(n)) r += U"х"; break;
            case U'i': r += U"и"; break; case U'j': r += U"дж"; break; case U'k': r += U"к"; break;
            case U'l': r += U"л"; break; case U'm': r += U"м"; break; case U'n': r += U"н"; break;
            case U'o': r += U"о"; break; case U'p': r += U"п"; break; case U'q': r += U"к"; break;
            case U'r': r += U"р"; break; case U's': r += U"с"; break; case U't': r += U"т"; break;
            case U'u': r += U"а"; break; case U'v': r += U"в"; break; case U'w': r += U"в"; break;
            case U'x': r += U"кс"; break;
            case U'y': r += (i == 0 && isV(n)) ? U"й" : U"и"; break;
            case U'z': r += U"з"; break; default: break;
        }
    }
    return r;
}

bool IsAllUpper(const std::u32string& w) {
    int letters = 0;
    for (char32_t c : w) {
        if (IsCyrLower(c) || IsLatLower(c)) return false;
        if (IsLetter(c)) ++letters;
    }
    return letters > 0;
}

bool LooksSpelled(const std::u32string& w) {
    if (w.size() < 2 || w.size() > 5) return false;
    // Never spell expressive repeated-letter runs ('ССССС', 'РРРРР', 'ссссс', 'ппппп')!
    bool allSame = true;
    const char32_t firstL = Lower(w[0]);
    for (std::size_t i = 1; i < w.size(); ++i) {
        if (Lower(w[i]) != firstL) { allSame = false; break; }
    }
    if (allSame && w.size() >= 3) return false;

    int v = 0;
    for (char32_t c : w) v += IsVowelLetter(c) ? 1 : 0;
    if (IsAllUpper(w)) {
        // Real uppercase acronyms: СССР, ФСБ, МВД, МЧС, РФ, КПСС, НЛО, ДТП, ТНТ, СТС
        return v == 0 || (w.size() <= 3 && v == 1 && !IsVowelLetter(w[1]));
    }
    // Also spell lowercase vowelless acronyms with distinct consonants ('ссср', 'фсб', 'мвд', 'мчс', 'рф', 'дтп', 'спб'),
    // excluding expressive interjections with 3+ repeated letters ('хммм', 'бррр', 'тссс', 'пффф') and unit abbreviations.
    if (v == 0 && !allSame) {
        const std::u32string lw = LowerStr(w);
        if (lw == U"ссср") return true;
        for (std::size_t i = 0; i + 2 < lw.size(); ++i)
            if (lw[i] == lw[i + 1] && lw[i] == lw[i + 2]) return false;
        static const std::u32string skip[] = {
            U"ль", U"мм", U"см", U"км", U"кг", U"мг", U"гб", U"мб", U"кб", U"тб",
            U"вт", U"квт", U"гц", U"мгц", U"ггц", U"др", U"пр", U"ст", U"стр",
            U"гр", U"гл", U"тыс", U"млн", U"млрд", U"руб", U"ул", U"обл", U"тов"
        };
        if (std::find(std::begin(skip), std::end(skip), lw) == std::end(skip)) return true;
    }
    return false;
}

} // namespace

std::u32string Normalizer::Cardinal(long long n, int gender) {
    if (n == 0) return U"ноль";
    std::u32string r;
    if (n < 0) { r = U"минус"; n = -n; }
    struct Scale { long long v; int gender; const char32_t* f[3]; };
    const Scale scales[] = {
        {1000000000000LL, 0, {U"триллион", U"триллиона", U"триллионов"}},
        {1000000000LL, 0, {U"миллиард", U"миллиарда", U"миллиардов"}},
        {1000000LL, 0, {U"миллион", U"миллиона", U"миллионов"}},
        {1000LL, 1, {U"тысяча", U"тысячи", U"тысяч"}}};
    for (const auto& s : scales) {
        const long long k = n / s.v;
        if (k > 0 && k < 1000) {
            Append(r, Triple(static_cast<int>(k), s.gender));
            Append(r, s.f[PluralForm(k)]);
            n %= s.v;
        } else if (k >= 1000) {
            Append(r, Cardinal(k, s.gender));
            Append(r, s.f[PluralForm(k)]);
            n %= s.v;
        }
    }
    if (n > 0) Append(r, Triple(static_cast<int>(n), gender));
    return r;
}

std::u32string Normalizer::TripleCase(int n, MorphCase cas, MorphGender gender, bool animate) const {
    if (n <= 0 || n >= 1000) return U"";
    const int gInt = (gender == MorphGender::Fem) ? 1 : (gender == MorphGender::Neut) ? 2 : 0;
    if (!m_morph || !m_morph->Loaded() || cas == MorphCase::Unknown) return Triple(n, gInt);
    if (cas == MorphCase::Nom) return Triple(n, gInt);

    // Map MorphCase -> rusvox digit1..4.ini case slot (verified against nicolai16.dat SLOT0+0x2dccc..0x50688)
    auto pluralSlot = [](MorphCase c) -> int {
        switch (c) {
            case MorphCase::Gen:  return 12;
            case MorphCase::Dat:  return 11;
            case MorphCase::Ins:  return 13;
            case MorphCase::Prep: return 14;
            default:              return 0;
        }
    };
    const int gSlot = (gender == MorphGender::Fem) ? 2 : (gender == MorphGender::Neut) ? 3 : (animate ? 1 : 0);

    std::u32string r;
    const int h = n / 100;
    const int rem = n % 100;
    if (h > 0) {
        const int hs = (cas == MorphCase::Acc) ? 0 : pluralSlot(cas);
        const auto w = m_morph->DigitHundred(h, hs);
        Append(r, w.empty() ? std::u32string(kHundreds[h]) : w);
    }
    if (rem >= 10 && rem < 20) {
        const int ts = (cas == MorphCase::Acc) ? 0 : pluralSlot(cas);
        const auto w = m_morph->DigitTeen(rem, ts);
        Append(r, w.empty() ? std::u32string(kTeens[rem - 10]) : w);
        return r;
    }
    const int t = rem / 10;
    const int u = rem % 10;
    if (t >= 2) {
        const int ts = (cas == MorphCase::Acc) ? 0 : pluralSlot(cas);
        const auto w = m_morph->DigitTen(t, ts);
        Append(r, w.empty() ? std::u32string(kTens[t]) : w);
    }
    if (u > 0) {
        if (u == 1) {
            std::u32string w;
            switch (cas) {
                case MorphCase::Gen:  w = m_morph->DigitUnit(1, 2, gSlot); break;
                case MorphCase::Dat:  w = m_morph->DigitUnit(1, 4, gSlot); break;
                case MorphCase::Acc:
                    if (gender == MorphGender::Fem) w = U"одну<";
                    else if (gender == MorphGender::Masc && animate) w = m_morph->DigitUnit(1, 2, 1);
                    else w = m_morph->DigitUnit(1, 1, gSlot);
                    break;
                case MorphCase::Ins:  w = m_morph->DigitUnit(1, 6, gSlot); break;
                case MorphCase::Prep: w = (gender == MorphGender::Fem) ? U"одно<й" : U"одно<м"; break;
                default:              w = m_morph->DigitUnit(1, 1, gSlot); break;
            }
            Append(r, w.empty() ? Triple(1, gInt) : w);
        } else if (u >= 2 && u <= 4) {
            int us = (u == 2) ? 2 : 1;
            switch (cas) {
                case MorphCase::Gen:  us = 10; break;
                case MorphCase::Dat:  us = 11; break;
                case MorphCase::Acc:  us = animate ? 10 : ((u == 2) ? 2 : 1); break;
                case MorphCase::Ins:  us = 13; break;
                case MorphCase::Prep: us = 14; break;
                default: break;
            }
            const auto w = m_morph->DigitUnit(u, us, gSlot);
            Append(r, w.empty() ? Triple(u, gInt) : w);
        } else {
            const int us = (cas == MorphCase::Acc) ? 0 : pluralSlot(cas);
            const auto w = m_morph->DigitUnit(u, us, gSlot);
            Append(r, w.empty() ? std::u32string(kUnitsM[u]) : w);
        }
    }
    return r;
}

std::u32string Normalizer::CardinalCase(long long n, MorphCase cas, MorphGender gender, bool animate) const {
    const int gInt = (gender == MorphGender::Fem) ? 1 : (gender == MorphGender::Neut) ? 2 : 0;
    if (cas == MorphCase::Unknown || cas == MorphCase::Nom) return Cardinal(n, gInt);
    if (n == 0) {
        switch (cas) {
            case MorphCase::Gen:  return U"ноля<";
            case MorphCase::Dat:  return U"нолю<";
            case MorphCase::Ins:  return U"нолё<м";
            case MorphCase::Prep: return U"ноле<";
            default:              return U"но<ль";
        }
    }
    std::u32string r;
    if (n < 0) { r = U"ми<нус"; n = -n; }

    // Scale words inflected across all 6 cases (sg for ending in 1 != 11, pl for all others)
    auto scaleWord = [](int si, long long k, MorphCase c) -> const char32_t* {
        const bool sg1 = (k % 10 == 1 && k % 100 != 11);
        const int pf = PluralForm(k);
        // 0=trillion, 1=billion, 2=million, 3=thousand
        static const char32_t* nom[4][3] = {
            {U"триллион", U"триллиона", U"триллионов"},
            {U"миллиард", U"миллиарда", U"миллиардов"},
            {U"миллион",  U"миллиона",  U"миллионов"},
            {U"тысяча",   U"тысячи",    U"тысяч"}};
        static const char32_t* gen[4][2] = {
            {U"триллиона", U"триллионов"}, {U"миллиарда", U"миллиардов"},
            {U"миллиона",  U"миллионов"},  {U"тысячи",    U"тысяч"}};
        static const char32_t* dat[4][2] = {
            {U"триллиону", U"триллионам"}, {U"миллиарду", U"миллиардам"},
            {U"миллиону",  U"миллионам"},  {U"тысяче",    U"тысячам"}};
        static const char32_t* ins[4][2] = {
            {U"триллионом", U"триллионами"}, {U"миллиардом", U"миллиардами"},
            {U"миллионом",  U"миллионами"},  {U"тысячей",    U"тысячами"}};
        static const char32_t* prep[4][2] = {
            {U"триллионе", U"триллионах"}, {U"миллиарде", U"миллиардах"},
            {U"миллионе",  U"миллионах"},  {U"тысяче",    U"тысячах"}};
        switch (c) {
            case MorphCase::Gen:  return gen[si][sg1 ? 0 : 1];
            case MorphCase::Dat:  return dat[si][sg1 ? 0 : 1];
            case MorphCase::Ins:  return ins[si][sg1 ? 0 : 1];
            case MorphCase::Prep: return prep[si][sg1 ? 0 : 1];
            case MorphCase::Acc:  return (si == 3 && sg1) ? U"тысячу" : nom[si][pf];
            default:              return nom[si][pf];
        }
    };
    const long long divs[4] = {1000000000000LL, 1000000000LL, 1000000LL, 1000LL};
    const MorphGender sgenders[4] = {MorphGender::Masc, MorphGender::Masc, MorphGender::Masc, MorphGender::Fem};
    for (int si = 0; si < 4; ++si) {
        const long long k = n / divs[si];
        if (k > 0) {
            if (k < 1000) Append(r, TripleCase(static_cast<int>(k), cas, sgenders[si], false));
            else Append(r, CardinalCase(k, cas, sgenders[si], false));
            Append(r, scaleWord(si, k, cas));
            n %= divs[si];
        }
    }
    if (n > 0) Append(r, TripleCase(static_cast<int>(n), cas, gender, animate));
    return r;
}

std::u32string Normalizer::Ordinal(long long n, const std::u32string& suffixIn) {
    if (n <= 0) return Cardinal(n);
    std::u32string suffix = LowerStr(suffixIn);
    // cardinal head + ordinal last component
    long long head = 0, last = n;
    std::u32string ord;
    if (n % 1000 == 0) {
        const long long k = n / 1000;
        if (k == 1) return U"тысячный";
        if (k < 10) return std::u32string(kGenPrefix[k]) + U"тысячный";
        return Cardinal(n);
    } else {
        const long long r100 = n % 100;
        if (r100 == 0) { last = n % 1000; head = n - last; ord = kOrdHundreds[last / 100]; }
        else {
            head = n - r100;
            if (r100 < 10) ord = kOrdUnits[r100];
            else if (r100 < 20) ord = kOrdTeens[r100 - 10];
            else if (r100 % 10 == 0) ord = kOrdTens[r100 / 10];
            else { head += r100 - r100 % 10; ord = kOrdUnits[r100 % 10]; }
        }
    }
    // inflect
    std::u32string form = ord;
    const bool third = ord == U"третий";
    const std::u32string stem = third ? U"трет" : ord.substr(0, ord.size() - 2);
    auto has = [&](const char32_t* s) { return suffix == s; };
    if (has(U"я") || has(U"ая") || has(U"ья")) form = third ? stem + U"ья" : stem + U"ая";
    else if (has(U"е") || has(U"ое") || has(U"ье")) form = third ? stem + U"ье" : stem + U"ое";
    else if (has(U"го") || has(U"ого") || has(U"его")) form = third ? stem + U"ьего" : stem + U"ого";
    else if (has(U"му") || has(U"ому") || has(U"ему")) form = third ? stem + U"ьему" : stem + U"ому";
    else if (has(U"ым") || has(U"им")) form = third ? stem + U"ьим" : stem + U"ым";
    else if (has(U"м") || has(U"ом") || has(U"ем")) form = third ? stem + U"ьем" : stem + U"ом";
    else if (has(U"х") || has(U"ых") || has(U"их")) form = third ? stem + U"ьих" : stem + U"ых";
    else if (has(U"ми") || has(U"ыми")) form = third ? stem + U"ьими" : stem + U"ыми";
    else if (has(U"ю") || has(U"ую")) form = third ? stem + U"ью" : stem + U"ую";
    else if (has(U"ой") || has(U"ей")) form = third ? stem + U"ьей" : stem + U"ой";
    std::u32string r = head > 0 ? Cardinal(head) : U"";
    Append(r, form);
    return r;
}

bool Normalizer::LoadAbbreviations(const std::string& path, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "cannot open abbreviation dictionary " + path; return false; }
    std::string raw;
    while (std::getline(in, raw)) {
        if (raw.empty() || raw[0] == '/') continue;
        const auto line = FromCp1251(raw);
        const auto tab = line.find(U'\t');
        if (tab == std::u32string::npos || tab == 0) continue;
        Abbr a;
        a.key = line.substr(0, tab);
        while (!a.key.empty() && a.key.back() == U' ') a.key.pop_back();
        a.value = line.substr(tab + 1);
        while (!a.value.empty() && (a.value.back() == U' ' || a.value.back() == U'\r')) a.value.pop_back();
        if (a.key.empty() || a.value.empty()) continue;
        a.keyLower = LowerStr(a.key);
        a.letterOnly = std::all_of(a.key.begin(), a.key.end(), [](char32_t c) { return IsLetter(c); });
        a.upper = IsAllUpper(a.key) && a.key.size() >= 2;
        m_abbr.push_back(std::move(a));
    }
    std::stable_sort(m_abbr.begin(), m_abbr.end(),
                     [](const Abbr& x, const Abbr& y) { return x.key.size() > y.key.size(); });
    return true;
}

std::u32string Normalizer::ExpandAbbreviations(const std::u32string& t) const {
    std::u32string out;
    std::size_t i = 0;
    auto wordChar = [](char32_t c) { return IsLetter(c) || IsDigit(c); };
    while (i < t.size()) {
        const bool atStart = i == 0 || !wordChar(t[i - 1]);
        bool done = false;
        if (atStart) {
            // previous non-space char is a digit? (for unit-like keys)
            std::size_t p = out.size();
            while (p > 0 && out[p - 1] == U' ') --p;
            const bool afterNumber = p > 0 && IsDigit(out[p - 1]);
            for (const auto& a : m_abbr) {
                if (a.key.size() > t.size() - i) continue;
                bool exact = t.compare(i, a.key.size(), a.key) == 0;
                bool ci = false;
                if (!exact && !a.upper) ci = LowerStr(t.substr(i, a.key.size())) == a.keyLower;
                if (!exact && !ci) continue;
                const std::size_t e = i + a.key.size();
                if (wordChar(a.key.back()) && e < t.size() && wordChar(t[e])) continue;
                if (a.letterOnly && !a.upper && a.key.size() <= 3 && !afterNumber) continue;
                if (a.letterOnly && a.upper && !exact) continue;
                out.push_back(U' ');
                out += a.value;
                out.push_back(U' ');
                i = e;
                done = true;
                break;
            }
        }
        if (!done) out.push_back(t[i++]);
    }
    return out;
}

std::vector<TextToken> Normalizer::Normalize(const std::string& utf8) const {
    std::u32string text = DecodeUtf8(utf8);
    for (auto& c : text) {
        if (c == U'\n' || c == U'\r' || c == U'\t' || c == 0xA0) c = U' ';
        if (c == U'«' || c == U'»' || c == U'“' || c == U'”' || c == U'„') c = U'"';
        if (c == U'—' || c == U'–') c = U'—';
    }
    text = ExpandAbbreviations(text);

    std::vector<TextToken> toks;
    auto addWords = [&](const std::u32string& s, bool spelled = false) {
        std::u32string cur;
        for (char32_t c : s + U" ") {
            if (c == U' ') {
                if (!cur.empty()) { TextToken t; t.word = cur; t.spelled = spelled; toks.push_back(t); }
                cur.clear();
            } else cur.push_back(Lower(c));
        }
    };
    auto addBreak = [&](BreakKind k) {
        if (!toks.empty() && toks.back().isBreak) {
            if (static_cast<int>(k) > static_cast<int>(toks.back().kind)) toks.back().kind = k;
            return;
        }
        TextToken t; t.isBreak = true; t.kind = k; toks.push_back(t);
    };

    long long lastNumber = -1;
    int parenDepth = 0;
    std::size_t i = 0;

    auto peekNextWord = [&](std::size_t pos) -> std::u32string {
        while (pos < text.size() && (text[pos] == U' ' || text[pos] == U'"')) ++pos;
        std::size_t s = pos;
        while (pos < text.size() && IsCyr(text[pos])) ++pos;
        return LowerStr(text.substr(s, pos - s));
    };
    auto prevWord = [&]() -> std::u32string {
        for (std::size_t k = toks.size(); k-- > 0;) {
            if (toks[k].isBreak) return U"";
            return toks[k].word;
        }
        return U"";
    };

    while (i < text.size()) {
        const char32_t c = text[i];
        if (c == U' ' || c == U'"' || c == U'\'') { ++i; continue; }

        // Emoticons with eyes: :), :-), ;), =), :(, :-(, =( (and multiple brackets :))) / :((()
        if (c == U':' || c == U';' || c == U'=') {
            std::size_t j = i + 1;
            if (j < text.size() && text[j] == U'-') ++j;
            if (j < text.size() && (text[j] == U')' || text[j] == U'(')) {
                const char32_t bch = text[j];
                int cnt = 0;
                while (j < text.size() && text[j] == bch) { ++cnt; ++j; }
                if (bch == U')') addBreak(cnt >= 2 ? BreakKind::SmileStrong : BreakKind::Smile);
                else addBreak(cnt >= 2 ? BreakKind::SadStrong : BreakKind::Sad);
                lastNumber = -1;
                i = j;
                continue;
            }
        }
        // Closing brackets: '))' / ')))' = smile; single ')' closes '(' if paired, else smile
        if (c == U')') {
            std::size_t j = i;
            while (j < text.size() && text[j] == U')') ++j;
            const int cnt = static_cast<int>(j - i);
            if (cnt >= 2) addBreak(BreakKind::SmileStrong);
            else if (parenDepth > 0) { --parenDepth; addBreak(BreakKind::CloseParen); }
            else addBreak(BreakKind::Smile);
            lastNumber = -1;
            i = j;
            continue;
        }
        // Opening brackets: '((' / '(((' = sad; single '(' opens normal parens if paired before a word, else sad
        if (c == U'(') {
            std::size_t j = i;
            while (j < text.size() && text[j] == U'(') ++j;
            const int cnt = static_cast<int>(j - i);
            if (cnt >= 2) {
                addBreak(BreakKind::SadStrong);
            } else {
                const char32_t nx = j < text.size() ? text[j] : 0;
                const bool hasClose = text.find(U')', j) != std::u32string::npos;
                if ((IsLetter(nx) || IsDigit(nx) || nx == U'"') && hasClose) {
                    ++parenDepth;
                    addBreak(BreakKind::Minor);
                } else {
                    addBreak(BreakKind::Sad);
                }
            }
            lastNumber = -1;
            i = j;
            continue;
        }
        // Tilde '~' / '~~' / '~~~': playful sing-song wave intonation
        if (c == U'~') {
            std::size_t j = i;
            while (j < text.size() && text[j] == U'~') ++j;
            addBreak((j - i) >= 2 ? BreakKind::TildeStrong : BreakKind::Tilde);
            lastNumber = -1;
            i = j;
            continue;
        }
        if (IsLetter(c) || (c == U'+' && i + 1 < text.size() && IsLetter(text[i + 1]))) {
            std::size_t j = i;
            while (j < text.size() && (IsLetter(text[j]) || text[j] == U'<' || text[j] == U'`' ||
                                       text[j] == U'+' || text[j] == 0x301 ||
                                       (text[j] == U'-' && j + 1 < text.size() && IsLetter(text[j + 1]) && j > i))) ++j;
            const std::u32string w = text.substr(i, j - i);
            i = j;
            bool latin = false, cyr = false;
            for (char32_t x : w) { latin |= IsLat(x); cyr |= IsCyr(x); }
            if (latin && !cyr) {
                if ((IsAllUpper(w) && w.size() <= 5) || w.size() == 1) addWords(Spell(w, true), true);
                else addWords(Transliterate(w));
            } else if (LooksSpelled(w)) {
                addWords(Spell(w, false), true);
            } else {
                // mixed / normal Cyrillic word; keep stress marks
                std::u32string clean;
                for (char32_t x : w) {
                    if (x == U'<' || x == U'`' || x == 0x301) clean.push_back(U'<');
                    else clean.push_back(Lower(x));
                }
                TextToken t; t.word = clean; toks.push_back(t);
            }
            lastNumber = -1;
            continue;
        }
        if (IsDigit(c)) {
            std::size_t j = i;
            long long n = 0;
            int digits = 0;
            while (j < text.size() && IsDigit(text[j])) {
                if (IsDigit(text[j])) { if (digits < 15) n = n * 10 + (text[j] - U'0'); ++digits; }
                ++j;
            }
            // Numeric calendar date DD.MM.YYYY (e.g. '26.12.2026', 'с 01.05.2025')
            if (j + 6 < text.size() && text[j] == U'.' && IsDigit(text[j + 1])) {
                std::size_t mEnd = j + 1;
                long long mon = 0; int md = 0;
                while (mEnd < text.size() && IsDigit(text[mEnd])) { mon = mon * 10 + (text[mEnd] - U'0'); ++md; ++mEnd; }
                if (n >= 1 && n <= 31 && md >= 1 && md <= 2 && mon >= 1 && mon <= 12 &&
                    mEnd + 4 < text.size() && text[mEnd] == U'.' && IsDigit(text[mEnd + 1])) {
                    std::size_t yEnd = mEnd + 1;
                    long long yr = 0; int yd = 0;
                    while (yEnd < text.size() && IsDigit(text[yEnd])) { yr = yr * 10 + (text[yEnd] - U'0'); ++yd; ++yEnd; }
                    if (yd == 4 && yr >= 1000 && yr <= 2999) {
                        static const char32_t* kMonGen[12] = {
                            U"января", U"февраля", U"марта", U"апреля", U"мая", U"июня",
                            U"июля", U"августа", U"сентября", U"октября", U"ноября", U"декабря"
                        };
                        const std::u32string pw = prevWord();
                        const bool genP = (pw == U"с" || pw == U"со" || pw == U"до" || pw == U"от" ||
                                           pw == U"после" || pw == U"около" || pw == U"накануне");
                        const bool datP = (pw == U"к" || pw == U"ко");
                        std::u32string s = Ordinal(n, datP ? U"ому" : genP ? U"ого" : U"ое");
                        Append(s, kMonGen[mon - 1]);
                        Append(s, Ordinal(yr, U"ого"));
                        Append(s, U"года");
                        addWords(s);
                        lastNumber = -1;
                        i = yEnd;
                        continue;
                    }
                }
            }
            // decimal fraction
            if (j + 1 < text.size() && (text[j] == U',' || text[j] == U'.') && IsDigit(text[j + 1])) {
                std::size_t k = j + 1;
                long long f = 0; int fd = 0;
                while (k < text.size() && IsDigit(text[k])) { if (fd < 6) { f = f * 10 + (text[k] - U'0'); ++fd; } ++k; }
                if (fd <= 3) {
                    std::u32string s = Cardinal(n, 1);
                    Append(s, PluralForm(n) == 0 ? U"целая" : U"целых");
                    Append(s, Cardinal(f, 1));
                    const char32_t* names[3][2] = {{U"десятая", U"десятых"}, {U"сотая", U"сотых"}, {U"тысячная", U"тысячных"}};
                    Append(s, names[fd - 1][PluralForm(f) == 0 ? 0 : 1]);
                    addWords(s);
                    lastNumber = 5;
                    i = k;
                    continue;
                }
            }
            // time 12:30
            if (j + 2 < text.size() && text[j] == U':' && IsDigit(text[j + 1]) && IsDigit(text[j + 2])) {
                const long long m = (text[j + 1] - U'0') * 10 + (text[j + 2] - U'0');
                std::u32string s = Cardinal(n);
                if (m == 0) Append(s, U"ноль ноль"); else { if (m < 10) Append(s, U"ноль"); Append(s, Cardinal(m)); }
                addWords(s);
                i = j + 3;
                lastNumber = -1;
                continue;
            }
            // ordinal 5-й, 70-х
            if (j + 1 < text.size() && text[j] == U'-' && IsCyr(text[j + 1])) {
                std::size_t k = j + 1;
                while (k < text.size() && IsCyr(text[k])) ++k;
                const auto suf = text.substr(j + 1, k - j - 1);
                if (suf.size() <= 3) {
                    addWords(Ordinal(n, suf));
                    i = k;
                    lastNumber = -1;
                    continue;
                }
            }
            // Context-aware agreement with the following Russian noun (years, dates, gender & accusative)
            const std::u32string nw = peekNextWord(j);
            const std::u32string pw = prevWord();

            // 1. Years: 'в 2026 году', '2026 года', '2026 год', '2026 годом', '2020 годах'
            if (n >= 1000 && n <= 2999) {
                if (nw == U"год") { addWords(Ordinal(n, U"й")); lastNumber = -1; i = j; continue; }
                if (nw == U"года") { addWords(Ordinal(n, U"го")); lastNumber = -1; i = j; continue; }
                if (nw == U"году") {
                    const std::u32string suf = (pw == U"к" || pw == U"ко") ? U"му" : U"м";
                    addWords(Ordinal(n, suf)); lastNumber = -1; i = j; continue;
                }
                if (nw == U"годом") { addWords(Ordinal(n, U"ым")); lastNumber = -1; i = j; continue; }
                if (nw == U"годах" || nw == U"годов") { addWords(Ordinal(n, U"х")); lastNumber = -1; i = j; continue; }
            }

            // 2. Dates with month names: '26 декабря', 'с 1 мая', 'до 9 мая', 'к 8 марта', 'о 9 мая'
            static const std::u32string months[] = {
                U"января", U"февраля", U"марта", U"апреля", U"мая", U"июня",
                U"июля", U"августа", U"сентября", U"октября", U"ноября", U"декабря"
            };
            if (n >= 1 && n <= 31 && std::find(std::begin(months), std::end(months), nw) != std::end(months)) {
                const bool genPrep = (pw == U"с" || pw == U"со" || pw == U"до" || pw == U"от" ||
                                      pw == U"после" || pw == U"около" || pw == U"накануне" ||
                                      pw == U"без" || pw == U"вместо" || pw == U"кроме");
                const bool datPrep = (pw == U"к" || pw == U"ко");
                const bool prepPrep = (pw == U"о" || pw == U"об" || pw == U"обо" || pw == U"при");
                const bool insPrep = (pw == U"перед" || pw == U"передо" || pw == U"между" || pw == U"над");
                const std::u32string suf = datPrep ? U"ому" : genPrep ? U"ого"
                                         : prepPrep ? U"ом" : insPrep ? U"ым" : U"ое";
                addWords(Ordinal(n, suf));
                lastNumber = -1;
                i = j;
                continue;
            }

            // 3. Full morphological case & gender agreement via nicolai16.dat RusvoxMorph + digit1..4.ini
            MorphCase numCas = MorphCase::Nom;
            MorphGender numGen = MorphGender::Masc;
            bool numAnim = false;
            bool gotMorph = false;
            MorphCase nounCas = MorphCase::Unknown;
            bool nounPl = false;

            if (m_morph && m_morph->Loaded() && !nw.empty()) {
                gotMorph = m_morph->InferNounGrammar(nw, pw, nounCas, numGen, numAnim, nounPl);
            }

            const bool pwGenOnly = (pw == U"без" || pw == U"безо" || pw == U"до" || pw == U"из" || pw == U"изо" ||
                                    pw == U"от" || pw == U"ото" || pw == U"у" || pw == U"для" || pw == U"около" ||
                                    pw == U"после" || pw == U"из-за" || pw == U"из-под" || pw == U"вокруг" ||
                                    pw == U"вдоль" || pw == U"против" || pw == U"вместо" || pw == U"кроме" ||
                                    pw == U"среди" || pw == U"мимо" || pw == U"возле" || pw == U"близ" ||
                                    pw == U"вне" || pw == U"ради" || pw == U"более" || pw == U"менее" || pw == U"свыше");
            const bool pwDat = (pw == U"к" || pw == U"ко" || pw == U"благодаря" || pw == U"вопреки" || pw == U"согласно");
            const bool pwPrepOnly = (pw == U"о" || pw == U"об" || pw == U"обо" || pw == U"при");
            const bool pwInsOnly = (pw == U"над" || pw == U"надо" || pw == U"перед" || pw == U"передо" || pw == U"между");
            const bool pwPrepOrAcc = (pw == U"в" || pw == U"во" || pw == U"на" || pw == U"по");
            const bool pwInsOrOther = (pw == U"с" || pw == U"со" || pw == U"под" || pw == U"подо" || pw == U"за");
            const bool pwAcc = (pw == U"через" || pw == U"про" || pw == U"сквозь" || pw == U"спустя");

            if (pwGenOnly) numCas = MorphCase::Gen;
            else if (pwDat || nounCas == MorphCase::Dat) numCas = MorphCase::Dat;
            else if (pwPrepOnly || nounCas == MorphCase::Prep || (pwPrepOrAcc && nounCas == MorphCase::Prep)) numCas = MorphCase::Prep;
            else if (pwInsOnly || nounCas == MorphCase::Ins || (pwInsOrOther && nounCas == MorphCase::Ins)) numCas = MorphCase::Ins;
            else if (pwAcc || nounCas == MorphCase::Acc || (pwPrepOrAcc && nounCas == MorphCase::Acc)) numCas = MorphCase::Acc;
            else if ((pw == U"с" || pw == U"со") && nounCas == MorphCase::Gen) numCas = MorphCase::Gen;
            else if (gotMorph && (n % 10 == 1 && n % 100 != 11) && nounCas == MorphCase::Gen) numCas = MorphCase::Gen;
            else numCas = MorphCase::Nom;

            // Fallback gender table if morphological dictionary isn't loaded or noun wasn't found
            if (!gotMorph && !nw.empty()) {
                const long long r100 = n % 100, r10 = n % 10;
                if ((r10 == 1 || r10 == 2) && (r100 < 11 || r100 > 14)) {
                    static const std::u32string femAccWords[] = {
                        U"минуту", U"секунду", U"неделю", U"тысячу", U"штуку", U"строку", U"страницу",
                        U"книгу", U"песню", U"фразу", U"чашку", U"девушку", U"кошку", U"собаку",
                        U"машину", U"работу", U"дорогу", U"проблему", U"задачу", U"ошибку", U"букву", U"ноту"
                    };
                    static const std::u32string femWords[] = {
                        U"минута", U"минуты", U"секунда", U"секунды", U"неделя", U"недели", U"тысяча", U"тысячи",
                        U"штука", U"штуки", U"строка", U"строки", U"страница", U"страницы", U"книга", U"книги",
                        U"песня", U"песни", U"фраза", U"фразы", U"чашка", U"чашки", U"девушка", U"девушки",
                        U"кошка", U"кошки", U"собака", U"собаки", U"машина", U"машины", U"работа", U"работы",
                        U"проблема", U"проблемы", U"задача", U"задачи", U"ошибка", U"ошибки", U"буква", U"буквы",
                        U"нота", U"ноты", U"голова", U"рука", U"нога", U"дорога", U"гривна", U"гривны", U"копейка", U"копейки"
                    };
                    static const std::u32string neutWords[] = {
                        U"окно", U"яблоко", U"слово", U"время", U"место", U"письмо", U"число", U"дело",
                        U"утро", U"лето", U"море", U"поле", U"здание", U"задание", U"сообщение",
                        U"предложение", U"приложение", U"озеро", U"дерево", U"яйцо", U"кольцо", U"лицо"
                    };
                    if (std::find(std::begin(femAccWords), std::end(femAccWords), nw) != std::end(femAccWords)) {
                        numGen = MorphGender::Fem; numCas = MorphCase::Acc;
                    } else if (std::find(std::begin(femWords), std::end(femWords), nw) != std::end(femWords)) {
                        numGen = MorphGender::Fem;
                    } else if (std::find(std::begin(neutWords), std::end(neutWords), nw) != std::end(neutWords)) {
                        numGen = MorphGender::Neut;
                    }
                }
            }

            addWords(CardinalCase(n, numCas, numGen, numAnim));
            lastNumber = n;
            i = j;
            continue;
        }
        // symbols
        auto unit = [&](const char32_t* f1, const char32_t* f2, const char32_t* f5) {
            if (lastNumber >= 0) {
                const char32_t* f[3] = {f1, f2, f5};
                addWords(f[PluralForm(lastNumber)]);
            } else addWords(f1);
        };
        switch (c) {
            case U'%': unit(U"процент", U"процента", U"процентов"); break;
            case U'$': unit(U"доллар", U"доллара", U"долларов"); break;
            case U'€': addWords(U"евро"); break;
            case U'₽': unit(U"рубль", U"рубля", U"рублей"); break;
            case U'°': unit(U"градус", U"градуса", U"градусов"); break;
            case U'№': addWords(U"номер"); break;
            case U'+': addWords(U"плюс"); break;
            case U'=': addWords(U"равно"); break;
            case U'&': addWords(U"и"); break;
            case U'@': addWords(U"собака"); break;
            case U'*': addWords(U"звёздочка"); break;
            case U'/': if (lastNumber >= 0) addWords(U"дробь"); break;
            case U'.': {
                if (i + 2 < text.size() && text[i + 1] == U'.' && text[i + 2] == U'.') { addBreak(BreakKind::Ellipsis); i += 2; }
                else addBreak(BreakKind::Final);
                break;
            }
            case U'…': addBreak(BreakKind::Ellipsis); break;
            case U'!': addBreak(BreakKind::Exclaim); break;
            case U'?': addBreak(BreakKind::Question); break;
            case U',': addBreak(BreakKind::Comma); break;
            case U';': addBreak(BreakKind::Semicolon); break;
            case U':': addBreak(BreakKind::Colon); break;
            case U'—': addBreak(BreakKind::Minor); break;
            case U'-':
                if (i + 1 < text.size() && IsDigit(text[i + 1]) && (i == 0 || text[i - 1] == U' ')) addWords(U"минус");
                else if (i > 0 && text[i - 1] == U' ') addBreak(BreakKind::Minor);
                break;
            case U'(': case U')': addBreak(BreakKind::Minor); break;
            default: break;
        }
        if (c != U'%' && c != U'$' && c != U'₽' && c != U'°' && c != U'/') lastNumber = -1;
        ++i;
    }
    if (!toks.empty() && !toks.back().isBreak) addBreak(BreakKind::Final);
    return toks;
}

} // namespace ntts
