#include "synth.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ntts {
namespace {

constexpr double kPi = 3.14159265358979323846;

int P(const char* l) { return PhoneByLabel(l); }

std::vector<int> Alts(int ph) {
    const std::string l = PhoneLabels()[static_cast<std::size_t>(ph)];
    auto v = [](std::initializer_list<const char*> xs) {
        std::vector<int> r;
        for (auto x : xs) r.push_back(PhoneByLabel(x));
        return r;
    };
    if (l == "a0") return v({"a1", "a3", "o0", "A0"});
    if (l == "a1") return v({"a0", "a3", "a5", "a4"});
    if (l == "a3") return v({"a1", "a5", "a4", "a0", "y4"});
    if (l == "a4") return v({"a5", "a3", "a1", "a0"});
    if (l == "a5") return v({"a4", "a3", "a1", "a0", "y4"});
    if (l == "A0") return v({"a0", "E0", "A1"});
    if (l == "A1") return v({"A0", "a0", "a5", "a4", "E4", "i4", "i0"});
    if (l == "u0") return v({"u1", "u4", "U0"});
    if (l == "u1") return v({"u4", "u0", "U4"});
    if (l == "u4") return v({"u1", "u0", "U4"});
    if (l == "U0") return v({"u0", "U4", "u1"});
    if (l == "U4") return v({"u4", "U0", "u0", "u1"});
    if (l == "i0") return v({"i1", "i4", "y0"});
    if (l == "i1") return v({"i4", "i0", "y1", "E4"});
    if (l == "i4") return v({"i1", "i0", "y4", "E4"});
    if (l == "y0") return v({"y1", "y4", "i0"});
    if (l == "y1") return v({"y4", "y0", "i1", "i0"});
    if (l == "y4") return v({"y1", "y0", "i4", "i0", "a5"});
    if (l == "o0") return v({"o1", "a0", "O0"});
    if (l == "o1") return v({"o0", "a1", "a0"});
    if (l == "O0") return v({"o0", "E0"});
    if (l == "e0") return v({"e4", "E0"});
    if (l == "e4") return v({"e0", "E4", "y4", "i4", "i0"});
    if (l == "E0") return v({"e0", "E4", "i0"});
    if (l == "E4") return v({"e4", "e0", "i4", "E0", "i0"});
    if (l == "C ") return v({"c ", "z "});
    if (l == "CH") return v({"ch", "zh"});
    if (l == "SC") return v({"sc", "zh"});
    if (l == "X ") return v({"x ", "g "});
    if (l == "sc") return v({"sh", "ch"});
    if (l == "j ") return v({"i4"});
    std::vector<int> r;
    if (HardPhone(ph) != ph) r.push_back(HardPhone(ph));
    if (SoftPhone(ph) != ph) r.push_back(SoftPhone(ph));
    if (VoicedPhone(ph) != ph) r.push_back(VoicedPhone(ph));
    if (DevoicedPhone(ph) != ph) r.push_back(DevoicedPhone(ph));
    const int alt = HardPhone(ph) != ph ? HardPhone(ph) : SoftPhone(ph);
    if (VoicedPhone(alt) != alt) r.push_back(VoicedPhone(alt));
    if (DevoicedPhone(alt) != alt) r.push_back(DevoicedPhone(alt));
    return r;
}

struct SrcFrame {
    const Unit* unit;
    int frame;          // index in unit->frames
    int phone;          // phone index in the phrase
    double gain0, gain1;// unit gain at start/end (energy smoothing)
};

double EdgeRms(const UnitDatabase& db, const Unit& u, bool atEnd) {
    const std::int16_t* s = db.Samples(u);
    const int win = std::max(160, static_cast<int>(std::lround(db.SampleRate() * 0.020)));
    const int n = std::min<int>(win, u.length);
    const int from = atEnd ? u.length - n : 0;
    double e = 0;
    for (int i = 0; i < n; ++i) e += static_cast<double>(s[from + i]) * s[from + i];
    return std::sqrt(e / std::max(1, n));
}

// Sample accessor with periodic (voiced) or mirrored (unvoiced) extension so
// grains near unit edges never read a neighbouring recording.
inline double Sample(const std::int16_t* s, int len, int idx, int perFirst, int perLast) {
    if (idx >= 0 && idx < len) return s[idx];
    if (idx < 0) {
        if (perFirst > 0) { while (idx < 0) idx += perFirst; }
        else idx = -idx;
    } else {
        if (perLast > 0) { while (idx >= len) idx -= perLast; }
        else idx = 2 * len - 2 - idx;
    }
    idx = std::clamp(idx, 0, len - 1);
    return s[idx];
}

struct F0Track {
    std::vector<std::pair<double, double>> pts;
    double At(double t) const {
        if (pts.empty()) return 100.0;
        if (t <= pts.front().first) return pts.front().second;
        if (t >= pts.back().first) return pts.back().second;
        auto it = std::upper_bound(pts.begin(), pts.end(), std::make_pair(t, -1e9));
        const auto& b = *it;
        const auto& a = *(it - 1);
        const double span = b.first - a.first;
        if (span <= 1e-9) return b.second;
        return a.second + (b.second - a.second) * (t - a.first) / span;
    }
};

// Exact ELAN rusvox tables extracted from nicolai16.dat:
// 1. duration.par (SLOT0+0x2DA38): intrinsic phoneme durations in ms, indexed by the 66 DSC phone IDs.
//    (# = 50 ms from FUN_101a1dd0, u4 = 60 ms matching u1=60/U4=65)
constexpr double kDurationParMs[66] = {
    /*  0 #  */  50, /*  1 p  */  80, /*  2 p' */  70, /*  3 b  */  75, /*  4 b' */  60,
    /*  5 m  */  70, /*  6 m' */  65, /*  7 f  */  95, /*  8 f' */ 100, /*  9 v  */  60,
    /* 10 v' */  55, /* 11 t  */  80, /* 12 t' */ 100, /* 13 d  */  70, /* 14 d' */  90,
    /* 15 n  */  75, /* 16 n' */  70, /* 17 s  */ 100, /* 18 s' */ 115, /* 19 z  */ 100,
    /* 20 z' */ 110, /* 21 sh */ 110, /* 22 zh */ 110, /* 23 c  */ 100, /* 24 sc */ 150,
    /* 25 ch */ 130, /* 26 l  */  60, /* 27 l' */  75, /* 28 r  */  80, /* 29 r' */  50,
    /* 30 j  */  50, /* 31 k  */ 100, /* 32 k' */  90, /* 33 g  */  60, /* 34 g' */  65,
    /* 35 x  */ 100, /* 36 x' */ 105, /* 37 C  */ 110, /* 38 CH */ 120, /* 39 SC */ 140,
    /* 40 X  */  80, /* 41 a0 */ 100, /* 42 a1 */  65, /* 43 a3 */  50, /* 44 a4 */  55,
    /* 45 a5 */  45, /* 46 A0 */ 110, /* 47 A1 */  70, /* 48 u0 */  95, /* 49 u1 */  60,
    /* 50 u4 */  60, /* 51 U0 */  95, /* 52 U4 */  65, /* 53 i0 */  95, /* 54 i1 */  55,
    /* 55 i4 */  60, /* 56 y0 */  95, /* 57 y1 */  50, /* 58 y4 */  55, /* 59 o0 */  90,
    /* 60 o1 */  60, /* 61 O0 */  90, /* 62 e0 */  90, /* 63 e4 */  55, /* 64 E0 */ 105,
    /* 65 E4 */  60,
};

// 2. voix.dsc Nicolai entry (SLOT1+0x1E314, +0x230 = 85 -> FUN_100591ED: dur_scale = 100/85 = 1.17647)
constexpr double kVoixDurScale = 100.0 / 85.0;

// 3. physical.int (SLOT0+0x50688): F0 contour, stressed-vowel lengthening, & energy per intonation type (IK 1..13).
struct RusvoxIk {
    int id;
    int startShort, startLong, end;
    int gtFirst[3]; // first '>' secondary-stressed vowel (tr_file1.lst)
    int ltFirst[3]; // first '<' stressed vowel (pt1, pt2, pt3)
    int gtMid[3];   // subsequent '>' secondary-stressed vowels
    int ltMid[3];   // subsequent '<' stressed vowels
    int gtLast[3];  // phrase-final '>' secondary-stressed vowel
    int nuc[3];     // nuclear '<<' stressed vowel
    int lenShortSec, lenShortEmph, lenShortNuc, lenShortLast; // Len_A (<=2 stresses): '>', '<<<', '<<', last-word bonus %
    int lenLongSec, lenLongEmph, lenLongNuc, lenLongLast;     // Len_B (>2 stresses):  '>', '<<<', '<<', last-word bonus %
    int en[4];      // physical.int +0x0d..+0x10 En weights: '>', '<', '<<', '<<<'
    bool holdPost;  // FUN_10226cf0 L480800: post-nuclear vowels hold nuclear final F0 (IK 4, 5, 8, 13)
    bool shiftPost; // FUN_10214f40 L467057: IK 3 shifts post-nuclear vowels by (nucEnd - decl)
};
constexpr RusvoxIk kIk1  = { 1, 10, 20, -20, { 15,  15,  15}, { 15,  13,  10}, { 10,  10,  10}, { 15,  13,  10}, {-10, -10, -10}, {-20, -20, -20}, -30, 20, 30, 10,  -8, 17, 26, 8, {70, 80,  90, 100}, false, false}; // '.' / ';'
constexpr RusvoxIk kIk2  = { 2, 20, 30, -20, { 15,  15,  15}, { 25,  25,  25}, { 10,  10,  10}, { 20,  20,  20}, {-10, -10, -10}, {  0, -10, -20}, -10, 20, 30, 10,  -8, 17, 26, 8, {70, 80,  90, 100}, false, false}; // emph '.'
constexpr RusvoxIk kIk3  = { 3, 40, 25, -20, { 20,  20,  20}, { 10,  10,  10}, { -5,  -5,  -5}, {  0,   0,  -5}, { -5,  -5,  -5}, {-20, -20, -20}, -10, 20, 20,  5,  -8, 17, 17, 4, {70, 80, 100, 100}, false, true }; // wh-'?'
constexpr RusvoxIk kIk4  = { 4, 60, 60, -10, { 10,  10,  10}, {  0, -20, -40}, { 10,  10,  10}, { 20,  20,  20}, { 10,  10,  10}, {  0, -20, -40}, -10, 20, 50, 10,  -8, 17, 17, 8, {80, 90, 100, 100}, true,  false}; // '!'
constexpr RusvoxIk kIk5  = { 5, 40, 40, -10, { -5,  -5,  -5}, {-10, -10, -10}, { -5,  -5,  -5}, {-10, -10, -10}, { -5,  -5,  -5}, {-30, -30, -30}, -10, 20, 20, 10,  -8, 17, 17, 8, {70, 80, 100, 100}, true,  false}; // emph/wh-'!'
constexpr RusvoxIk kIk6  = { 6, 10, 20, -20, { 15,  15,  15}, { 15,  13,  10}, { 10,  10,  10}, { 15,  13,  10}, {-10, -10, -10}, {-10, -10, -10}, -30, 30, 40, 10,  -8, 17, 36, 8, {70, 80,  90, 100}, false, false}; // '...'
constexpr RusvoxIk kIk7  = { 7,  0,  0,   0, {-10, -10, -10}, {-15, -15, -15}, {-10, -10, -10}, {-15, -15, -15}, {-10, -10, -10}, { 40,  60,  60}, -10, 20, 20,  5,  -8, 17, 17, 4, {70, 80,  90, 100}, false, false}; // 'ли' '?'
constexpr RusvoxIk kIk8  = { 8,  0,  0,   0, { 10,  10,  10}, { 15,  15,  15}, { 10,  10,  10}, { 15,  15,  15}, { 10,  10,  10}, { 20, 100, 100}, -10, 20, 20, 10,  -8, 17, 17, 8, {70, 80, 100, 100}, true,  false}; // yes/no '?'
constexpr RusvoxIk kIk9  = { 9, 20, 30, -20, { 15,  15,  15}, { 25,  25,  25}, { 10,  10,  10}, { 20,  20,  20}, {-10, -10, -10}, {-20, -20, -20}, -10, 20, 30, 10,  -8, 17, 26, 8, {70, 80,  90, 100}, false, false}; // fall ','
constexpr RusvoxIk kIk10 = {10, 20, 30, -20, { 15,  15,  15}, { 25,  25,  25}, { 10,  10,  10}, { 20,  20,  20}, {-10, -10, -10}, {-10, -10, -10}, -10, 20, 20,  8,  -8, 17, 17, 6, {70, 80, 100, 100}, false, false}; // ':' / ')'
constexpr RusvoxIk kIk11 = {11, 20, 30, -30, { 15,  15,  15}, { 20,  20,  20}, {-10, -10, -10}, {-15, -15, -15}, { 10,  10,  10}, { 40,  70,  70}, -10, 20, 30,  5,  -8, 17, 26, 4, {80, 85,  95, 100}, false, false}; // enum ','
constexpr RusvoxIk kIk12 = {12, 20, 30, -20, { 15,  15,  15}, { 20,  20,  20}, {-10, -10, -10}, {-15, -15, -15}, { 10,  10,  10}, { 20,  50,  50}, -10, 20, 30,  5,  -8,-20, 26, 4, {80, 85,  95, 100}, false, false}; // ',' / '('
constexpr RusvoxIk kIk13 = {13, 20, 30, -30, { 15,  15,  15}, { 20,  20,  20}, {-10, -10, -10}, {-15, -15, -15}, { 10,  10,  10}, { 20,  40,  50}, -10, 20, 30,  5,  -8, 17, 26, 4, {80, 85,  95, 100}, true,  false}; // auto syntagma

bool IsSonorantNMLR(int p) {
    // DAT_1075fc08 = "НМЛР" (m, m', n, n', l, l', r, r')
    return p == 5 || p == 6 || p == 15 || p == 16 || p == 26 || p == 27 || p == 28 || p == 29;
}
bool IsRPhone(int p) { return p == 28 || p == 29; }
bool IsUPhone(int p) { return p == 48 || p == 49 || p == 50 || p == 51 || p == 52; }
bool IsIPhone(int p) { return p == 53 || p == 54 || p == 55; }
bool IsJPhone(int p) { return p == 30; }

} // namespace

