#include "rusvox_morph.h"

#include "stad_container.h"
#include "utf8.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace ntts {
namespace {

// Exact SLOT0 offsets inside nicolai16.dat (verified against STAD SLOT1 directory 0x2c484..0x2dc24)
constexpr std::uint32_t kOffF1     = 0x000410, kSzF1     = 48780;
constexpr std::uint32_t kOffF2     = 0x00c29c, kSzF2     = 66088;
constexpr std::uint32_t kOffNv1    = 0x01c4c4, kSzNv1    = 10572;
constexpr std::uint32_t kOffNv2    = 0x01ee10, kSzNv2    = 1024;
constexpr std::uint32_t kOffVv1    = 0x01f210, kSzVv1    = 54728;
constexpr std::uint32_t kOffVv2    = 0x02c7d8, kSzVv2    = 1024;
constexpr std::uint32_t kOffTypes  = 0x02cbd8, kSzTypes  = 3680;
constexpr std::uint32_t kOffDig1   = 0x02dccc, kSzDig1   = 28352;
constexpr std::uint32_t kOffDig2   = 0x034b8c, kSzDig2   = 28352;
constexpr std::uint32_t kOffDig3   = 0x03ba4c, kSzDig3   = 28352;
constexpr std::uint32_t kOffDig4   = 0x04290c, kSzDig4   = 56700;
constexpr std::uint32_t kOffTr1    = 0x0508d4, kSzTr1    = 14700;
constexpr std::uint32_t kOffTr2    = 0x054240, kSzTr2    = 14700;
constexpr std::uint32_t kOffDDat   = 0x057bac, kSzDDat   = 2000000;
constexpr std::uint32_t kOffDInd   = 0x24002c, kSzDInd   = 3520;

// Exact static tables from mtsyc32.dll .rdata:
// DAT_104e8520: max inflection slot count per pos 0..7
constexpr int kMaxFlx[8] = {7, 8, 6, 26, 4, 1, 14, 113};
// DAT_104e8718: adjective comparative classes
bool IsAdjCompClass(std::uint8_t cls) {
    switch (cls) {
        case 53: case 56: case 64: case 67: case 81: case 140:
        case 144: case 146: case 147: case 168: case 171: return true;
        default: return false;
    }
}

std::uint16_t ReadU16(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::uint16_t>(b[off]) | (static_cast<std::uint16_t>(b[off + 1]) << 8);
}

std::uint32_t ReadU32(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::uint32_t>(b[off]) |
           (static_cast<std::uint32_t>(b[off + 1]) << 8) |
           (static_cast<std::uint32_t>(b[off + 2]) << 16) |
           (static_cast<std::uint32_t>(b[off + 3]) << 24);
}

bool IsCp866Vowel(unsigned char b) {
    // CP866 vowels: А(80) Е(85) И(88) О(8E) У(93) Ы(9B) Э(9D) Ю(9E) Я(9F) Ё(F0)
    //               а(A0) е(A5) и(A8) о(AE) у(E3) ы(EB) э(ED) ю(EE) я(EF) ё(F1)
    switch (b) {
        case 0x80: case 0x85: case 0x88: case 0x8E: case 0x93:
        case 0x9B: case 0x9D: case 0x9E: case 0x9F: case 0xF0:
        case 0xA0: case 0xA5: case 0xA8: case 0xAE: case 0xE3:
        case 0xEB: case 0xED: case 0xEE: case 0xEF: case 0xF1:
            return true;
        default:
            return false;
    }
}

// Convert 1-based vowel ordinal in `word` to 0-based character index (-1 if out of range).
int VowelOrdToChar(const std::u32string& word, int ord1) {
    if (ord1 <= 0) return -1;
    int seen = 0;
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (IsVowelLetter(word[i])) {
            if (++seen == ord1) return static_cast<int>(i);
        }
    }
    return -1;
}

// Match an ending (CP866) against a '/'-separated flx template (FUN_102126c0).
// Returns matched template (preserving '<' marker) or empty if no match; sets matched=true on hit.
std::string MatchFlxForm(const std::string& tmpl, const std::string& ending, bool& matched) {
    matched = false;
    std::size_t pos = 0;
    while (pos <= tmpl.size()) {
        std::size_t slash = tmpl.find('/', pos);
        if (slash == std::string::npos) slash = tmpl.size();
        const std::string alt = tmpl.substr(pos, slash - pos);
        std::string clean;
        clean.reserve(alt.size());
        for (char c : alt) if (c != '<') clean.push_back(c);
        if ((ending.empty() && clean == "#") || clean == ending) {
            matched = true;
            return alt;
        }
        if (slash == tmpl.size()) break;
        pos = slash + 1;
    }
    return {};
}

// Compute 1-based stressed vowel ordinal when type_char == '-' (stress on ending, FUN_10212890 L465216..465320).
int EndingStressVowelOrd(const std::string& stemCp866, const std::string& matchedFlx) {
    int vOrd = 0;
    for (unsigned char b : stemCp866) if (IsCp866Vowel(b)) ++vOrd;
    const std::size_t lt = matchedFlx.find('<');
    const std::size_t limit = (lt == std::string::npos) ? matchedFlx.size() : std::min(matchedFlx.size(), lt + 2);
    for (std::size_t i = 0; i < limit; ++i) {
        if (IsCp866Vowel(static_cast<unsigned char>(matchedFlx[i]))) ++vOrd;
    }
    return vOrd;
}

MorphCase NounSgCase(int fi) {
    switch (fi) {
        case 1: return MorphCase::Nom;
        case 2: case 3: return MorphCase::Gen;
        case 4: return MorphCase::Dat;
        case 5: return MorphCase::Acc;
        case 6: return MorphCase::Ins;
        case 7: case 8: return MorphCase::Prep;
        default: return MorphCase::Unknown;
    }
}

MorphCase NounPlCase(int fi) {
    switch (fi) {
        case 1: return MorphCase::Nom;
        case 2: return MorphCase::Gen;
        case 3: return MorphCase::Dat;
        case 4: return MorphCase::Acc;
        case 5: return MorphCase::Ins;
        case 6: return MorphCase::Prep;
        default: return MorphCase::Unknown;
    }
}

// Adjective full forms (pos 3, 26 slots in non_verb1.flx):
// 1..6: masc sg (Nom, Gen, Dat, AccInan/Anim, Ins, Prep)? Verify ranges cleanly:
// 1..7 masc, 8..13 fem, 14..19 neut, 20..26 pl
void AdjFullGram(int fi, MorphCase& cas, MorphGender& gen, bool& pl) {
    pl = false;
    if (fi >= 1 && fi <= 7) {
        gen = MorphGender::Masc;
        static const MorphCase m[7] = {MorphCase::Nom, MorphCase::Gen, MorphCase::Dat, MorphCase::Acc, MorphCase::Acc, MorphCase::Ins, MorphCase::Prep};
        cas = m[fi - 1];
    } else if (fi >= 8 && fi <= 13) {
        gen = MorphGender::Fem;
        static const MorphCase f[6] = {MorphCase::Nom, MorphCase::Gen, MorphCase::Dat, MorphCase::Acc, MorphCase::Ins, MorphCase::Prep};
        cas = f[fi - 8];
    } else if (fi >= 14 && fi <= 19) {
        gen = MorphGender::Neut;
        static const MorphCase n[6] = {MorphCase::Nom, MorphCase::Gen, MorphCase::Dat, MorphCase::Acc, MorphCase::Ins, MorphCase::Prep};
        cas = n[fi - 14];
    } else if (fi >= 20 && fi <= 26) {
        gen = MorphGender::Pl;
        pl = true;
        static const MorphCase p[7] = {MorphCase::Nom, MorphCase::Gen, MorphCase::Dat, MorphCase::Acc, MorphCase::Acc, MorphCase::Ins, MorphCase::Prep};
        cas = p[fi - 20];
    }
}

void DecodeNounGenderByte(std::uint8_t b, MorphGender& gen, bool& anim) {
    if (b >= 248 && b <= 253) {
        const int idx = b - 248;
        anim = (idx < 3);
        const int g = idx % 3;
        gen = (g == 0) ? MorphGender::Masc : (g == 1) ? MorphGender::Fem : MorphGender::Neut;
    }
}

// Preposition case governance (primary and optional secondary case)
bool PrepositionCases(const std::u32string& p, MorphCase& c1, MorphCase& c2) {
    c1 = MorphCase::Unknown;
    c2 = MorphCase::Unknown;
    if (p == U"без" || p == U"безо" || p == U"до" || p == U"из" || p == U"изо" || p == U"от" || p == U"ото" ||
        p == U"у" || p == U"для" || p == U"около" || p == U"после" || p == U"из-за" || p == U"из-под" ||
        p == U"вокруг" || p == U"вдоль" || p == U"против" || p == U"вместо" || p == U"кроме" || p == U"среди" ||
        p == U"мимо" || p == U"возле" || p == U"близ" || p == U"вне" || p == U"ради" || p == U"нет" ||
        p == U"много" || p == U"мало" || p == U"несколько" || p == U"сколько" || p == U"больше" || p == U"меньше") {
        c1 = MorphCase::Gen;
        return true;
    }
    if (p == U"к" || p == U"ко" || p == U"благодаря" || p == U"вопреки" || p == U"согласно" || p == U"навстречу") {
        c1 = MorphCase::Dat;
        return true;
    }
    if (p == U"по") { c1 = MorphCase::Dat; c2 = MorphCase::Prep; return true; }
    if (p == U"в" || p == U"во" || p == U"на") { c1 = MorphCase::Prep; c2 = MorphCase::Acc; return true; }
    if (p == U"о" || p == U"об" || p == U"обо" || p == U"при") { c1 = MorphCase::Prep; return true; }
    if (p == U"с" || p == U"со") { c1 = MorphCase::Ins; c2 = MorphCase::Gen; return true; }
    if (p == U"над" || p == U"надо" || p == U"перед" || p == U"передо" || p == U"между") { c1 = MorphCase::Ins; return true; }
    if (p == U"под" || p == U"подо" || p == U"за") { c1 = MorphCase::Ins; c2 = MorphCase::Acc; return true; }
    if (p == U"через" || p == U"про" || p == U"сквозь" || p == U"спустя") { c1 = MorphCase::Acc; return true; }
    return false;
}

} // namespace

std::string RusvoxMorph::ToCp866(const std::u32string& s) {
    std::string out;
    out.reserve(s.size());
    for (char32_t c : s) {
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c >= 0x0410 && c <= 0x042F) out.push_back(static_cast<char>(0x80 + (c - 0x0410))); // А..Я
        else if (c >= 0x0430 && c <= 0x043F) out.push_back(static_cast<char>(0xA0 + (c - 0x0430))); // а..п
        else if (c >= 0x0440 && c <= 0x044F) out.push_back(static_cast<char>(0xE0 + (c - 0x0440))); // р..я
        else if (c == 0x0401) out.push_back(static_cast<char>(0xF0)); // Ё
        else if (c == 0x0451) out.push_back(static_cast<char>(0xF1)); // ё
        else return {}; // non-CP866 character -> cannot exist in rusvox d.dat
    }
    return out;
}

std::u32string RusvoxMorph::FromCp866(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    for (unsigned char b : s) {
        if (b < 0x80) out.push_back(static_cast<char32_t>(b));
        else if (b >= 0x80 && b <= 0x9F) out.push_back(static_cast<char32_t>(0x0410 + (b - 0x80)));
        else if (b >= 0xA0 && b <= 0xAF) out.push_back(static_cast<char32_t>(0x0430 + (b - 0xA0)));
        else if (b >= 0xE0 && b <= 0xEF) out.push_back(static_cast<char32_t>(0x0440 + (b - 0xE0)));
        else if (b == 0xF0) out.push_back(0x0401);
        else if (b == 0xF1) out.push_back(0x0451);
    }
    return out;
}