void Synthesizer::Repair(std::vector<PhoneInfo>& ph, SynthStats& stats) const {
    for (std::size_t i = 0; i + 1 < ph.size(); ++i) {
        if (m_db.Has(ph[i].ph, ph[i + 1].ph)) continue;
        bool fixed = false;
        const bool lastPair = i + 2 >= ph.size();
        if (ph[i + 1].ph != 0) {
            for (int alt : Alts(ph[i + 1].ph))
                if (m_db.Has(ph[i].ph, alt) && (lastPair || m_db.Has(alt, ph[i + 2].ph))) { ph[i + 1].ph = alt; fixed = true; break; }
        }
        if (!fixed && i > 0 && ph[i].ph != 0) {
            for (int alt : Alts(ph[i].ph))
                if (m_db.Has(ph[i - 1].ph, alt) && m_db.Has(alt, ph[i + 1].ph)) { ph[i].ph = alt; fixed = true; break; }
        }
        if (!fixed && ph[i + 1].ph != 0) {
            for (int alt : Alts(ph[i + 1].ph))
                if (m_db.Has(ph[i].ph, alt)) { ph[i + 1].ph = alt; fixed = true; break; }
        }
        if (!fixed && ph[i + 1].ph == 0 && ph[i].ph != 0) {
            for (int alt : Alts(ph[i].ph)) {
                if (m_db.Has(alt, 0) && (i == 0 || m_db.Has(ph[i - 1].ph, alt))) {
                    ph[i].ph = alt; fixed = true; break;
                }
            }
        }
        if (fixed) { ++stats.substitutions; continue; }
        if (ph[i].ph != 0 && ph[i + 1].ph != 0 && m_db.Has(ph[i].ph, 0) && m_db.Has(0, ph[i + 1].ph)) {
            PhoneInfo pause{0, -2};
            ph.insert(ph.begin() + static_cast<long>(i + 1), pause);
            ++stats.insertedPauses;
            continue;
        }
        // last resort: remove an unrepairable phone (prefer dropping ph[i] if right side is already #)
        if (ph[i + 1].ph == 0 && ph[i].ph != 0) {
            ph.erase(ph.begin() + static_cast<long>(i));
            if (i > 0) --i;
            ++stats.insertedPauses;
            continue;
        }
        ph[i + 1].ph = 0;
        ph[i + 1].word = -2;
        ++stats.insertedPauses;
    }
    // Collapse any adjacent duplicate silences (# #) created by last-resort drops
    for (std::size_t i = 0; i + 1 < ph.size();) {
        if (ph[i].ph == 0 && ph[i + 1].ph == 0) ph.erase(ph.begin() + static_cast<long>(i + 1));
        else ++i;
    }
}