std::string RusvoxMorph::NormYoCp866(const std::string& s) {
    std::string r = s;
    for (char& ch : r) {
        const unsigned char b = static_cast<unsigned char>(ch);
        if (b == 0xF1) ch = static_cast<char>(0xA5); // ё -> е
        else if (b == 0xF0) ch = static_cast<char>(0x85); // Ё -> Е
    }
    return r;
}

bool RusvoxMorph::LoadFromBank(const std::string& bankPath, std::string& error) {
    m_loaded = false;
    nikolai::StadContainer bank;
    if (!bank.Open(bankPath, error)) return false;
    const auto& h = bank.Header();
    const std::uint32_t sid = h.slot0.sectionId;

    auto readSlice = [&](std::uint32_t rel, std::size_t sz, std::vector<std::uint8_t>& dst) -> bool {
        if (rel + sz > h.slot0.size) return false;
        return bank.ReadResolved(sid, 0, rel, sz, dst);
    };

    std::vector<std::uint8_t> dindRaw, tr1, tr2;
    if (!readSlice(kOffF1, kSzF1, m_f1) ||
        !readSlice(kOffF2, kSzF2, m_f2) ||
        !readSlice(kOffNv1, kSzNv1, m_nv1) ||
        !readSlice(kOffNv2, kSzNv2, m_nv2) ||
        !readSlice(kOffVv1, kSzVv1, m_vv1) ||
        !readSlice(kOffVv2, kSzVv2, m_vv2) ||
        !readSlice(kOffTypes, kSzTypes, m_types) ||
        !readSlice(kOffDig1, kSzDig1, m_dig1) ||
        !readSlice(kOffDig2, kSzDig2, m_dig2) ||
        !readSlice(kOffDig3, kSzDig3, m_dig3) ||
        !readSlice(kOffDig4, kSzDig4, m_dig4) ||
        !readSlice(kOffTr1, kSzTr1, tr1) ||
        !readSlice(kOffTr2, kSzTr2, tr2) ||
        !readSlice(kOffDDat, kSzDDat, m_ddat) ||
        !readSlice(kOffDInd, kSzDInd, dindRaw)) {
        error = "failed reading rusvox morphological tables from bank";
        return false;
    }

    // Parse d.ind (up to 80 records of 44 bytes: char maxKey[40], uint32 count)
    m_dind.clear();
    for (std::size_t i = 0; i < 80 && (i + 1) * 0x2c <= dindRaw.size(); ++i) {
        const std::size_t base = i * 0x2c;
        if (dindRaw[base] == 0xFF) break;
        std::string key;
        for (std::size_t k = 0; k < 0x28 && dindRaw[base + k] != 0; ++k)
            key.push_back(static_cast<char>(dindRaw[base + k]));
        const std::uint32_t cnt = ReadU32(dindRaw, base + 0x28);
        m_dind.push_back(DIndEntry{NormYoCp866(key), cnt});
    }

    // Parse tr_file1.lst + tr_file2.lst (stride 42 = 21 + 21 bytes, CP866)
    m_tr.clear();
    const std::size_t nTr = std::min(tr1.size(), tr2.size()) / 42;
    auto readCstr = [](const std::vector<std::uint8_t>& buf, std::size_t off) -> std::string {
        std::string s;
        for (std::size_t k = 0; k < 21 && off + k < buf.size() && buf[off + k] != 0; ++k)
            s.push_back(static_cast<char>(buf[off + k]));
        return s;
    };
    for (std::size_t i = 1; i < nTr; ++i) {
        const std::string w1s = readCstr(tr1, i * 42);
        const std::string r1s = readCstr(tr1, i * 42 + 21);
        const std::string w2s = readCstr(tr2, i * 42);
        if (w1s.empty()) continue;
        const std::u32string w1 = LowerStr(FromCp866(w1s));
        const std::u32string r1raw = FromCp866(r1s);
        const std::u32string w2 = LowerStr(FromCp866(w2s));

        TransferRule tr;
        for (char32_t c : r1raw) {
            if (c == U'<') {
                if (!tr.replacement.empty() && IsVowelLetter(tr.replacement.back()))
                    tr.stress = static_cast<int>(tr.replacement.size()) - 1;
            } else if (c == U'>') {
                if (!tr.replacement.empty() && IsVowelLetter(tr.replacement.back())) {
                    tr.stress = static_cast<int>(tr.replacement.size()) - 1;
                    tr.secondary = true;
                }
            } else {
                tr.replacement.push_back(Lower(c));
            }
        }
        // Conditional rule with primary '<' stress on a preposition (e.g. 'без вести' -> 'бе<з вести')
        // transfers the phonetic-word stress onto the preposition and de-stresses the noun!
        tr.takesStressFromNext = (!w2.empty() && tr.stress >= 0 && !tr.secondary);
        // Unconditional tr_file1.lst entries include short abbreviations ('м' -> 'ме<тров', 'руб' -> 'рубле<й'):
        // flag them so normal text normalization (abb_rus.txt) controls abbreviation expansion.
        tr.isAbbrev = (w2.empty() && tr.replacement.size() > w1.size() + 1);
        // Unstressed proclitic/enclitic words have neither '<' nor '>' (59 entries in tr_file1.lst, e.g. 'ну', 'да', 'ведь').
        // Exclude 'чай' (modern noun 'tea') and 'знай' (imperative) which are archaic particles in tr_file1.lst.
        tr.isUnstressed = (tr.stress < 0 && !tr.secondary && w1 != U"чай" && w1 != U"знай");
        m_tr[w1].push_back(TrEntry{w2, std::move(tr)});
    }

    m_loaded = !m_dind.empty();
    return m_loaded;
}