void Synthesizer::RenderPhrase(const PhraseSpec& spec, const SynthParams& prm,
                               std::vector<float>& pcm, SynthStats& stats, std::string* trace) const {
    std::vector<PhoneInfo> ph = spec.phones;
    Repair(ph, stats);
    const std::size_t n = ph.size();
    if (n < 2) return;
    const double sr = static_cast<double>(m_db.SampleRate());
    const double rate = std::clamp(prm.rate * kTempoCalibration, 0.3, 5.0);

    std::vector<const Unit*> units(n - 1);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        units[i] = m_db.Find(ph[i].ph, ph[i + 1].ph);
        if (!units[i]) return;  // defensive guard: never dereference null
    }
    stats.units += n - 1;

    auto half = [](const Unit* u, bool right) {
        double s = 0;
        for (int j = 0; j < static_cast<int>(u->frames.size()); ++j)
            if ((j >= u->boundary) == right) s += u->frames[static_cast<std::size_t>(j)].len;
        return s;
    };

    // ---- durations ----
    int lastWord = -1, nucleus = -1, emphIdx = -1;
    for (std::size_t i = 0; i < n; ++i) if (ph[i].word >= 0) lastWord = std::max(lastWord, ph[i].word);
    const bool question = spec.end == BreakKind::Question;
    // Allow focusWord to shift nucleus for wh-questions, 'ли' questions, and de-accented final pronouns (DAT_1075cf80)
    const int accentWord = (spec.focusWord >= 0) ? spec.focusWord : lastWord;
    for (std::size_t i = 0; i < n; ++i) {
        if ((ph[i].stressed || (spec.focusWord >= 0 && ph[i].secondary)) && ph[i].word == accentWord)
            nucleus = static_cast<int>(i);
        if (ph[i].stressed && spec.emphWord >= 0 && ph[i].word == spec.emphWord) emphIdx = static_cast<int>(i);
    }
    // Exact FUN_10214f40 LAB_102150ed: prefer last primary '<' stress; if phrase has only '>' secondary stresses, promote first '>'!
    if (nucleus < 0)
        for (std::size_t i = 0; i < n; ++i) if (ph[i].stressed) nucleus = static_cast<int>(i);
    if (nucleus < 0)
        for (std::size_t i = 0; i < n; ++i) if (ph[i].secondary) { nucleus = static_cast<int>(i); break; }
    int lastStressed = -1, lastVowel = -1;
    for (std::size_t i = 0; i < n; ++i) {
        if (ph[i].stressed || ph[i].secondary) lastStressed = static_cast<int>(i);
        if (IsVowelPhone(ph[i].ph)) lastVowel = static_cast<int>(i);
    }

    const bool isSmile = (spec.end == BreakKind::Smile || spec.end == BreakKind::SmileStrong);
    const bool isSad = (spec.end == BreakKind::Sad || spec.end == BreakKind::SadStrong);
    const bool isTilde = (spec.end == BreakKind::Tilde || spec.end == BreakKind::TildeStrong);
    const bool classic = (prm.prosodyStyle == ProsodyStyle::Classic);
    const bool whQ = question && spec.focusWord >= 0 && spec.ikHint != 7;
    const bool hasPostNuclear = (nucleus >= 0 && lastVowel > nucleus);
    const double userRate = std::clamp(prm.rate, 0.25, 5.0);
    const double R = std::max(prm.intonation, 0.0);
    const double A = std::max(prm.accent, 0.0);

    // Precompute vowel list & classic IK contour percentages (needed by both FUN_101a2310 duration
    // scaling and F0Track placement in Classic mode).
    const RusvoxIk* ik = &kIk1;
    if (spec.ikHint > 0) {
        switch (spec.ikHint) {
            case 2:  ik = &kIk2;  break;
            case 3:  ik = &kIk3;  break;
            case 4:  ik = &kIk4;  break;
            case 5:  ik = &kIk5;  break;
            case 6:  ik = &kIk6;  break;
            case 7:  ik = &kIk7;  break;
            case 8:  ik = &kIk8;  break;
            case 9:  ik = &kIk9;  break;
            case 10: ik = &kIk10; break;
            case 11: ik = &kIk11; break;
            case 12: ik = &kIk12; break;
            case 13: ik = &kIk13; break;
            default: ik = &kIk1;  break;
        }
    } else {
        switch (spec.end) {
            case BreakKind::Final:
            case BreakKind::Semicolon:  ik = &kIk1;  break;
            case BreakKind::Colon:
            case BreakKind::CloseParen: ik = &kIk10; break;
            case BreakKind::Exclaim:    ik = &kIk4;  break;
            case BreakKind::Ellipsis:   ik = &kIk6;  break;
            case BreakKind::Question:   ik = whQ ? &kIk3 : &kIk8; break;
            default:                    ik = &kIk12; break;
        }
    }
    std::vector<int> vPhones;
    std::vector<int> phoneVowelIdx(n, -1);
    int nAccents = 0;
    int nNonSil = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (ph[i].ph != 0) ++nNonSil;
        if (!IsVowelPhone(ph[i].ph)) continue;
        phoneVowelIdx[i] = static_cast<int>(vPhones.size());
        vPhones.push_back(static_cast<int>(i));
        // FUN_10214f40 L466984: local_22c counts both '<' and '>' accented words
        if (ph[i].stressed || ph[i].secondary) ++nAccents;
    }
    const int nV = static_cast<int>(vPhones.size());
    struct ClassicVowelF0 { double t1 = 0, t2 = 0, t3 = 0; bool linear = true; bool hold = false; };
    std::vector<ClassicVowelF0> classicF0(static_cast<std::size_t>(std::max(nV, 0)));
    double classicStartPct = 0.0;
    {
        // FUN_10214f40 (0x10214F6E..0x10214F93):
        //   cVar9 = ftol(wordstr[+0x84] * 0.5 - wordstr[+0x84]) = ftol(20.0 * 0.5 - 20.0) = -10
        // wordstr.par +0x60 = 2.0 stresses threshold
        classicStartPct = static_cast<double>((nAccents <= 2) ? ik->startShort : ik->startLong) - 10.0;
        const double startPct = classicStartPct;
        const double endPct = static_cast<double>(ik->end);
        auto declAt = [&](int vi) -> double {
            if (nV <= 1) return startPct;
            return startPct + (endPct - startPct) * static_cast<double>(vi) / static_cast<double>(nV - 1);
        };
        bool seenLt = false;
        bool seenGt = false;
        bool hasHold = false;
        double holdPct = 0.0;
        double postShift = 0.0;
        for (int vi = 0; vi < nV; ++vi) {
            const int ii = vPhones[static_cast<std::size_t>(vi)];
            const double decl = declAt(vi);
            auto& cf = classicF0[static_cast<std::size_t>(vi)];
            if (ii == nucleus) {
                cf.t1 = decl + ik->nuc[0];
                cf.t2 = decl + ik->nuc[1];
                cf.t3 = decl + ik->nuc[2];
                // FUN_10226cf0 L480764-480789: equal steps collapse to a single endpoint target
                cf.linear = std::abs((cf.t2 - cf.t1) - (cf.t3 - cf.t2)) < 0.5;
                if (ik->holdPost) { hasHold = true; holdPct = cf.t3; }
                if (ik->shiftPost) { postShift = cf.t3 - decl; }
            } else if (nucleus >= 0 && ii > nucleus) {
                const double t = hasHold ? holdPct : (decl + postShift);
                cf.t1 = cf.t2 = cf.t3 = t;
                cf.linear = true;
                cf.hold = hasHold;
            } else if (ph[static_cast<std::size_t>(ii)].stressed) {
                const int* pat = seenLt ? ik->ltMid : ik->ltFirst;
                seenLt = true;
                cf.t1 = decl + pat[0] * A;
                cf.t2 = decl + pat[1] * A;
                cf.t3 = decl + pat[2] * A;
                cf.linear = std::abs((cf.t2 - cf.t1) - (cf.t3 - cf.t2)) < 0.5;
            } else if (ph[static_cast<std::size_t>(ii)].secondary) {
                // Exact FUN_10214f40 L467231..467289: secondary '>' stress contour (gtFirst / gtMid / gtLast)
                const int* pat = (vi == nV - 1) ? ik->gtLast : (seenGt ? ik->gtMid : ik->gtFirst);
                seenGt = true;
                cf.t1 = decl + pat[0] * A;
                cf.t2 = decl + pat[1] * A;
                cf.t3 = decl + pat[2] * A;
                cf.linear = std::abs((cf.t2 - cf.t1) - (cf.t3 - cf.t2)) < 0.5;
            } else {
                cf.t1 = cf.t2 = cf.t3 = decl;
                cf.linear = true;
            }
        }
    }

    std::vector<double> nat(n, 0.0), target(n, 0.0), scale(n, 1.0);
    int curSyllableVi = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) nat[i] += half(units[i - 1], true);
        if (i + 1 < n) nat[i] += half(units[i], false);
        const int p = ph[i].ph;
        const int ii = static_cast<int>(i);
        if (phoneVowelIdx[i] >= 0) curSyllableVi = phoneVowelIdx[i];

        // Exact ELAN rusvox duration model (shared by Classic and Modern so rhythm & cadence stay authentic):
        //   duration.par (66 DSC phones) * physical.int Len_A/B * wordstr.par rules
        //   * FUN_101a2310 F0-factor [0.90..1.00] * voix.dsc (100/85 = 1.17647) / prm.rate
        double t = 0.0;
        if (p == 0) {
            const double capMs = (i == 0) ? 45.0 : (i + 1 == n) ? (50.0 * kVoixDurScale / userRate) : 22.0;
            t = std::min(nat[i], capMs * 0.001 * sr);
        } else {
            double durMs = (p >= 0 && p < 66) ? kDurationParMs[p] : 70.0;
            const int prevP = (i > 0) ? ph[i - 1].ph : 0;
            const int nextP = (i + 1 < n) ? ph[i + 1].ph : 0;
            const bool prevCons = (prevP != 0 && !IsVowelPhone(prevP));
            const bool nextCons = (nextP != 0 && !IsVowelPhone(nextP));

            if (IsVowelPhone(p)) {
                // physical.int Len_A (<=2 accents) / Len_B (>2 accents) on nuclear '<<', emphatic '<<<', & secondary '>' vowels
                if ((ph[i].stressed || ph[i].secondary) && ii == nucleus) {
                    if (isSmile || isSad || isTilde) {
                        if (spec.end == BreakKind::Smile) durMs *= 1.22;
                        else if (spec.end == BreakKind::SmileStrong) durMs *= 1.32;
                        else if (spec.end == BreakKind::Sad) durMs *= 1.45;
                        else if (spec.end == BreakKind::SadStrong) durMs *= 1.65;
                        else if (spec.end == BreakKind::Tilde) durMs *= 1.75;
                        else if (spec.end == BreakKind::TildeStrong) durMs *= 2.25;
                    } else {
                        const bool shortPhrase = (nAccents <= 2);
                        const bool isLastSyl = (ii == lastVowel);
                        const int nucPct = shortPhrase ? ik->lenShortNuc : ik->lenLongNuc;
                        const int lastPct = isLastSyl ? (shortPhrase ? ik->lenShortLast : ik->lenLongLast) : 0;
                        durMs *= (1.0 + 0.01 * (nucPct + lastPct));
                        // FUN_10226cf0 L480739 DAT_1075fc10: interjections before punctuation lengthen nuclear vowel
                        if (spec.interjectionEnd) durMs *= 1.18;
                    }
                } else if (ph[i].stressed && ii == emphIdx && !(isSmile || isSad || isTilde)) {
                    const bool shortPhrase = (nAccents <= 2);
                    const int emphPct = shortPhrase ? ik->lenShortEmph : ik->lenLongEmph;
                    durMs *= (1.0 + 0.01 * emphPct);
                } else if (ph[i].secondary && !(isSmile || isSad || isTilde)) {
                    // physical.int Len_A[0] / Len_B[0]: secondary-stressed '>' function words are slightly shorter
                    const bool shortPhrase = (nAccents <= 2);
                    const int secPct = shortPhrase ? ik->lenShortSec : ik->lenLongSec;
                    durMs *= std::max(0.70, 1.0 + 0.01 * secPct);
                } else if (!ph[i].stressed && ii == lastVowel && (isTilde || isSad || isSmile)) {
                    if (spec.end == BreakKind::Tilde) durMs *= 1.65;
                    else if (spec.end == BreakKind::TildeStrong) durMs *= 2.15;
                    else if (spec.end == BreakKind::Sad) durMs *= 1.35;
                    else if (spec.end == BreakKind::SadStrong) durMs *= 1.55;
                    else if (isSmile) durMs *= 1.15;
                }
                // FUN_10226cf0 0x10227136: closed syllable before non-sonorant consonant (not НМЛР) -> * 0.97
                if (nextCons && !IsSonorantNMLR(nextP)) durMs *= 0.97;
                // FUN_10226cf0 0x102271B6..1022721A: ий (*1.20), уйу (*0.80)
                if (IsIPhone(p) && IsJPhone(nextP)) durMs *= 1.20;
                if (IsUPhone(p) && IsJPhone(nextP) && (i + 2 < n && IsUPhone(ph[i + 2].ph))) durMs *= 0.80;
                if (IsUPhone(p) && IsJPhone(prevP) && (i >= 2 && IsUPhone(ph[i - 2].ph))) durMs *= 0.80;
            } else {
                // FUN_10226cf0 0x1022755F..10227586: consonant cluster -> * wordstr[+0x38] (0.80)
                if (prevCons || nextCons) durMs *= 0.80;
                // FUN_10226cf0 0x1022759C..102275AC: adjacent to 'r'/'r'' -> * wordstr[+0x58] (0.90)
                if (IsRPhone(prevP) || IsRPhone(nextP)) durMs *= 0.90;
                // FUN_10226cf0 0x102275BF..102275D9: 'j' between two 'u' -> * wordstr[+0x68] (0.25)
                if (IsJPhone(p) && IsUPhone(prevP) && IsUPhone(nextP)) durMs *= 0.25;
            }

            // FUN_10226cf0 0x10227125 / 0x1022751E: phrase > 5 phones tempo ramp (0.90 -> 0.85 -> 1.00) * 0.99
            if (nNonSil > 5 && n > 2) {
                const double pos = static_cast<double>(i) / static_cast<double>(n - 1);
                const double wRamp = (pos <= 0.5) ? (0.90 - 0.10 * pos) : (0.85 + 0.30 * (pos - 0.5));
                durMs *= wRamp * 0.99;
            }

            // FUN_101a1dd0 -> FUN_101a2310: F0-dependent duration factor clamp(F0 / BaseF0, 0.90, 1.00)
            if (!(isSmile || isSad || isTilde) && nV > 0 && curSyllableVi < nV) {
                const double f0Pct = classicF0[static_cast<std::size_t>(curSyllableVi)].t3;
                const double f0Ratio = std::clamp(1.0 + 0.01 * f0Pct * 0.95 * R, 0.90, 1.00);
                durMs *= f0Ratio;
            }

            t = (durMs * kVoixDurScale / userRate) * 0.001 * sr;
            // Preserve minimal physical body so very short clustered stops/taps stay crisp (>=18 ms)
            t = std::max(t, std::min(nat[i], 0.018 * sr));
        }

        // Ensure emotional endings have enough vowel body for audible wave/sigh even on short stems ('привет~', 'эхх(((')
        if (ii == lastVowel && (isTilde || isSad)) {
            const double minMs = (spec.end == BreakKind::TildeStrong) ? 280.0
                               : (spec.end == BreakKind::Tilde) ? 210.0
                               : (spec.end == BreakKind::SadStrong) ? 210.0 : 165.0;
            t = std::max(t, (minMs * 0.001 * sr) / std::sqrt(userRate));
        }
        // Expressive vowel & consonant stretching ('привеееет', 'ааааа', 'ссссс', 'ррррр')
        if (prm.enableStretch && ph[i].repeat > 1 && p != 0) {
            const int extra = ph[i].repeat - 1;
            const double addMs = IsVowelPhone(p) ? std::min(1800.0, 115.0 * extra)
                                                 : std::min(1400.0, 80.0 * extra);
            t += (addMs * 0.001 * sr) / std::sqrt(userRate);
        }
        target[i] = std::max(t, 1.0);
        scale[i] = nat[i] > 0 ? target[i] / nat[i] : 1.0;
    }

    // ---- frame list and energy smoothing gains ----
    std::vector<double> gStart(n - 1, 1.0), gEnd(n - 1, 1.0);
    if (prm.energySmoothing) {
        for (std::size_t k = 0; k + 2 < n; ++k) {
            if (ph[k + 1].ph == 0) continue;
            const double a = EdgeRms(m_db, *units[k], true);
            const double b = EdgeRms(m_db, *units[k + 1], false);
            if (a < 150 || b < 150) continue;
            const double m = std::sqrt(a * b);
            gEnd[k] = std::clamp(m / a, 0.5, 2.0);
            gStart[k + 1] = std::clamp(m / b, 0.5, 2.0);
        }
    }
    std::vector<SrcFrame> frames;
    std::vector<double> tStart, tLen;
    double total = 0;
    for (std::size_t k = 0; k + 1 < n; ++k) {
        const Unit* u = units[k];
        for (int j = 0; j < static_cast<int>(u->frames.size()); ++j) {
            const int phone = j < u->boundary ? static_cast<int>(k) : static_cast<int>(k + 1);
            const double len = u->frames[static_cast<std::size_t>(j)].len * scale[static_cast<std::size_t>(phone)];
            frames.push_back(SrcFrame{u, j, phone, gStart[k], gEnd[k]});
            tStart.push_back(total);
            tLen.push_back(len);
            total += len;
        }
    }

    // ---- F0 contour ----
    std::vector<double> phStart(n, 0.0);
    for (std::size_t i = 1; i < n; ++i) phStart[i] = phStart[i - 1] + target[i - 1];
    F0Track f0;

    if (classic && !(isSmile || isSad || isTilde)) {
        // Exact ELAN rusvox F0 conversion: BaseF0 = m_db.BaseF0() (83 Hz for Nikolai, donor F0 for custom .nvb), Band = 0.95
        // Floor at 0.70 * BaseF0 (~58 Hz at 83 Hz, ~178 Hz at 255 Hz)
        const double baseHz = (prm.baseF0 > 0.0 ? prm.baseF0 : m_db.BaseF0()) * prm.pitch;
        const bool highDonor = m_db.BaseF0() > 150.0;
        const double band = 0.95 * R * (highDonor ? 0.60 : 1.0);
        const double minClassicHz = std::max(45.0, baseHz * (highDonor ? 0.74 : 0.70));
        const double maxClassicHz = highDonor ? std::min(560.0, baseHz * 1.52) : 580.0;
        auto pctToHz = [&](double tPct) {
            const double raw = baseHz * (1.0 + 0.01 * tPct);
            return std::clamp(baseHz + (raw - baseHz) * band, minClassicHz, maxClassicHz);
        };

        for (int vi = 0; vi < nV; ++vi) {
            const int ii = vPhones[static_cast<std::size_t>(vi)];
            const double s = phStart[static_cast<std::size_t>(ii)];
            const double d = target[static_cast<std::size_t>(ii)];
            const double e = s + d;
            const auto& cf = classicF0[static_cast<std::size_t>(vi)];
            if (vi == 0) {
                // FUN_101a1dc0(param_1, 83): phrase-initial nuclear vowel glides from BaseF0/startPct
                const double initPct = (ii == nucleus) ? std::max(classicStartPct, 0.0) : cf.t1;
                f0.pts.push_back({s, pctToHz(initPct)});
            } else if (cf.hold) {
                f0.pts.push_back({s, pctToHz(cf.t1)});
            }
            if (cf.linear) {
                f0.pts.push_back({e, pctToHz(cf.t3)});
            } else {
                f0.pts.push_back({s + d / 3.0, pctToHz(cf.t1)});
                f0.pts.push_back({s + 2.0 * d / 3.0, pctToHz(cf.t2)});
                f0.pts.push_back({e, pctToHz(cf.t3)});
            }
        }
    } else if (!(isSmile || isSad || isTilde)) {
        // Modern (Classic-grounded): keeps Nikolai's true BaseF0 (83 Hz / donor F0) & exact IK[1..13]
        // contour backbone, rendered with smoother musical log-frequency curves and gentle natural arches.
        const double baseHz = (prm.baseF0 > 0.0 ? prm.baseF0 : m_db.BaseF0()) * prm.pitch;
        const bool highDonor = m_db.BaseF0() > 150.0;
        const double band = 0.90 * R * (highDonor ? 0.60 : 1.0);
        const double minModHz = std::max(45.0, baseHz * 0.72);
        const double maxModHz = highDonor ? std::min(560.0, baseHz * 1.48) : 580.0;
        auto pctToHz = [&](double tPct) {
            const double ratio = std::clamp(1.0 + 0.01 * tPct, 0.50, 2.30);
            return std::clamp(baseHz * std::pow(ratio, band), minModHz, maxModHz);
        };

        int accentNo = 0;
        for (int vi = 0; vi < nV; ++vi) {
            const int ii = vPhones[static_cast<std::size_t>(vi)];
            const double s = phStart[static_cast<std::size_t>(ii)];
            const double d = target[static_cast<std::size_t>(ii)];
            const double e = s + d;
            const auto& cf = classicF0[static_cast<std::size_t>(vi)];

            if (ii == nucleus) {
                if (vi == 0) {
                    const double initPct = std::max(classicStartPct, 0.0);
                    f0.pts.push_back({s, pctToHz(initPct)});
                } else if (ik->id == 1 || ik->id == 2 || ik->id == 6 || ik->id == 9 || ik->id == 10) {
                    // Warm slight onset lift before smooth Classic fall on statements/colons
                    f0.pts.push_back({s, pctToHz(cf.t1 + 6.0 * A)});
                } else {
                    f0.pts.push_back({s, pctToHz(cf.t1)});
                }
                if (ik->id == 7 || ik->id == 8 || ik->id == 11 || ik->id == 12 || ik->id == 13) {
                    // Smooth curved rise on questions & continuation commas
                    const double midPct = 0.35 * cf.t1 + 0.65 * cf.t2;
                    f0.pts.push_back({s + 0.42 * d, pctToHz(midPct)});
                    f0.pts.push_back({s + 0.80 * d, pctToHz(cf.t2)});
                    f0.pts.push_back({e, pctToHz(cf.t3)});
                } else {
                    f0.pts.push_back({s + 0.40 * d, pctToHz(0.5 * (cf.t1 + cf.t2))});
                    f0.pts.push_back({s + 0.78 * d, pctToHz(cf.t2)});
                    f0.pts.push_back({e, pctToHz(cf.t3)});
                }
            } else if (nucleus >= 0 && ii > nucleus) {
                // Smooth post-nuclear glide (on yes/no '?' gently relaxes ~12% instead of freezing flat)
                const double taper = (ik->id == 8 && cf.hold) ? -12.0 * (static_cast<double>(vi - phoneVowelIdx[static_cast<std::size_t>(nucleus)]) / std::max(1, nV - 1 - phoneVowelIdx[static_cast<std::size_t>(nucleus)])) : 0.0;
                f0.pts.push_back({s + 0.25 * d, pctToHz(cf.t1 + 0.5 * taper)});
                f0.pts.push_back({e, pctToHz(cf.t3 + taper)});
            } else if (ph[static_cast<std::size_t>(ii)].stressed) {
                // Gentle coarticulated arch around Classic's '<' target (slightly alternating height)
                const double lift = ((accentNo++ % 2 == 0) ? 7.0 : 4.0) * A;
                f0.pts.push_back({s, pctToHz(cf.t1 - 3.0)});
                f0.pts.push_back({s + 0.55 * d, pctToHz(cf.t2 + lift)});
                f0.pts.push_back({e, pctToHz(cf.t3)});
            } else if (ph[static_cast<std::size_t>(ii)].secondary) {
                f0.pts.push_back({s + 0.45 * d, pctToHz(cf.t2 + 2.0 * A)});
                f0.pts.push_back({e, pctToHz(cf.t3)});
            } else {
                if (vi == 0) f0.pts.push_back({s, pctToHz(cf.t1)});
                f0.pts.push_back({s + 0.55 * d, pctToHz(cf.t2)});
            }
        }
    } else {
        // Emotional endings (Smile ')))', Sad '(((', Tilde '~') anchored at true BaseF0 (83 Hz / donor F0)
        const double base = (prm.baseF0 > 0.0 ? prm.baseF0 : m_db.BaseF0()) * prm.pitch;
        const bool highDonor = m_db.BaseF0() > 150.0;
        const double stScale = R * (highDonor ? 0.65 : 1.0);
        const double T = std::max(total, 1.0);
        auto hz = [&](double st) { return base * std::pow(2.0, st * stScale / 12.0); };
        int accentNo = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (!IsVowelPhone(ph[i].ph)) continue;
            const double s = phStart[i], e = phStart[i] + target[i], d = e - s;
            double decl = -prm.declination * (s / T);   // semitones
            if (isSmile) decl = (spec.end == BreakKind::SmileStrong ? 1.6 : 1.1) - 0.6 * (s / T);
            else if (isSad) decl = (spec.end == BreakKind::SadStrong ? -1.4 : -0.8) - (prm.declination + 0.8) * (s / T);
            else if (isTilde) decl = 0.8 - 0.5 * (s / T);
            const double floor = prm.finalLow;               // semitones (negative)
            const int ii = static_cast<int>(i);
            auto add = [&](double t, double st) { f0.pts.push_back({t, hz(st)}); };
            if (ii == nucleus) {
                switch (spec.end) {
                    case BreakKind::Final:      // IK-1: fall on the last stressed vowel
                        add(s, 3.0 * A + decl); add(s + 0.35 * d, 2.0 * A + decl); add(e, floor); break;
                    case BreakKind::Exclaim:    // IK-5-like: high peak, deep fall
                        add(s, 4.5 + decl); add(s + 0.4 * d, 6.0); add(e, floor - 0.5); break;
                    case BreakKind::Question:
                        if (whQ) {
                            add(s, 5.2); add(s + 0.45 * d, 6.2); add(e, 0.5);               // IK-2
                        } else if (hasPostNuclear) {
                            add(s, 0.2); add(s + 0.55 * d, 7.6); add(e, 7.2);               // IK-3 w/ post-nuclear
                        } else {
                            add(s, 0.0); add(s + 0.45 * d, 4.2); add(s + 0.85 * d, 8.2); add(e, 8.0); // IK-3 final
                        }
                        break;
                    case BreakKind::Ellipsis:   // IK-4-ish: level, slightly raised
                        add(s, 1.0 + decl); add(e, 0.8 + decl); break;
                    case BreakKind::Smile:
                    case BreakKind::SmileStrong: {
                        const double boost = (spec.end == BreakKind::SmileStrong) ? 1.35 : 1.0;
                        if (hasPostNuclear) {
                            add(s, decl + 0.6); add(s + 0.5 * d, decl + 2.8 * boost); add(e, decl + 2.1 * boost);
                        } else {
                            add(s, decl + 0.2); add(s + 0.4 * d, decl + 1.5 * boost);
                            add(s + 0.82 * d, decl + 3.4 * boost); add(e, decl + 3.1 * boost);
                        }
                        break;
                    }
                    case BreakKind::Sad:
                    case BreakKind::SadStrong: {
                        const double drop = (spec.end == BreakKind::SadStrong) ? 1.32 : 1.0;
                        add(s, decl + 0.3); add(s + 0.35 * d, decl - 1.0 * drop);
                        add(s + 0.75 * d, decl - 2.6 * drop); add(e, decl - 3.3 * drop);
                        break;
                    }
                    case BreakKind::Tilde:
                    case BreakKind::TildeStrong: {
                        const double amp = (spec.end == BreakKind::TildeStrong) ? 1.28 : 1.0;
                        if (hasPostNuclear) {
                            add(s, decl + 0.4); add(s + 0.48 * d, decl + 3.4 * amp); add(e, decl + 1.2 * amp);
                        } else {
                            // Full playful '~' S-wave right across the lengthened vowel!
                            add(s, decl + 0.4);
                            add(s + 0.24 * d, decl + 3.9 * amp);
                            add(s + 0.56 * d, decl - 1.0 * amp);
                            add(s + 0.86 * d, decl + 3.5 * amp);
                            add(e, decl + 2.8 * amp);
                        }
                        break;
                    }
                    default:                    // comma / minor: continuation rise (IK-3)
                        add(s, 0.0 + decl); add(s + 0.7 * d, 4.5); add(e, 4.0); break;
                }
            } else if (nucleus >= 0 && ii > nucleus) {
                const bool isLastV = (ii == lastVowel);
                if (spec.end == BreakKind::Question && !whQ) {
                    // Smooth Russian IK-3 post-nuclear glide (audible question rather than abrupt drop)
                    add(s, 4.6); add(e, 2.2);
                } else if (isSmile) {
                    const double boost = (spec.end == BreakKind::SmileStrong) ? 1.35 : 1.0;
                    if (isLastV) { add(s, decl + 1.8 * boost); add(s + 0.55 * d, decl + 3.1 * boost); add(e, decl + 3.5 * boost); }
                    else { add(s, decl + 1.8 * boost); add(e, decl + 2.2 * boost); }
                } else if (isSad) {
                    const double drop = (spec.end == BreakKind::SadStrong) ? 1.32 : 1.0;
                    add(s, decl - 3.0 * drop); add(e, decl - 4.0 * drop);
                } else if (isTilde) {
                    const double amp = (spec.end == BreakKind::TildeStrong) ? 1.28 : 1.0;
                    if (isLastV) {
                        add(s, decl + 0.6); add(s + 0.36 * d, decl - 1.1 * amp);
                        add(s + 0.80 * d, decl + 3.6 * amp); add(e, decl + 2.8 * amp);
                    } else {
                        add(s, decl + 0.8); add(e, decl - 0.4);
                    }
                } else {
                    double st = floor - 0.5;
                    switch (spec.end) {
                        case BreakKind::Final: case BreakKind::Exclaim: st = floor - 0.5; break;
                        case BreakKind::Question: st = -1.0; break;
                        case BreakKind::Ellipsis: st = 0.5 + decl; break;
                        default: st = 3.5; break;
                    }
                    add(s, st); add(e, st);
                }
            } else if (ph[i].stressed && !(question && !whQ)) {
                // pre-nuclear accent: rise through the stressed vowel; alternate
                // the peak height so successive words are not identical.
                const double moodScale = isSad ? 0.55 : (isSmile ? 1.12 : 1.0);
                const double peak = (accentNo++ % 2 == 0 ? 4.5 : 3.5) * A * moodScale + decl + (ii < 4 ? 0.5 : 0.0);
                add(s, 1.0 * moodScale + decl); add(s + 0.6 * d, peak); add(e, peak - 0.5);
            } else {
                // unstressed (and the flat pre-nuclear stretch of IK-3)
                const double st = (question && !whQ) ? 0.5 : (ii < 3 ? 1.5 : 0.5) + decl;
                add(s + 0.3 * d, st);
            }
        }
    }
    std::sort(f0.pts.begin(), f0.pts.end());

    if (trace) {
        char buf[160];
        *trace += "phones: " + Phonetizer::Labels(ph) + "\n";
        std::snprintf(buf, sizeof buf, "duration %.0f ms, %zu units\n", total / sr * 1000.0, n - 1);
        *trace += buf;
    }

    // ---- PSOLA overlap-add ----
    const int unvoicedStep = std::max(80, static_cast<int>(std::lround(sr * 0.010)));
    const int minPer = std::max(16, static_cast<int>(std::lround(sr * 0.0015)));
    const int maxPer = std::max(minPer + 16, static_cast<int>(std::lround(sr * 0.025)));
    const std::size_t padOut = static_cast<std::size_t>(std::max(2048L, static_cast<long>(std::lround(sr * 0.128))));
    const std::size_t outLen = static_cast<std::size_t>(total) + padOut;
    std::vector<double> acc(outLen, 0.0), wsum(outLen, 0.0);
    double t = 0;
    std::size_t f = 0;
    const std::size_t F = frames.size();
    while (t < total && F > 0) {
        while (f + 1 < F && tStart[f + 1] <= t) ++f;
        const SrcFrame& sf = frames[f];
        const Unit& u = *sf.unit;
        const auto& fr = u.frames[static_cast<std::size_t>(sf.frame)];
        const double frac = std::clamp((t - tStart[f]) / std::max(tLen[f], 1e-9), 0.0, 1.0);
        const std::int16_t* src = m_db.Samples(u);
        const int perFirst = u.frames.front().period;
        const int perLast = u.frames.back().period;
        const int outPos = static_cast<int>(std::lround(t));
        double step;
        int center, hwL, hwR;
        double gain;
        if (fr.period > 0) {
            int j = sf.frame;
            if (frac > 0.5 && j + 1 < static_cast<int>(u.frames.size()) && u.frames[static_cast<std::size_t>(j + 1)].period > 0) ++j;
            const auto& ef = u.frames[static_cast<std::size_t>(j)];
            center = ef.pos;
            const int pR = std::clamp(ef.period, minPer, maxPer);
            const int pL = (j > 0 && u.frames[static_cast<std::size_t>(j - 1)].period > 0)
                               ? std::clamp(u.frames[static_cast<std::size_t>(j - 1)].len, minPer, maxPer) : pR;
            const double hz = std::clamp(f0.At(t), 45.0, 580.0);
            step = sr / hz;
            const int cap = static_cast<int>(std::lround(step * 1.5));
            hwL = std::min(pL, std::max(cap, minPer));
            hwR = std::min(pR, std::max(cap, minPer));
            gain = sf.gain0 + (sf.gain1 - sf.gain0) * (static_cast<double>(ef.pos) / std::max(1, u.length));
            // Exact physical.int prosodic energy weighting (En[0..3]: '>', '<', '<<', '<<<', normalized gently around 85)
            if (sf.phone >= 0 && sf.phone < static_cast<int>(n)) {
                auto enScale = [](int enVal) -> double {
                    return std::clamp(0.95 + (enVal - 80) * 0.0045, 0.90, 1.08);
                };
                if (sf.phone == emphIdx) gain *= enScale(ik->en[3]);
                else if (sf.phone == nucleus) gain *= enScale(ik->en[2]);
                else if (ph[static_cast<std::size_t>(sf.phone)].stressed) gain *= enScale(ik->en[1]);
                else if (ph[static_cast<std::size_t>(sf.phone)].secondary) gain *= enScale(ik->en[0]);
                else if (IsVowelPhone(ph[static_cast<std::size_t>(sf.phone)].ph)) gain *= 0.95;
            }
            ++stats.voicedGrains;
        } else {
            center = static_cast<int>(std::lround(fr.pos + frac * fr.len));
            step = unvoicedStep;
            hwL = hwR = unvoicedStep;
            gain = sf.gain0 + (sf.gain1 - sf.gain0) * (static_cast<double>(center) / std::max(1, u.length));
            // When stretching unvoiced fricatives ('ссссс', 'шшшшш'), randomize phase polarity
            // and jitter source position slightly so OLA stays airy noise without 100 Hz buzz!
            if (scale[static_cast<std::size_t>(sf.phone)] > 1.35) {
                const std::uint32_t h = static_cast<std::uint32_t>(stats.unvoicedGrains * 2654435761u);
                const int jHalf = std::max(48, static_cast<int>(std::lround(sr * 0.003)));
                const int jitter = static_cast<int>(h % static_cast<std::uint32_t>(2 * jHalf + 1)) - jHalf;
                center = std::clamp(center + jitter, 0, std::max(0, u.length - 1));
                if ((h & 1u) != 0u) gain = -gain;
            }
            ++stats.unvoicedGrains;
        }
        for (int m = -hwL; m <= hwR; ++m) {
            const int o = outPos + m;
            if (o < 0 || o >= static_cast<int>(outLen)) continue;
            const double w = m < 0 ? 0.5 * (1.0 + std::cos(kPi * m / hwL)) : 0.5 * (1.0 + std::cos(kPi * m / hwR));
            acc[static_cast<std::size_t>(o)] += w * gain * Sample(src, u.length, center + m, perFirst, perLast);
            wsum[static_cast<std::size_t>(o)] += w;
        }
        t += step;
    }
    const std::size_t produced = static_cast<std::size_t>(std::min<double>(total, outLen));
    const std::size_t base0 = pcm.size();
    pcm.resize(base0 + produced, 0.f);
    for (std::size_t i = 0; i < produced; ++i) {
        double env = 1.0;
        if (isSad) {
            const double p = static_cast<double>(i) / std::max<std::size_t>(1, produced);
            const double minEnv = (spec.end == BreakKind::SadStrong) ? 0.48 : 0.62;
            env = 0.94 - (0.94 - minEnv) * p * p;
        } else if (isSmile) {
            env = (spec.end == BreakKind::SmileStrong) ? 1.12 : 1.06;
        }
        pcm[base0 + i] = static_cast<float>((acc[i] / std::max(wsum[i], 1.0)) * env);
    }
    // short fades at phrase edges
    const std::size_t fadeMax = static_cast<std::size_t>(std::max(64L, static_cast<long>(std::lround(sr * 0.004))));
    const std::size_t fade = std::min<std::size_t>(fadeMax, produced / 4);
    for (std::size_t i = 0; i < fade; ++i) {
        const float g = static_cast<float>(i) / fade;
        pcm[base0 + i] *= g;
        pcm[base0 + produced - 1 - i] *= g;
    }

    // ---- pause ----
    // Matches FUN_101a1dd0 (wordstr.par +0x78=120ms, +0x7c=240ms, +0x80=400ms) * 0.9 * (100/85)
    double pause = 0.0;
    switch (spec.end) {
        case BreakKind::Comma:
        case BreakKind::Colon:
        case BreakKind::CloseParen:
        case BreakKind::Semicolon: pause = 0.240 * 0.9 * kVoixDurScale; break;
        case BreakKind::Minor: pause = (spec.ikHint == 13 ? 0.085 : 0.120) * 0.9 * kVoixDurScale; break;
        case BreakKind::Ellipsis: pause = 0.55; break;
        case BreakKind::Smile: case BreakKind::SmileStrong: pause = 0.36; break;
        case BreakKind::Sad: case BreakKind::SadStrong: pause = 0.56; break;
        case BreakKind::Tilde: case BreakKind::TildeStrong: pause = 0.42; break;
        default: pause = 0.400 * 0.9 * kVoixDurScale; break;
    }
    if (spec.isLast) pause = 0.12;
    if (spec.glue) pause = 0.03;
    const double pauseDiv = std::clamp(userRate, 0.35, 3.5);
    pcm.insert(pcm.end(), static_cast<std::size_t>(pause / pauseDiv * sr), 0.f);
}

void SynthParams::SetSapi5Rate(int r) {
    r = std::clamp(r, -10, 10);
    rate = std::pow(3.0, r / 10.0);
}

void SynthParams::SetSapi5Pitch(int steps) {
    // Matches ettsengines5.dll FUN_1000ad6f (.rdata 0x10014198/0x100141a0: 0.971534 / 1.0293 = 2^(+-1/24))
    steps = std::clamp(steps, -10, 10);
    pitch = std::pow(2.0, steps / 24.0);
}

} // namespace ntts