bool RusvoxMorph::LookupF1(const std::string& endingCp866,
                           std::vector<std::pair<std::uint8_t, std::uint8_t>>& out) const {
    out.clear();
    const std::size_t flen = endingCp866.size();
    if (flen > 10 || (flen + 1) * 0x1778 > m_f2.size()) return false;
    const std::uint32_t cnt = ReadU32(m_f2, flen * 0x1778);
    if (cnt == 0) return false;
    int lo = 1, hi = static_cast<int>(cnt);
    while (lo <= hi) {
        const int mid = (lo + hi) >> 1;
        const std::uint32_t off = ReadU32(m_f2, (flen * 0x5de + 1 + static_cast<std::size_t>(mid)) * 4);
        if (off + 2 > m_f1.size()) return false;
        const std::size_t tot = m_f1[off];
        const std::size_t elen = m_f1[off + 1];
        if (off + 1 + tot > m_f1.size() || elen > tot) return false;
        // unsigned byte comparison matching FUN_1021a8e0
        int cmp = 0;
        const std::size_t m = std::min(elen, flen);
        for (std::size_t k = 0; k < m; ++k) {
            const unsigned char a = m_f1[off + 2 + k];
            const unsigned char b = static_cast<unsigned char>(endingCp866[k]);
            if (a != b) { cmp = (a < b) ? -1 : 1; break; }
        }
        if (cmp == 0 && elen != flen) cmp = (elen < flen) ? -1 : 1;
        if (cmp == 0) {
            const std::size_t start = off + 2 + elen;
            const std::size_t end = off + 1 + tot;
            for (std::size_t p = start; p + 1 < end; p += 2) {
                out.emplace_back(m_f1[p], m_f1[p + 1]);
            }
            return true;
        }
        if (cmp < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

void RusvoxMorph::LookupDDat(const std::string& stemCp866, std::vector<StemHit>& out) const {
    const std::string key = NormYoCp866(stemCp866);
    auto cmpKey = [](const std::string& a, const std::string& b) -> int {
        const std::size_t n = std::min(a.size(), b.size());
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char ca = static_cast<unsigned char>(a[i]);
            const unsigned char cb = static_cast<unsigned char>(b[i]);
            if (ca != cb) return (ca < cb) ? -1 : 1;
        }
        if (a.size() != b.size()) return (a.size() < b.size()) ? -1 : 1;
        return 0;
    };

    // Find first block whose maxKeyNorm >= key (exact FUN_1021aa80 scan)
    for (std::size_t bi = 0; bi < m_dind.size(); ++bi) {
        const int bc = cmpKey(m_dind[bi].maxKeyNorm, key);
        if (bc < 0) continue;
        const std::size_t blkBase = bi * 0x4000;
        if (blkBase + 0x4000 > m_ddat.size()) break;
        const int cnt = static_cast<int>(m_dind[bi].count);
        int lo = 0, hi = cnt - 1, found = -1;
        while (lo <= hi) {
            const int mid = (lo + hi) >> 1;
            const std::uint16_t off = ReadU16(m_ddat, blkBase + static_cast<std::size_t>(mid) * 2);
            if (off >= 0x4000) { hi = mid - 1; continue; }
            const std::size_t slen = m_ddat[blkBase + off + 1];
            if (off + 2 + slen > 0x4000) { hi = mid - 1; continue; }
            const std::string cand = NormYoCp866(std::string(
                reinterpret_cast<const char*>(m_ddat.data() + blkBase + off + 2), slen));
            const int c = cmpKey(cand, key);
            if (c == 0) { found = mid; break; }
            if (c < 0) lo = mid + 1;
            else hi = mid - 1;
        }
        if (found >= 0) {
            int i = found;
            while (i > 0) {
                const std::uint16_t off = ReadU16(m_ddat, blkBase + static_cast<std::size_t>(i - 1) * 2);
                if (off >= 0x4000) break;
                const std::size_t slen = m_ddat[blkBase + off + 1];
                const std::string cand = NormYoCp866(std::string(
                    reinterpret_cast<const char*>(m_ddat.data() + blkBase + off + 2), slen));
                if (cmpKey(cand, key) != 0) break;
                --i;
            }
            for (; i < cnt; ++i) {
                const std::uint16_t off = ReadU16(m_ddat, blkBase + static_cast<std::size_t>(i) * 2);
                if (off >= 0x4000) break;
                const std::size_t rlen = m_ddat[blkBase + off];
                const std::size_t slen = m_ddat[blkBase + off + 1];
                if (off + 1 + rlen > 0x4000 || slen > rlen) break;
                const std::string raw(reinterpret_cast<const char*>(m_ddat.data() + blkBase + off + 2), slen);
                if (cmpKey(NormYoCp866(raw), key) != 0) break;
                StemHit hit;
                hit.rawStem = raw;
                const std::size_t mStart = blkBase + off + 2 + slen;
                const std::size_t mLen = (rlen > slen) ? (rlen - slen - 1) : 0;
                hit.metaLen = static_cast<std::uint8_t>(std::min<std::size_t>(mLen, 7));
                hit.meta[0] = hit.metaLen;
                for (std::size_t k = 0; k < hit.metaLen; ++k) hit.meta[1 + k] = m_ddat[mStart + k];
                for (std::size_t k = 0; k < raw.size(); ++k) {
                    const unsigned char ch = static_cast<unsigned char>(raw[k]);
                    if (ch == 0xF1 || ch == 0xF0) { hit.yoIdx = static_cast<int>(k); break; }
                }
                out.push_back(std::move(hit));
            }
        }
        // Only continue to the next block if maxKeyNorm == key (duplicate stems spanning block boundary)
        if (bc > 0) break;
    }
}

std::uint8_t RusvoxMorph::GetTypeChar(int pos, int stype, int formIdx) const {
    int col = formIdx;
    if (pos == 3 || pos == 5) col = 1;
    else if (pos == 7) {
        if (formIdx >= 1 && formIdx <= 26) col = 1;
        else if (formIdx >= 27 && formIdx <= 52) col = 2;
        else if (formIdx >= 53 && formIdx <= 78) col = 3;
        else if (formIdx >= 79 && formIdx <= 104) col = 4;
        else if (formIdx >= 105 && formIdx <= 108) col = 5;
        else if (formIdx >= 109 && formIdx <= 112) col = 6;
        else if (formIdx == 113) col = 8;
        else return 0;
    }
    const std::size_t idx = static_cast<std::size_t>((stype + pos * 20) * 23 + col);
    return (idx < m_types.size()) ? m_types[idx] : 0;
}

std::vector<MorphAnalysis> RusvoxMorph::AnalyzeWord(const std::u32string& lowerWord) const {
    std::vector<MorphAnalysis> out;
    if (!m_loaded || lowerWord.empty()) return out;
    const std::string wb = ToCp866(lowerWord);
    if (wb.empty()) return out;

    // Also prepare TitleCase stem variant for proper nouns ('Николай', 'Москва', 'Россия')
    std::string wbTitle = wb;
    const unsigned char f0 = static_cast<unsigned char>(wbTitle[0]);
    if (f0 >= 0xA0 && f0 <= 0xAF) wbTitle[0] = static_cast<char>(0x80 + (f0 - 0xA0));
    else if (f0 >= 0xE0 && f0 <= 0xEF) wbTitle[0] = static_cast<char>(0x90 + (f0 - 0xE0));
    else if (f0 == 0xF1) wbTitle[0] = static_cast<char>(0xF0);

    const std::size_t maxElen = std::min<std::size_t>(10, wb.size());
    std::vector<std::pair<std::uint8_t, std::uint8_t>> codes;
    std::vector<StemHit> stems;

    for (std::size_t elen = 0; elen <= maxElen; ++elen) {
        const std::string endB = wb.substr(wb.size() - elen);
        const bool hasCodes = LookupF1(endB, codes);
        if (!hasCodes && elen > 0) continue;

        const std::string stemLower = wb.substr(0, wb.size() - elen);
        stems.clear();
        LookupDDat(stemLower, stems);
        if (!stemLower.empty() && wbTitle != wb) {
            const std::string stemTitle = wbTitle.substr(0, wbTitle.size() - elen);
            LookupDDat(stemTitle, stems);
        }
        if (stems.empty()) continue;

        // 1. Direct whole-word entries (elen == 0, FUN_10211b40 case 0/3/4/5)
        if (elen == 0) {
            for (const auto& st : stems) {
                const auto* pc = st.meta;
                const std::uint8_t k = pc[0];
                if (k == 0) {
                    MorphAnalysis a;
                    a.pos = MorphPos::Indecl;
                    a.yoChar = st.yoIdx;
                    a.stressChar = (st.yoIdx >= 0) ? st.yoIdx : VowelOrdToChar(lowerWord, 1);
                    out.push_back(a);
                } else if (k == 3) {
                    MorphAnalysis a;
                    a.pos = MorphPos::Indecl;
                    a.yoChar = st.yoIdx;
                    a.stressChar = VowelOrdToChar(lowerWord, pc[1]);
                    out.push_back(a);
                } else if (k == 4 && pc[1] < 0xFE) {
                    MorphAnalysis a;
                    a.pos = MorphPos::Direct;
                    a.yoChar = st.yoIdx;
                    a.stressChar = VowelOrdToChar(lowerWord, pc[2]);
                    out.push_back(a);
                } else if (k == 5) {
                    MorphAnalysis a;
                    a.pos = MorphPos::Direct;
                    a.yoChar = st.yoIdx;
                    a.stressChar = VowelOrdToChar(lowerWord, pc[2]);
                    out.push_back(a);
                }
            }
        }
        if (!hasCodes) continue;

        // 2. Inflected forms via f1.dat (b12, b5) pairs + non_verb/vverb flx + types.num
        for (const auto& [b12, b5] : codes) {
            for (const auto& st : stems) {
                const auto* pc = st.meta;
                const std::uint8_t k = pc[0];
                if (k == 4 && b12 == 0 && (pc[1] == 0xFE || pc[1] == 0xFF)) {
                    const std::uint8_t cls = static_cast<std::uint8_t>(pc[1] + 3);
                    if (cls != b5) continue;
                    std::size_t off = ReadU32(m_nv2, static_cast<std::size_t>(b5) * 4);
                    const std::size_t offEnd = (b5 < 255) ? ReadU32(m_nv2, (static_cast<std::size_t>(b5) + 1) * 4) : m_nv1.size();
                    for (int fi = 1; off < offEnd && off < m_nv1.size() && fi <= kMaxFlx[0]; ++fi) {
                        const std::size_t l = m_nv1[off];
                        if (off + 1 + l > m_nv1.size()) break;
                        const std::string tmpl(reinterpret_cast<const char*>(m_nv1.data() + off + 1), l);
                        off += 1 + l;
                        bool matched = false;
                        const std::string mf = MatchFlxForm(tmpl, endB, matched);
                        if (!matched) continue;
                        const std::uint8_t tc = GetTypeChar(0, pc[4], fi);
                        MorphAnalysis a;
                        a.pos = MorphPos::NumPron;
                        a.flxFormIdx = fi;
                        a.yoChar = (tc == '+') ? st.yoIdx : -1;
                        const int vOrd = (tc == '+') ? static_cast<int>(pc[2]) : EndingStressVowelOrd(stemLower, mf);
                        a.stressChar = VowelOrdToChar(lowerWord, vOrd);
                        out.push_back(a);
                    }
                } else if (k == 6 && b12 == 0) {
                    if (pc[6] < 0xF7) {
                        // Adjective (pos 3=full, 4=short, 5=comp)
                        if (b5 != pc[1] && b5 != pc[2] && b5 != pc[3]) continue;
                        const int pos = IsAdjCompClass(b5) ? 5 : ((b5 >= 0xCB && b5 <= 0xE7) ? 3 : 4);
                        std::size_t off = ReadU32(m_nv2, static_cast<std::size_t>(b5) * 4);
                        const std::size_t offEnd = (b5 < 255) ? ReadU32(m_nv2, (static_cast<std::size_t>(b5) + 1) * 4) : m_nv1.size();
                        for (int fi = 1; off < offEnd && off < m_nv1.size() && fi <= kMaxFlx[pos]; ++fi) {
                            const std::size_t l = m_nv1[off];
                            if (off + 1 + l > m_nv1.size()) break;
                            const std::string tmpl(reinterpret_cast<const char*>(m_nv1.data() + off + 1), l);
                            off += 1 + l;
                            bool matched = false;
                            const std::string mf = MatchFlxForm(tmpl, endB, matched);
                            if (!matched) continue;
                            const std::uint8_t tc = GetTypeChar(pos, pc[6], fi);
                            MorphAnalysis a;
                            a.pos = (pos == 3) ? MorphPos::AdjFull : (pos == 4) ? MorphPos::AdjShort : MorphPos::AdjComp;
                            a.flxFormIdx = fi;
                            if (pos == 3) AdjFullGram(fi, a.cas, a.gender, a.plural);
                            a.yoChar = (tc == '+') ? st.yoIdx : -1;
                            const int vOrd = (tc == '+') ? static_cast<int>(pc[4]) : EndingStressVowelOrd(stemLower, mf);
                            a.stressChar = VowelOrdToChar(lowerWord, vOrd);
                            out.push_back(a);
                        }
                    } else {
                        // Noun (pos 1=sg, 2=pl)
                        if (b5 != pc[1] && b5 != pc[2]) continue;
                        const int pos = (b5 >= 3 && b5 <= 99) ? 1 : 2;
                        std::size_t off = ReadU32(m_nv2, static_cast<std::size_t>(b5) * 4);
                        const std::size_t offEnd = (b5 < 255) ? ReadU32(m_nv2, (static_cast<std::size_t>(b5) + 1) * 4) : m_nv1.size();
                        for (int fi = 1; off < offEnd && off < m_nv1.size() && fi <= kMaxFlx[pos]; ++fi) {
                            const std::size_t l = m_nv1[off];
                            if (off + 1 + l > m_nv1.size()) break;
                            const std::string tmpl(reinterpret_cast<const char*>(m_nv1.data() + off + 1), l);
                            off += 1 + l;
                            bool matched = false;
                            const std::string mf = MatchFlxForm(tmpl, endB, matched);
                            if (!matched) continue;
                            const std::uint8_t tc = GetTypeChar(pos, pc[5], fi);
                            MorphAnalysis a;
                            a.pos = (pos == 1) ? MorphPos::NounSg : MorphPos::NounPl;
                            a.plural = (pos == 2);
                            a.flxFormIdx = fi;
                            a.cas = (pos == 1) ? NounSgCase(fi) : NounPlCase(fi);
                            DecodeNounGenderByte(pc[6], a.gender, a.animate);
                            a.yoChar = (tc == '+') ? st.yoIdx : -1;
                            const int vOrd = (tc == '+') ? static_cast<int>(pc[3]) : EndingStressVowelOrd(stemLower, mf);
                            a.stressChar = VowelOrdToChar(lowerWord, vOrd);
                            out.push_back(a);
                        }
                    }
                } else if (k == 7 && b12 != 0) {
                    // Verb (pos 6=finite/inf, 7=participle/gerund)
                    if (b5 != pc[1] && b5 != pc[2]) continue;
                    const std::uint8_t refl = (b12 & 0x1F) >> 4;
                    const std::uint8_t vRefl = pc[4] % 3;
                    if (vRefl != 2 && refl != vRefl) continue;
                    const std::uint8_t sub = b12 & 0x0F;
                    if (sub != 0) {
                        const bool ok7 = (sub == 7 && (pc[4] / 3) == 1);
                        const bool bitOk = ((static_cast<std::uint8_t>(pc[3] << (8 - sub))) & 0x80) != 0;
                        if (!ok7 && !bitOk) continue;
                    }
                    const int pos = (b5 >= 1 && b5 <= 0x58) ? 6 : 7;
                    std::string ebChk = endB;
                    if (refl == 1 && ebChk.size() >= 2) {
                        ebChk.resize(ebChk.size() - 2);
                        // Reflexive gerund '-шись': strip 'ши' if sub==8 (FUN_10211b40 L464897..464913)
                        if (pos == 7 && sub == 8 && ebChk.size() >= 2 &&
                            static_cast<unsigned char>(ebChk[ebChk.size() - 2]) == 0xE8 &&
                            static_cast<unsigned char>(ebChk[ebChk.size() - 1]) == 0xA8) {
                            ebChk.resize(ebChk.size() - 2);
                        }
                    }
                    std::size_t off = ReadU32(m_vv2, static_cast<std::size_t>(b5) * 4);
                    const std::size_t offEnd = (b5 < 255) ? ReadU32(m_vv2, (static_cast<std::size_t>(b5) + 1) * 4) : m_vv1.size();
                    for (int fi = 1; off < offEnd && off < m_vv1.size() && fi <= kMaxFlx[pos]; ++fi) {
                        const std::size_t l = m_vv1[off];
                        if (off + 1 + l > m_vv1.size()) break;
                        const std::string tmpl(reinterpret_cast<const char*>(m_vv1.data() + off + 1), l);
                        off += 1 + l;
                        bool matched = false;
                        const std::string mf = MatchFlxForm(tmpl, ebChk, matched);
                        if (!matched) continue;
                        const std::uint8_t tc = GetTypeChar(pos, pc[7], fi);
                        MorphAnalysis a;
                        a.pos = (pos == 6) ? MorphPos::VerbPres : MorphPos::VerbPastPart;
                        a.flxFormIdx = fi;
                        a.yoChar = (tc == '+') ? st.yoIdx : -1;
                        const int vOrd = (tc == '+') ? static_cast<int>(pc[5]) : EndingStressVowelOrd(stemLower, mf);
                        a.stressChar = VowelOrdToChar(lowerWord, vOrd);
                        out.push_back(a);
                    }
                }
            }
        }
    }
    return out;
}

bool RusvoxMorph::ResolveInContext(const std::vector<std::u32string>& phraseWords, std::size_t at,
                                   int& stressChar, std::u32string& outLetters) const {
    if (!m_loaded || at >= phraseWords.size()) return false;
    const std::u32string& w = phraseWords[at];
    const auto analyses = AnalyzeWord(w);
    if (analyses.empty()) return false;

    // Collect distinct stress candidates & check unambiguous 'ё' restoration
    std::vector<const MorphAnalysis*> valid;
    for (const auto& a : analyses) {
        if (a.stressChar >= 0 && a.stressChar < static_cast<int>(w.size())) valid.push_back(&a);
    }
    if (valid.empty()) return false;

    // Score each analysis against immediate left context (prepositions, numerals, adjectives, pronouns)
    MorphCase wantCase1 = MorphCase::Unknown, wantCase2 = MorphCase::Unknown;
    bool wantPl = false, wantSg = false, wantVerb = false;
    if (at > 0) {
        const std::u32string& prev = phraseWords[at - 1];
        PrepositionCases(prev, wantCase1, wantCase2);
        // Numerals 2/3/4 govern GenSg ('два го́рода', 'две руки́', 'три окна́')!
        if (prev == U"два" || prev == U"две" || prev == U"три" || prev == U"четыре" ||
            prev == U"оба" || prev == U"обе" || prev == U"полтора" || prev == U"полторы") {
            wantCase1 = MorphCase::Gen;
            wantSg = true;
        }
        // Personal pronouns in Nominative before a word often signal a verb ('я мо́ю', 'он пи́шет')
        if (prev == U"я" || prev == U"ты" || prev == U"он" || prev == U"она" ||
            prev == U"оно" || prev == U"мы" || prev == U"вы" || prev == U"они") {
            wantVerb = true;
        }
        // Plural/singular adjective or determiner agreement ('большие города́' vs 'большого го́рода')
        if (prev == U"все" || prev == U"эти" || prev == U"мои" || prev == U"твои" || prev == U"наши" || prev == U"ваши") {
            wantPl = true;
        } else if (wantCase1 == MorphCase::Unknown) {
            const auto prevAn = AnalyzeWord(prev);
            bool anyAdjPl = false, anyAdjSg = false;
            MorphCase adjC = MorphCase::Unknown;
            for (const auto& pa : prevAn) {
                if (pa.pos == MorphPos::AdjFull) {
                    if (pa.plural) anyAdjPl = true; else anyAdjSg = true;
                    if (adjC == MorphCase::Unknown) adjC = pa.cas;
                }
            }
            if (anyAdjPl && !anyAdjSg) wantPl = true;
            else if (anyAdjSg && !anyAdjPl) { wantSg = true; if (adjC != MorphCase::Unknown) wantCase1 = adjC; }
        }
    }

    int bestScore = -100000;
    const MorphAnalysis* best = valid[0];
    // Disambiguate high-frequency verb homograph 'стоит'/'стоят' (stand vs cost)
    const bool isStoit = (w == U"стоит" || w == U"стоят");
    bool priceCue = false;
    if (isStoit) {
        for (std::size_t k = 0; k < phraseWords.size(); ++k) {
            if (k == at) continue;
            const auto& cw = phraseWords[k];
            if (cw == U"сколько" || cw == U"дорого" || cw == U"дёшево" || cw == U"дешево" ||
                cw == U"недорого" || cw == U"дороже" || cw == U"дешевле" || cw == U"того" ||
                cw == U"рубль" || cw == U"рубля" || cw == U"рублей" || cw == U"доллар" ||
                cw == U"доллара" || cw == U"долларов" || cw == U"евро" || cw == U"копеек" ||
                (k + 1 == at && w == U"стоит" && (cw == U"не" || cw == U"ли"))) {
                priceCue = true;
                break;
            }
        }
    }
    for (const auto* a : valid) {
        int sc = 0;
        if (wantCase1 != MorphCase::Unknown) {
            if (a->cas == wantCase1) sc += 30;
            else if (wantCase2 != MorphCase::Unknown && a->cas == wantCase2) sc += 20;
            else if (a->pos == MorphPos::NounSg || a->pos == MorphPos::NounPl) sc -= 10;
        }
        if (wantPl) sc += a->plural ? 25 : -10;
        if (wantSg) sc += (!a->plural && a->pos == MorphPos::NounSg) ? 25 : -5;
        if (wantVerb) sc += (a->pos == MorphPos::VerbPres || a->pos == MorphPos::VerbPastPart) ? 18 : 0;
        if (isStoit && a->pos == MorphPos::VerbPres) {
            // 'сто́ит/сто́ят' (stressChar==2, cost/worth) vs 'стои́т/стоя́т' (stressChar==3, stand)
            if (priceCue) sc += (a->stressChar == 2) ? 25 : 0;
            else sc += (a->stressChar == 3) ? 25 : 0;
        }
        // Default preference when unconstrained: Nominative noun/direct entry beats rare verb homograph
        // (e.g. 'Как дела́?' NounPl Nom over obscure past verb 'де́ла', while 'она де́ла' still gets wantVerb +18)
        if (wantCase1 == MorphCase::Unknown && !wantPl && !wantSg) {
            if (a->pos == MorphPos::Direct) sc += 6;
            if (a->cas == MorphCase::Nom) sc += 5;
            if (a->pos == MorphPos::VerbPres) sc += 3;
            if (a->cas == MorphCase::Acc) sc += 2;
        }
        if (sc > bestScore) { bestScore = sc; best = a; }
    }

    stressChar = best->stressChar;
    outLetters = w;

    // Safe 'ё' restoration: restore 'ё' only if the user wrote 'е', the chosen parse has yoChar == stressChar,
    // AND no competing parse with the same highest-tier meaning lacks 'ё' (protects 'все'/'всё', 'небо'/'нёбо', 'села'/'сёла').
    if (best->yoChar >= 0 && best->yoChar < static_cast<int>(outLetters.size()) &&
        outLetters[static_cast<std::size_t>(best->yoChar)] == U'е') {
        bool allHaveSameYo = true;
        for (const auto* a : valid) {
            if (a->yoChar != best->yoChar) { allHaveSameYo = false; break; }
        }
        if (allHaveSameYo) {
            outLetters[static_cast<std::size_t>(best->yoChar)] = U'ё';
            stressChar = best->yoChar;
        }
    }
    return true;
}

bool RusvoxMorph::LookupTransfer(const std::u32string& lowerWord, const std::u32string& lowerNext,
                                 TransferRule& out) const {
    if (!m_loaded) return false;
    auto it = m_tr.find(lowerWord);
    if (it == m_tr.end()) return false;
    // Exact next-word conditional rule takes priority (e.g. 'без вести' -> 'бе<з вести')
    if (!lowerNext.empty()) {
        for (const auto& e : it->second) {
            if (e.nextWord == lowerNext) { out = e.rule; return true; }
        }
    }
    for (const auto& e : it->second) {
        if (e.nextWord.empty()) { out = e.rule; return true; }
    }
    return false;
}

bool RusvoxMorph::InferNounGrammar(const std::u32string& lowerNoun, const std::u32string& lowerPrev,
                                   MorphCase& cas, MorphGender& gender, bool& animate, bool& plural) const {
    cas = MorphCase::Unknown;
    gender = MorphGender::Unknown;
    animate = false;
    plural = false;
    if (!m_loaded || lowerNoun.empty()) return false;

    const auto analyses = AnalyzeWord(lowerNoun);
    MorphCase p1 = MorphCase::Unknown, p2 = MorphCase::Unknown;
    if (!lowerPrev.empty()) PrepositionCases(lowerPrev, p1, p2);

    const MorphAnalysis* best = nullptr;
    int bestScore = -1000;
    for (const auto& a : analyses) {
        if (a.pos != MorphPos::NounSg && a.pos != MorphPos::NounPl) continue;
        int sc = 0;
        if (p1 != MorphCase::Unknown) {
            if (a.cas == p1) sc += 40;
            else if (p2 != MorphCase::Unknown && a.cas == p2) sc += 25;
            else sc -= 20;
        } else {
            if (a.cas == MorphCase::Nom) sc += 10;
            else if (a.cas == MorphCase::Gen) sc += 8;
            else if (a.cas == MorphCase::Acc) sc += 6;
            else if (a.cas == MorphCase::Ins) sc += 5;
            else if (a.cas == MorphCase::Dat) sc += 4;
            else if (a.cas == MorphCase::Prep) sc += 4;
        }
        // Prefer standard case over rare Gen2/Prep2 unless prep matches
        if (a.pos == MorphPos::NounSg && (a.flxFormIdx == 3 || a.flxFormIdx == 8)) sc -= 2;
        if (sc > bestScore) { bestScore = sc; best = &a; }
    }
    if (!best) return false;
    cas = best->cas;
    gender = best->gender;
    animate = best->animate;
    plural = best->plural;
    return true;
}

std::u32string RusvoxMorph::DigitUnit(int digit, int rusvoxCaseSlot, int genderAnimSlot) const {
    if (!m_loaded || digit < 0 || digit > 9 || rusvoxCaseSlot < 0 || rusvoxCaseSlot > 14 ||
        genderAnimSlot < 0 || genderAnimSlot > 8) return {};
    const std::size_t idx = static_cast<std::size_t>(genderAnimSlot + (rusvoxCaseSlot + digit * 15) * 9);
    if ((idx + 1) * 21 > m_dig1.size()) return {};
    std::string raw;
    for (std::size_t k = 0; k < 21 && m_dig1[idx * 21 + k] != 0; ++k)
        raw.push_back(static_cast<char>(m_dig1[idx * 21 + k]));
    return FromCp866(raw);
}

std::u32string RusvoxMorph::DigitTen(int tenDigit, int rusvoxCaseSlot) const {
    if (!m_loaded || tenDigit < 2 || tenDigit > 9 || rusvoxCaseSlot < 0 || rusvoxCaseSlot > 14) return {};
    const std::size_t idx = static_cast<std::size_t>(rusvoxCaseSlot + tenDigit * 15);
    if ((idx + 1) * 21 > m_dig2.size()) return {};
    std::string raw;
    for (std::size_t k = 0; k < 21 && m_dig2[idx * 21 + k] != 0; ++k)
        raw.push_back(static_cast<char>(m_dig2[idx * 21 + k]));
    return FromCp866(raw);
}

std::u32string RusvoxMorph::DigitHundred(int hunDigit, int rusvoxCaseSlot) const {
    if (!m_loaded || hunDigit < 1 || hunDigit > 9 || rusvoxCaseSlot < 0 || rusvoxCaseSlot > 14) return {};
    const std::size_t idx = static_cast<std::size_t>(rusvoxCaseSlot + hunDigit * 15);
    if ((idx + 1) * 21 > m_dig3.size()) return {};
    std::string raw;
    for (std::size_t k = 0; k < 21 && m_dig3[idx * 21 + k] != 0; ++k)
        raw.push_back(static_cast<char>(m_dig3[idx * 21 + k]));
    return FromCp866(raw);
}

std::u32string RusvoxMorph::DigitTeen(int teenVal, int rusvoxCaseSlot) const {
    if (!m_loaded || teenVal < 10 || teenVal > 19 || rusvoxCaseSlot < 0 || rusvoxCaseSlot > 14) return {};
    // In digit4.ini (FUN_101a0a30: (p3 + p2*15)*21): slot 10..19 holds 'десять'..'девятнадцать'
    const std::size_t idx = static_cast<std::size_t>(rusvoxCaseSlot + teenVal * 15);
    if ((idx + 1) * 21 > m_dig4.size()) return {};
    std::string raw;
    for (std::size_t k = 0; k < 21 && m_dig4[idx * 21 + k] != 0; ++k)
        raw.push_back(static_cast<char>(m_dig4[idx * 21 + k]));
    return FromCp866(raw);
}

} // namespace ntts
