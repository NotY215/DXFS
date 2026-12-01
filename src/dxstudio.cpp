// src/dxstudio.cpp — Win32 GUI editor for DXFS
// Notepad-style editing, selection, dots, scrollbar, lazy blocks,
// streaming generation of 9 constants with a non-blocking UI.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>

#include <string>
#include <vector>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <thread>
#include <stdexcept>
#include <utility>
#include <random>
#include <chrono>
#include <sstream>
#include <iomanip>

#include "dx/format.hpp"
#include "dx/bigint.hpp"
#include "dx/blockstore.hpp"

static const wchar_t* APP_CLASS = L"DxStudioWnd";
static const wchar_t* APP_TITLE = L"DX Studio";

constexpr int    DPR = 80;
constexpr size_t MAX_BUFFER = 1000000000ULL;
constexpr UINT_PTR TIMER_CARET = 1;
constexpr UINT_PTR TIMER_GEN = 2;
constexpr UINT_PTR TIMER_OPEN = 3;
constexpr UINT WM_OPEN_READY = WM_APP + 21;
constexpr UINT     GEN_SLICE_MS = 25;
constexpr size_t   GEN_ITER_PER_CHK = 256;
constexpr size_t   GEN_RENDER_STEP = 1024;
constexpr size_t   OPEN_RENDER_STEP = 16384;

enum {
    IDM_NEW = 2001, IDM_OPEN, IDM_SAVE, IDM_SAVEAS, IDM_EXIT,
    IDM_UNDO, IDM_REDO, IDM_COPY, IDM_PASTE, IDM_SELALL,
    IDM_FIND, IDM_FINDNEXT, IDM_JUMP,
    IDM_GEN_BASE,  // 9 entries: base .. base+8
    IDM_GEN_LCG = 1010, IDM_GEN_PATTERN = 1011,
    IDM_INFO, IDM_ABOUT, IDM_BENCHMARK
};

static int genId(int k) { return IDM_GEN_BASE + k; }

// ====================================================================
//  Streaming generators
// ====================================================================

struct SeriesGen {
    virtual ~SeriesGen() = default;
    virtual size_t step(size_t iters) = 0;   // returns # stable digits
    virtual std::string digits(size_t n) const = 0;
    virtual size_t target() const = 0;
    virtual bool done() const = 0;
    virtual const char* name() const = 0;
    virtual uint8_t constantId() const = 0;
};

// ---------- π : Machin's formula, streams via converging series ----------
struct PiGen : SeriesGen {
    size_t target_, guard_ = 24, g_;
    dx::Big a_, sumA_, b_, sumB_;
    uint64_t nA_ = 1, nB_ = 1;
    bool doneA_ = false, doneB_ = false;

    explicit PiGen(size_t target) : target_(target ? target : 1) {
        g_ = target_ + guard_ - 1;
        a_ = dx::pow10(g_); a_.divSmall(5);
        b_ = dx::pow10(g_); b_.divSmall(239);
        sumA_ = a_; sumB_ = b_;
    }
    size_t step(size_t iters) override {
        for (size_t i = 0; i < iters; ++i) {
            if (!doneA_) {
                a_.divSmall(25);
                if (a_.isZero()) doneA_ = true;
                else {
                    dx::Big t = a_; t.divSmall(2 * nA_ + 1);
                    if (t.isZero()) doneA_ = true;
                    else { if (nA_ & 1) sumA_.sub(t); else sumA_.add(t); ++nA_; }
                }
            }
            if (!doneB_) {
                b_.divSmall(239u * 239u);
                if (b_.isZero()) doneB_ = true;
                else {
                    dx::Big t = b_; t.divSmall(2 * nB_ + 1);
                    if (t.isZero()) doneB_ = true;
                    else { if (nB_ & 1) sumB_.sub(t); else sumB_.add(t); ++nB_; }
                }
            }
            if (doneA_ && doneB_) return target_;
        }
        double d = (double)nA_ * std::log10(25.0);
        size_t stable = (size_t)d;
        if (stable > target_) stable = target_;
        return stable;
    }
    std::string digits(size_t n) const override {
        dx::Big a = sumA_; a.mulSmall(16);
        dx::Big b = sumB_; b.mulSmall(4);
        a.sub(b);
        dx::Big r = a;
        for (size_t i = 0; i < guard_; ++i) r.divSmall(10);
        return r.toDecimalPrefix(n);
    }
    size_t target() const override { return target_; }
    bool done() const override { return doneA_ && doneB_; }
    const char* name() const override { return "pi"; }
    uint8_t constantId() const override { return 0; }
};

// ---------- e : Σ 1/k! ----------
struct EGen : SeriesGen {
    size_t target_, guard_ = 24, g_;
    dx::Big sum_, term_;
    uint64_t n_ = 1;

    explicit EGen(size_t target) : target_(target ? target : 1) {
        g_ = target_ + guard_ - 1;
        sum_ = dx::pow10(g_);
        term_ = sum_;
    }
    size_t step(size_t iters) override {
        for (size_t i = 0; i < iters; ++i) {
            term_.divSmall(n_);
            if (term_.isZero()) return target_;
            sum_.add(term_);
            ++n_;
        }
        double d = (double)n_ * std::log10((double)n_ / 2.718281828459045);
        size_t stable = (size_t)d;
        if (stable > target_) stable = target_;
        return stable;
    }
    std::string digits(size_t n) const override {
        dx::Big r = sum_;
        for (size_t i = 0; i < guard_; ++i) r.divSmall(10);
        return r.toDecimalPrefix(n);
    }
    size_t target() const override { return target_; }
    bool done() const override { return term_.isZero(); }
    const char* name() const override { return "e"; }
    uint8_t constantId() const override { return 1; }
};

// ---------- τ = 2π, streamed from PiGen ----------
struct TauGen : SeriesGen {
    PiGen inner_;
    explicit TauGen(size_t target) : inner_(target) {}
    size_t step(size_t iters) override { return inner_.step(iters); }
    std::string digits(size_t n) const override {
        std::string s = inner_.digits(n);
        std::string r; r.reserve(s.size() + 1);
        int carry = 0;
        for (size_t i = s.size(); i-- > 0;) {
            int v = (s[i] - '0') * 2 + carry;
            r.push_back(char('0' + v % 10));
            carry = v / 10;
        }
        if (carry) r.push_back(char('0' + carry));
        std::reverse(r.begin(), r.end());
        if (r.size() > n) r.resize(n);
        return r;
    }
    size_t target() const override { return inner_.target(); }
    bool done() const override { return inner_.done(); }
    const char* name() const override { return "tau"; }
    uint8_t constantId() const override { return 2; }
};

// ---------- √N : digit-by-digit square root, natively sliced ----------
// Each step(iters) call produces up to `iters` more digits, so the GUI
// never blocks for longer than one slice's worth of work.
struct SqrtGen : SeriesGen {
    uint64_t N_;
    size_t   target_;
    dx::Big  R_;            // current root
    dx::Big  P_;            // running remainder
    std::string result_;    // digits produced so far (integer part + decimals)
    size_t   produced_ = 0;
    bool     init_ = false;
    bool     done_ = false;
    uint8_t  id_;
    const char* nm_;

    SqrtGen(size_t target, uint64_t N, const char* nm, uint8_t id)
        : N_(N), target_(target ? target : 1), id_(id), nm_(nm) {
    }

    size_t step(size_t iters) override {
        if (!init_) {
            uint64_t r0 = 0;
            while ((r0 + 1) * (r0 + 1) <= N_) ++r0;
            R_ = dx::Big(r0);
            P_ = dx::Big(N_ - r0 * r0);
            result_ = std::to_string(r0);
            produced_ = 1;
            init_ = true;
            if (produced_ >= target_) done_ = true;
            return produced_;
        }

        for (size_t i = 0; i < iters && !done_; ++i) {
            P_.mulSmall(100);

            int chosen = 0;
            for (int d = 9; d >= 0; --d) {
                dx::Big t = R_;
                t.mulSmall(20u * (uint64_t)d);
                dx::Big d2{ uint64_t(d) * uint64_t(d) };
                t.add(d2);
                if (dx::Big::cmp(P_, t) >= 0) { chosen = d; break; }
            }

            dx::Big t = R_;
            t.mulSmall(20u * (uint64_t)chosen);
            dx::Big d2{ uint64_t(chosen) * uint64_t(chosen) };
            t.add(d2);
            P_.sub(t);

            R_.mulSmall(10);
            dx::Big db{ uint64_t(chosen) };
            R_.add(db);

            result_ += char('0' + chosen);
            ++produced_;
            if (produced_ >= target_) { done_ = true; break; }
        }
        return produced_ <= target_ ? produced_ : target_;
    }

    std::string digits(size_t n) const override {
        if (result_.size() >= n) return result_.substr(0, n);
        std::string s = result_;
        s.append(n - s.size(), '0');
        return s;
    }
    size_t target() const override { return target_; }
    bool done() const override { return done_; }
    const char* name() const override { return nm_; }
    uint8_t constantId() const override { return id_; }
};

// ---------- φ = (1 + √5) / 2, streamed from SqrtGen on √5 ----------
struct PhiGen : SeriesGen {
    SqrtGen inner_;
    std::string cache_;
    size_t produced_ = 0;
    size_t target_;
    bool done_ = false;

    explicit PhiGen(size_t target)
        : inner_(target, 5, "phi", 3), target_(target ? target : 1) {
    }

    size_t step(size_t iters) override {
        if (done_) return target_;
        size_t got = inner_.step(iters);
        if (got == 0) return produced_;

        std::string s5 = inner_.digits(got);     // "d0 d1 d2 ... d_{got-1}"
        size_t k = got - 1;                      // decimals produced

        // Parse s5 as decimal integer
        dx::Big acc{ uint64_t(0) };
        for (char c : s5) {
            acc.mulSmall(10);
            dx::Big dd{ uint64_t(c - '0') };
            acc.add(dd);
        }

        dx::Big powk = dx::pow10(k);
        acc.add(powk);          // (10^k + sqrt5_scaled)
        acc.divSmall(2);        // φ_scaled = (10^k + sqrt5_scaled) / 2

        cache_ = acc.toDecimal(got);
        produced_ = got;

        if (inner_.done() || produced_ >= target_) {
            done_ = true;
            if (cache_.size() > target_) cache_.resize(target_);
        }
        return produced_;
    }

    std::string digits(size_t n) const override {
        if (cache_.size() >= n) return cache_.substr(0, n);
        std::string s = cache_;
        s.append(n - s.size(), '0');
        return s;
    }
    size_t target() const override { return target_; }
    bool done() const override { return done_; }
    const char* name() const override { return "phi"; }
    uint8_t constantId() const override { return 3; }
};

// ---------- hardcoded-prefix constants (γ, δ, α) ----------
struct PrefixGen : SeriesGen {
    size_t target_;
    std::string cached_;
    uint8_t id_;
    const char* nm_;

    PrefixGen(size_t target, uint8_t id, const char* nm)
        : target_(target ? target : 1), id_(id), nm_(nm) {
    }

    size_t step(size_t) override {
        if (cached_.empty()) {
            cached_ = dx::constantDigits(id_, target_);
        }
        return target_;
    }
    std::string digits(size_t n) const override {
        if (cached_.empty()) return std::string(n, '0');
        std::string s = cached_;
        if (s.size() > n) s.resize(n);
        return s;
    }
    size_t target() const override { return target_; }
    bool done() const override { return !cached_.empty(); }
    const char* name() const override { return nm_; }
    uint8_t constantId() const override { return id_; }
};

// ---------- ζ(3) : Apéry's accelerated series ----------
struct Zeta3Gen : SeriesGen {
    size_t target_, guard_ = 24, g_;
    dx::Big scale_, total_, binom_;
    uint64_t k_ = 1;
    bool done_ = false;

    explicit Zeta3Gen(size_t target) : target_(target ? target : 1) {
        g_ = target_ + guard_ - 1;
        scale_ = dx::pow10(g_);
        total_ = scale_;
        binom_ = dx::Big(2);        // C(2,1) = 2
    }
    size_t step(size_t iters) override {
        for (size_t i = 0; i < iters && !done_; ++i) {
            if (k_ > 1) {
                uint64_t a = 2 * k_, b = 2 * k_ - 1;
                binom_.mulSmall(a);
                binom_.mulSmall(b);
                binom_.divSmall(k_ * k_);
            }
            dx::Big term = scale_;
            term.divSmall(k_ * k_ * k_);
            dx::Big q = term.divmodBig(binom_, term);   // q = term / binom
            if (q.isZero()) { done_ = true; break; }
            if (k_ & 1) total_.add(q); else total_.sub(q);
            ++k_;
            if (k_ > 100000) { done_ = true; break; }
        }
        // ~0.6 digits per term
        size_t st = (size_t)((double)k_ * 0.6);
        return (std::min)(st, target_);
    }
    std::string digits(size_t n) const override {
        dx::Big r = total_;
        r.mulSmall(5);
        r.divSmall(2);
        for (size_t i = 0; i < guard_; ++i) r.divSmall(10);
        std::string s = r.toDecimal(target_);
        if (s.size() > n) s.resize(n);
        return s;
    }
    size_t target() const override { return target_; }
    bool done() const override { return done_; }
    const char* name() const override { return "zeta3"; }
    uint8_t constantId() const override { return 8; }
};

// ====================================================================
//  App state
// ====================================================================

struct App {
    HWND   hwnd = nullptr;
    HWND   benchmarkButton = nullptr;
    HFONT  hFont = nullptr;
    int charW = 8, charH = 16, lineH = 18;

    std::string path;
    dx::File    file;
    std::string digits;
    std::string mode = "packed";

    dx::BlockReader blockReader;
    bool lazyMode = false;

    size_t cursor = 0;
    size_t anchor = 0;
    bool   selecting = false;
    size_t topLine = 0;

    bool insert = true;
    bool dirty = false;
    bool cursorVisible = true;

    bool panning = false;
    int  panAnchorY = 0;
    size_t panAnchorTop = 0;

    enum class LastAction { None, Typing, Other };
    std::vector<std::string> undoStack, redoStack;
    std::vector<size_t>      undoCursor, redoCursor;
    LastAction lastAction = LastAction::None;
    DWORD      lastActionTime = 0;

    int lastConstantId = -1;

    enum class GenState { Idle, Running } genState = GenState::Idle;
    std::unique_ptr<SeriesGen> gen;
    size_t genTarget = 0;
    size_t genStable = 0;
    size_t genRendered = 0;
    bool opening = false;
    bool openingConstant = false;
    int openingConstantDot = -1;
    std::string openBuffer;
    size_t openPosition = 0;
    std::shared_ptr<std::atomic_bool> openAlive;
    int    pendingGen = 0;
    size_t pendingGenCount = 0;

    enum class Bar { None, Find, Jump, GenCount, GenPattern } bar = Bar::None;
    std::string barPrompt, barText;
    std::string lastFind;
    std::string message = "Ready";
    int clientW = 0, clientH = 0;
};
static App g;

struct OpenResult {
    std::string path, error, digits;
    dx::File file;
    dx::BlockReader blockReader;
    bool lazy = false;
    bool constant = false;
};

static void loadFileWorker(HWND hwnd, std::string path,
    const std::shared_ptr<std::atomic_bool>& alive) {
    auto* result = new OpenResult();
    result->path = std::move(path);
    try {
        std::ifstream in(result->path, std::ios::binary | std::ios::ate);
        if (!in) throw std::runtime_error("Cannot open file");
        const std::streamoff end = in.tellg();
        if (end < 0 || uint64_t(end) > uint64_t(MAX_BUFFER) * 2ULL + 1048576ULL)
            throw std::runtime_error("File is too large to open");
        std::vector<uint8_t> bytes((size_t)end);
        in.seekg(0, std::ios::beg);
        if (!bytes.empty() && !in.read(reinterpret_cast<char*>(bytes.data()), end))
            throw std::runtime_error("Could not read the complete file");
        if (bytes.size() >= 4 && std::memcmp(bytes.data(), "DXF2", 4) == 0) {
            std::string err;
            if (!result->blockReader.open(std::move(bytes), &err))
                throw std::runtime_error(err.empty() ? "Invalid DXF2 file" : err);
            if (result->blockReader.count() > MAX_BUFFER)
                throw std::runtime_error("DXF2 digit count exceeds the editor buffer limit");
            result->lazy = true;
            result->file.kind = dx::Kind::Blocked;
            result->file.count = result->blockReader.count();
        } else {
            std::string err;
            auto parsed = dx::deserialize(bytes, &err);
            if (parsed) {
                if (parsed->count > MAX_BUFFER) throw std::runtime_error("Decoded file exceeds the editor buffer limit");
                result->file = *parsed;
                if (result->file.kind == dx::Kind::Constant && !result->file.payload.empty() && result->file.payload[0] < 9 && result->file.payload.size() <= 2) {
                    result->constant = true;
                } else {
                    result->digits = dx::materialize(result->file);
                }
            } else {
                throw std::runtime_error(err.empty() ? "Invalid or unsupported DX file" : err);
            }
        }
    } catch (const std::exception& e) {
        result->error = e.what();
    } catch (...) {
        result->error = "Unknown file loading error";
    }
    if (!alive->load() || !PostMessageW(hwnd, WM_OPEN_READY, 0, reinterpret_cast<LPARAM>(result)))
        delete result;
}

// ====================================================================
//  Helpers
// ====================================================================

static std::wstring toW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string toU8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(),
        nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(),
        s.data(), n, nullptr, nullptr);
    return s;
}
static int digitX(int c) { return c + c / 5; }

static uint64_t totalDigits() {
    return g.lazyMode ? g.blockReader.count() : (uint64_t)g.digits.size();
}
static void ensureEditable() {
    if (!g.lazyMode) return;
    g.digits = g.blockReader.readRange(0, g.blockReader.count());
    g.lazyMode = false;
    g.blockReader.clearCache();
}
static bool hasSelection() { return g.cursor != g.anchor; }
static void selRange(size_t& lo, size_t& hi) {
    lo = (std::min)(g.cursor, g.anchor);
    hi = (std::max)(g.cursor, g.anchor);
}

static void createFont() {
    if (g.hFont) DeleteObject(g.hFont);
    LOGFONTW lf = {};
    lf.lfHeight = -18;
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    lstrcpynW(lf.lfFaceName, L"Consolas", LF_FACESIZE);
    g.hFont = CreateFontIndirectW(&lf);
    if (!g.hFont) {
        lstrcpynW(lf.lfFaceName, L"Courier New", LF_FACESIZE);
        g.hFont = CreateFontIndirectW(&lf);
    }
}

static void measureFont() {
    if (!g.hwnd || !g.hFont) return;
    HDC hdc = GetDC(g.hwnd);
    HGDIOBJ old = SelectObject(hdc, g.hFont);
    TEXTMETRICW tm = {};
    GetTextMetricsW(hdc, &tm);
    g.charH = tm.tmHeight;
    g.lineH = tm.tmHeight + 3;
    SIZE sz = {};
    GetTextExtentPoint32W(hdc, L"0", 1, &sz);
    g.charW = sz.cx;
    SelectObject(hdc, old);
    ReleaseDC(g.hwnd, hdc);
}

static int gridRowsVisible() {
    int statusH = g.lineH + 4;
    int barH = (g.bar != App::Bar::None) ? g.lineH + 8 : 0;
    int gridTop = 40;
    int gridBottom = g.clientH - statusH - barH - 4;
    int rows = (gridBottom - gridTop) / g.lineH;
    return rows > 0 ? rows : 1;
}

static void updateScrollbar() {
    int rows = gridRowsVisible();
    uint64_t total = totalDigits();
    int totalLines = total == 0 ? 1 : int((total + DPR - 1) / DPR);
    SCROLLINFO si = {};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMin = 0;
    si.nMax = totalLines > 0 ? totalLines - 1 : 0;
    si.nPage = (UINT)(rows > 0 ? rows : 1);
    si.nPos = (int)g.topLine;
    SetScrollInfo(g.hwnd, SB_VERT, &si, TRUE);
}

static void ensureCursorVisible() {
    uint64_t total = totalDigits();
    if (total == 0) { g.cursor = 0; g.anchor = 0; g.topLine = 0; updateScrollbar(); return; }
    if ((uint64_t)g.cursor > total) g.cursor = (size_t)total;
    if ((uint64_t)g.anchor > total) g.anchor = (size_t)total;
    int rows = gridRowsVisible();
    size_t curLine = g.cursor / DPR;
    if (curLine < g.topLine) g.topLine = curLine;
    if (curLine >= g.topLine + (size_t)rows)
        g.topLine = curLine - (size_t)rows + 1;
    updateScrollbar();
}

// --------------------------------------------------------------------
//  Undo / redo
// --------------------------------------------------------------------
static void beginEdit(bool isTyping) {
    ensureEditable();
    DWORD now = GetTickCount();
    bool push = true;
    if (isTyping && g.lastAction == App::LastAction::Typing &&
        (now - g.lastActionTime) < 1500) push = false;
    if (push) {
        constexpr size_t CAP = 200;
        if (g.undoStack.size() >= CAP) {
            g.undoStack.erase(g.undoStack.begin());
            g.undoCursor.erase(g.undoCursor.begin());
        }
        g.undoStack.push_back(g.digits);
        g.undoCursor.push_back(g.cursor);
        g.redoStack.clear();
        g.redoCursor.clear();
    }
    g.lastAction = isTyping ? App::LastAction::Typing : App::LastAction::Other;
    g.lastActionTime = now;
    g.lastConstantId = -1;
}

static void doUndo() {
    if (g.lazyMode) { g.message = "Nothing to undo (view mode)"; return; }
    if (g.undoStack.empty()) { g.message = "Nothing to undo"; return; }
    g.redoStack.push_back(g.digits);
    g.redoCursor.push_back(g.cursor);
    g.digits = g.undoStack.back(); g.undoStack.pop_back();
    g.cursor = g.undoCursor.back(); g.undoCursor.pop_back();
    g.anchor = g.cursor;
    g.dirty = true;
    g.lastAction = App::LastAction::None;
    g.lastConstantId = -1;
    ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void doRedo() {
    if (g.lazyMode) { g.message = "Nothing to redo (view mode)"; return; }
    if (g.redoStack.empty()) { g.message = "Nothing to redo"; return; }
    g.undoStack.push_back(g.digits);
    g.undoCursor.push_back(g.cursor);
    g.digits = g.redoStack.back(); g.redoStack.pop_back();
    g.cursor = g.redoCursor.back(); g.redoCursor.pop_back();
    g.anchor = g.cursor;
    g.dirty = true;
    g.lastAction = App::LastAction::None;
    g.lastConstantId = -1;
    ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// --------------------------------------------------------------------
//  Paint
// --------------------------------------------------------------------
static void paint(HDC hdc, int w, int h) {
    RECT full = { 0, 0, w, h };
    HBRUSH bg = CreateSolidBrush(RGB(24, 26, 30));
    FillRect(hdc, &full, bg);
    DeleteObject(bg);

    SelectObject(hdc, g.hFont);
    SetBkMode(hdc, TRANSPARENT);

    int statusH = g.lineH + 4;
    int barH = (g.bar != App::Bar::None) ? g.lineH + 8 : 0;
    int gridTop = 40;
    int gridBottom = h - statusH - barH - 4;
    int rows = (gridBottom - gridTop) / g.lineH;
    if (rows < 1) rows = 1;

    const int digitsPx = 8;
    uint64_t total = totalDigits();
    size_t visStart = g.topLine * DPR;
    size_t visLen = 0;
    std::string lazyBuf;
    const char* buf = nullptr;

    if (g.lazyMode) {
        if (visStart < total) {
            visLen = (size_t)(std::min<uint64_t>((uint64_t)rows * DPR, total - visStart));
            lazyBuf = g.blockReader.readRange(visStart, visLen);
            buf = lazyBuf.data();
            if (lazyBuf.size() < visLen) visLen = lazyBuf.size();
        }
    }
    else {
        if (visStart < g.digits.size()) {
            visLen = (std::min)((size_t)rows * DPR, g.digits.size() - visStart);
            buf = g.digits.data() + visStart;
        }
    }

    size_t selLo = 0, selHi = 0;
    bool sel = hasSelection();
    if (sel) selRange(selLo, selHi);

    SetTextColor(hdc, RGB(255, 255, 255));
    HRGN clip = CreateRectRgn(0, 0, w, gridBottom);
    SelectClipRgn(hdc, clip);
    HBRUSH selBrush = CreateSolidBrush(RGB(0, 90, 170));

    for (int r = 0; r < rows; ++r) {
        size_t line = g.topLine + (size_t)r;
        size_t start = line * DPR;
        int y = gridTop + r * g.lineH;
        bool hasData = (start < total) || (total == 0 && line == 0);
        if (!hasData && r > 0) break;

        if (!sel && buf && start >= visStart && start < visStart + visLen) {
            const size_t rowOffset = start - visStart;
            const size_t rowCount = (size_t)(std::min<uint64_t>(DPR, total - start));
            for (size_t c = 0; c < rowCount; c += 5) {
                const int count = (int)(std::min)(size_t(5), rowCount - c);
                const int x = digitsPx + digitX((int)c) * g.charW;
                TextOutA(hdc, x, y, buf + rowOffset + c, count);
            }
            continue;
        }

        for (int c = 0; c < DPR; ++c) {
            uint64_t idx = (uint64_t)start + (uint64_t)c;
            if (idx >= total) break;
            if (buf == nullptr) continue;
            if (idx < visStart || idx >= visStart + visLen) continue;

            int x = digitsPx + digitX(c) * g.charW;
            bool inSel = sel && idx >= selLo && idx < selHi;
            if (inSel) {
                RECT rr = { x, y, x + g.charW, y + g.charH };
                FillRect(hdc, &rr, selBrush);
            }
            wchar_t ch[2] = { (wchar_t)(unsigned char)buf[idx - visStart], 0 };
            SetTextColor(hdc, inSel ? RGB(255, 255, 255) : RGB(220, 220, 220));
            TextOutW(hdc, x, y, ch, 1);
        }
    }
    DeleteObject(selBrush);

    if (g.cursorVisible) {
        size_t curLine = g.cursor / DPR;
        if (curLine >= g.topLine && curLine < g.topLine + (size_t)rows) {
            int r = (int)(curLine - g.topLine);
            int c = (int)(g.cursor % DPR);
            int x = digitsPx + digitX(c) * g.charW;
            int y = gridTop + r * g.lineH;
            if (g.insert || (uint64_t)g.cursor >= total) {
                RECT cur = { x, y, x + 2, y + g.charH };
                HBRUSH cb = CreateSolidBrush(RGB(230, 230, 230));
                FillRect(hdc, &cur, cb);
                DeleteObject(cb);
            }
            else {
                RECT cur = { x, y, x + g.charW, y + g.charH };
                HBRUSH cb = CreateSolidBrush(RGB(0, 120, 215));
                FillRect(hdc, &cur, cb);
                DeleteObject(cb);
                if (buf && g.cursor >= visStart && g.cursor < visStart + visLen) {
                    wchar_t ch[2] = { (wchar_t)(unsigned char)buf[g.cursor - visStart], 0 };
                    SetTextColor(hdc, RGB(255, 255, 255));
                    TextOutW(hdc, x, y, ch, 1);
                }
            }
        }
    }

    SelectClipRgn(hdc, nullptr);
    DeleteObject(clip);

    if (g.bar != App::Bar::None) {
        int barY = h - statusH - barH;
        RECT br = { 0, barY, w, barY + barH };
        HBRUSH bb = CreateSolidBrush(RGB(40, 44, 52));
        FillRect(hdc, &br, bb);
        DeleteObject(bb);

        SetTextColor(hdc, RGB(200, 200, 200));
        std::wstring prompt = toW(g.barPrompt);
        TextOutW(hdc, 8, barY + 4, prompt.c_str(), (int)prompt.size());
        std::wstring txt = toW(g.barText);
        int tx = 8 + (int)prompt.size() * g.charW + 4;
        TextOutW(hdc, tx, barY + 4, txt.c_str(), (int)txt.size());
        RECT cr = { tx + (int)txt.size() * g.charW, barY + 3,
                    tx + (int)txt.size() * g.charW + 1, barY + 3 + g.charH };
        HBRUSH cbr = CreateSolidBrush(RGB(230, 230, 230));
        FillRect(hdc, &cr, cbr);
        DeleteObject(cbr);
    }

    {
        int sy = h - statusH;
        RECT sr = { 0, sy, w, h };
        HBRUSH sb = CreateSolidBrush(RGB(45, 48, 56));
        FillRect(hdc, &sr, sb);
        DeleteObject(sb);

        size_t curDisp = total == 0 ? 1 :
            (g.cursor < total ? g.cursor + 1 : (size_t)total + 1);
        std::wstring s = L" ";
        s += std::to_wstring(curDisp);
        s += L"/";
        s += std::to_wstring((unsigned long long)total);
        s += L"   ";
        s += g.insert ? L"INS" : L"OVR";
        if (sel) {
            size_t lo, hi; selRange(lo, hi);
            s += L"   sel=";
            s += std::to_wstring(hi - lo);
        }
        s += L"   codec=";
        if (g.lazyMode) s += L"blocked(lazy)";
        else            s += toW(dx::kindName(g.file.kind));
        s += L"   mode="; s += toW(g.mode);
        if (g.lazyMode) {
            s += L"   cache=";
            s += std::to_wstring(g.blockReader.cachedBlockCount());
            s += L"/";
            s += std::to_wstring(g.blockReader.blockCount());
            s += L" blocks";
        }
        else {
            s += L"   payload="; s += std::to_wstring(g.file.payload.size());
            s += L" B";
            if (!g.digits.empty() && g.file.payload.size() > 0) {
                double eff = dx::effectiveDigitCount(g.digits);
                if (eff > 0) {
                    double bits = 8.0 * (double)g.file.payload.size() / eff;
                    wchar_t b[48];
                    swprintf(b, 48, L"   %.4f bits/digit", bits);
                    s += b;
                }
            }
        }
        s += L"   |   ";
        if (g.opening) {
            s += L"[open] ";
            if (g.openBuffer.empty()) s += L"decoding file in background...";
            else {
                s += std::to_wstring(g.openPosition);
                s += L" / ";
                s += std::to_wstring(g.openBuffer.size());
                s += L" chars";
            }
        }
        else if (g.genState == App::GenState::Running) {
            s += L"[";
            s += toW(g.gen ? g.gen->name() : "gen");
            s += L"] computing ";
            s += std::to_wstring(g.genStable);
            s += L" / ";
            s += std::to_wstring(g.genTarget);
            s += L" digits...  (Esc to cancel)";
        }
        else {
            s += toW(g.message);
        }

        RECT tr = sr; tr.left += 8; tr.top += 3;
        SetTextColor(hdc, RGB(200, 205, 215));
        DrawTextW(hdc, s.c_str(), -1, &tr,
            DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX |
            DT_END_ELLIPSIS);
    }
}

// --------------------------------------------------------------------
//  File I/O
// --------------------------------------------------------------------
static void refreshTitle() {
    std::wstring t = APP_TITLE;
    if (!g.path.empty()) t += L" - " + toW(g.path);
    if (g.dirty) t += L" *";
    SetWindowTextW(g.hwnd, t.c_str());
}

static void resetEditHistory() {
    g.undoStack.clear(); g.redoStack.clear();
    g.undoCursor.clear(); g.redoCursor.clear();
    g.lastAction = App::LastAction::None;
}

static void doNew() {
    g.path.clear();
    g.digits.clear();
    g.file = {};
    g.lazyMode = false;
    g.blockReader.clearCache();
    g.cursor = 0; g.anchor = 0; g.topLine = 0; g.dirty = false;
    g.lastConstantId = -1;
    g.openingConstant = false;
    resetEditHistory();
    g.message = "New file";
    refreshTitle();
    ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static bool doSaveTo(const std::string& p) {
    try {
        // DX Studio now writes one native representation: Packed.
        // Generator features remain available, but generated values are materialized
        // and stored as actual character data rather than generator descriptors.
        g.file = dx::encode(g.digits, "packed");
        const std::vector<uint8_t> bytes = dx::serialize(g.file);

        FILE* f = fopen(p.c_str(), "wb");
        if (!f) { g.message = "Cannot write " + p; return false; }
        const size_t written = fwrite(bytes.data(), 1, bytes.size(), f);
        const int closeResult = fclose(f);
        if (written != bytes.size() || closeResult != 0) {
            g.message = "Write failed: " + p;
            return false;
        }
        g.path = p;
        g.dirty = false;
        char buf[256];
        std::snprintf(buf, sizeof buf,
            "Saved %zu characters as native DX Packed -> %zu bytes",
            g.digits.size(), bytes.size());
        g.message = buf;
        refreshTitle();
        return true;
    }
    catch (const std::exception& e) {
        g.message = std::string("Save error: ") + e.what();
        return false;
    }
}

static void showBenchmarkReport(const std::string& report) {
    HWND w = CreateWindowExW(WS_EX_APPWINDOW, L"STATIC", L"DXFS Benchmark Report",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 920, 740, g.hwnd, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (!w) {
        MessageBoxW(g.hwnd, L"Could not create the benchmark report window.",
            L"DXFS Benchmark", MB_OK | MB_ICONERROR);
        return;
    }
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
        WS_VSCROLL | WS_HSCROLL | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
        8, 8, 888, 680, w, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!edit) {
        DestroyWindow(w);
        MessageBoxW(g.hwnd, L"Could not create the report text view.",
            L"DXFS Benchmark", MB_OK | MB_ICONERROR);
        return;
    }
    SetWindowTextA(edit, report.c_str());
    SendMessageW(edit, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), TRUE);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
}

static void runBenchmark() {
    try {
        constexpr size_t SAMPLE_COUNT = 100000;
        char temp[MAX_PATH] = {};
        DWORD n = GetTempPathA(MAX_PATH, temp);
        if (!n || n >= MAX_PATH) throw std::runtime_error("Cannot locate %TEMP%");
        std::string folder = std::string(temp) + "DXFS_Benchmark";
        CreateDirectoryA(folder.c_str(), nullptr);
        const std::string txtPath = folder + "\\random_sample.txt";
        const std::string dxPath = folder + "\\random_sample.dx";
        const std::string reportPath = folder + "\\benchmark_report.txt";

        std::random_device rd;
        const uint64_t seed = (uint64_t(rd()) << 32) ^ uint64_t(rd());
        std::mt19937_64 rng(seed);
        std::uniform_int_distribution<int> dist(32, 126);
        std::string sample;
        sample.reserve(SAMPLE_COUNT);
        for (size_t i = 0; i < SAMPLE_COUNT; ++i)
            sample.push_back(static_cast<char>(dist(rng)));

        std::array<uint64_t, 128> frequency{};
        uint64_t upper = 0, lower = 0, digits = 0, spaces = 0, symbols = 0;
        for (unsigned char ch : sample) {
            ++frequency[ch];
            if (ch >= 'A' && ch <= 'Z') ++upper;
            else if (ch >= 'a' && ch <= 'z') ++lower;
            else if (ch >= '0' && ch <= '9') ++digits;
            else if (ch == ' ') ++spaces;
            else ++symbols;
        }

        const auto encodeStart = std::chrono::steady_clock::now();
        dx::File encoded = dx::encode(sample, "packed");
        std::vector<uint8_t> dxBytes = dx::serialize(encoded);
        const auto encodeEnd = std::chrono::steady_clock::now();
        const auto decodeStart = std::chrono::steady_clock::now();
        auto decodedFile = dx::deserialize(dxBytes);
        if (!decodedFile) throw std::runtime_error("DX benchmark file failed validation");
        const std::string restored = dx::materialize(*decodedFile);
        const auto decodeEnd = std::chrono::steady_clock::now();
        const bool exact = restored == sample;
        const double encodeMs = std::chrono::duration<double, std::milli>(encodeEnd - encodeStart).count();
        const double decodeMs = std::chrono::duration<double, std::milli>(decodeEnd - decodeStart).count();

        {
            std::ofstream out(txtPath, std::ios::binary);
            if (!out || !out.write(sample.data(), (std::streamsize)sample.size()))
                throw std::runtime_error("Could not write benchmark TXT file");
        }
        {
            std::ofstream out(dxPath, std::ios::binary);
            if (!out || !out.write(reinterpret_cast<const char*>(dxBytes.data()),
                                   (std::streamsize)dxBytes.size()))
                throw std::runtime_error("Could not write benchmark DX file");
        }
        const uint64_t txtSize = (uint64_t)sample.size();
        const uint64_t dxSize = (uint64_t)dxBytes.size();
        const int64_t saved = (int64_t)txtSize - (int64_t)dxSize;
        const double savedPct = txtSize ? (double(saved) * 100.0 / double(txtSize)) : 0.0;

        std::ostringstream out;
        out << "DXFS NATIVE CHARACTER STORAGE BENCHMARK\r\n"
            << "==========================================\r\n\r\n"
            << "Generated sample: " << SAMPLE_COUNT << " printable ASCII characters\r\n"
            << "Random seed: " << seed << "\r\n"
            << "Alphabet: ASCII 32..126 (95 possible characters)\r\n"
            << "DX method: Packed, auto-selected decimal, 7-bit, adaptive alphabet, mixed-radix, DXH Huffman or DXP context payload\r\n"
            << "Round-trip: " << (exact ? "PASS - every byte reconstructed exactly" : "FAIL") << "\r\n\r\n"
            << "FILE SIZE COMPARISON\r\n"
            << "TXT file: " << txtSize << " bytes\r\n"
            << "DX file : " << dxSize << " bytes (including " << (dxBytes.size() - encoded.payload.size())
            << "-byte compact header and packed flag)\r\n"
            << "DX payload: " << encoded.payload.size() << " bytes\r\n"
            << "Difference (TXT - DX): " << saved << " bytes\r\n"
            << "Difference percentage: " << std::fixed << std::setprecision(3)
            << savedPct << "% (negative means DX is larger)\r\n"
            << "DX bits per character, including header: "
            << std::setprecision(5) << (double(dxSize) * 8.0 / double(SAMPLE_COUNT)) << "\r\n"
            << "Raw TXT bits per character: 8.00000\r\n"
            << "DX encode + serialize time: " << std::setprecision(3) << encodeMs << " ms\r\n"
            << "DX deserialize + render time: " << decodeMs << " ms\r\n"
            << "Decode throughput: " << std::setprecision(2)
            << (decodeMs > 0.0 ? (double(SAMPLE_COUNT) / (decodeMs / 1000.0) / 1000000.0) : 0.0)
            << " million characters/second\r\n\r\n"
            << "CHARACTER COMPOSITION\r\n"
            << "Uppercase letters: " << upper << "\r\n"
            << "Lowercase letters: " << lower << "\r\n"
            << "Digits: " << digits << "\r\n"
            << "Spaces: " << spaces << "\r\n"
            << "Punctuation / symbols: " << symbols << "\r\n"
            << "Total: " << (upper + lower + digits + spaces + symbols) << "\r\n\r\n"
            << "PER-CHARACTER FREQUENCY AND STORAGE CONTRIBUTION\r\n"
            << "Char  ASCII  Count  Frequency(%)  Raw(bytes)  DX(bits)  DX(ideal bytes)\r\n"
            << "-----------------------------------------------------------------------\r\n";
        for (int ch = 32; ch <= 126; ++ch) {
            const uint64_t count = frequency[(size_t)ch];
            if (!count) continue;
            out << " ";
            if (ch == 32) out << "<SP>";
            else out << "'" << char(ch) << "'";
            out << "   " << std::setw(3) << ch
                << "   " << std::setw(6) << count
                << "   " << std::setw(10) << std::setprecision(4)
                << (double(count) * 100.0 / double(SAMPLE_COUNT))
                << "   " << std::setw(10) << count
                << "   " << std::setw(8) << (count * 7)
                << "   " << std::setw(14) << std::setprecision(2)
                << (double(count) * 7.0 / 8.0) << "\r\n";
        }
        out << "\r\nCHARACTER-SET EFFICIENCY SWEEP (same 100,000-character length)\r\n"
            << "Alphabet  Flag  TXT bytes  DX bytes  DX payload  Saved bytes  Saved %\r\n"
            << "-----------------------------------------------------------------------\r\n";
        const std::array<std::string, 6> pools = {
            "AB", "0123456789", "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
            "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789",
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz",
            R"DX( !"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\]^_`abcdefghijklmnopqrstuvwxyz{|}~)DX"
        };
        for (const auto& pool : pools) {
            std::string probe;
            probe.reserve(SAMPLE_COUNT);
            for (size_t i = 0; i < SAMPLE_COUNT; ++i)
                probe.push_back(pool[(i * 37 + i / 11) % pool.size()]);
            dx::File probeFile = dx::encode(probe, "packed");
            const size_t probeSize = dx::serialize(probeFile).size();
            const int64_t probeSaved = int64_t(probe.size()) - int64_t(probeSize);
            out << std::setw(8) << pool.size()
                << "  " << std::setw(4) << unsigned(probeFile.payload.empty() ? 255 : probeFile.payload[0])
                << "  " << std::setw(9) << probe.size()
                << "  " << std::setw(8) << probeSize
                << "  " << std::setw(10) << probeFile.payload.size()
                << "  " << std::setw(11) << probeSaved
                << "  " << std::setw(7) << std::setprecision(3)
                << (double(probeSaved) * 100.0 / double(probe.size())) << "%\r\n";
        }
        out << "\r\nNOTES\r\n"
            << "- TXT stores each generated ASCII character as one byte.\r\n"
            << "- DX chooses the smallest of 7-bit, fixed-width alphabet indexes, and\r\n"
            << "  blockwise mixed-radix alphabet blocks, DXH frequency-adaptive Huffman, or DXP context-predictive arithmetic coding.\r\n"
            << "- The random printable sample usually uses the 7-bit path because its\r\n"
            << "  alphabet is too large for the alphabet-table overhead to pay off.\r\n"
            << "- Per-character DX byte values are theoretical fractional allocations;\r\n"
            << "  bit contributions are exact, but byte boundaries are shared.\r\n"
            << "- The DX size includes its container header, so small samples may\r\n"
            << "  show no saving or a size increase.\r\n"
            << "- This benchmark measures random printable ASCII, not all possible\r\n"
            << "  file contents or Unicode text.\r\n\r\n"
            << "Files saved in: " << folder << "\r\n"
            << "TXT: " << txtPath << "\r\n"
            << "DX : " << dxPath << "\r\n";
        const std::string report = out.str();
        {
            std::ofstream f(reportPath, std::ios::binary);
            f.write(report.data(), (std::streamsize)report.size());
        }
        showBenchmarkReport(report);
        g.message = exact ? "Benchmark complete - exact round-trip passed"
                          : "Benchmark failed - round-trip mismatch";
        InvalidateRect(g.hwnd, nullptr, FALSE);
    }
    catch (const std::exception& e) {
        MessageBoxA(g.hwnd, e.what(), "DXFS Benchmark Error", MB_OK | MB_ICONERROR);
    }
}

static bool doSaveAs() {
    wchar_t fn[MAX_PATH] = L"";
    if (!g.path.empty()) lstrcpynW(fn, toW(g.path).c_str(), MAX_PATH);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"DX Files (*.dx)\0*.dx\0";
    ofn.lpstrFile = fn;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"dx";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return false;
    return doSaveTo(toU8(fn));
}

static void doOpen() {
    if (g.opening || g.genState == App::GenState::Running) return;
    wchar_t fn[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"DX Files (*.dx)\0*.dx\0";
    ofn.lpstrFile = fn;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    const std::string path = toU8(fn);
    g.opening = true;
    g.openBuffer.clear();
    g.openPosition = 0;
    g.message = "Opening file in background...";
    g.openAlive = std::make_shared<std::atomic_bool>(true);
    refreshTitle();
    InvalidateRect(g.hwnd, nullptr, FALSE);
    const HWND hwnd = g.hwnd;
    const auto alive = g.openAlive;
    try {
        std::thread([hwnd, path, alive]() { loadFileWorker(hwnd, path, alive); }).detach();
    } catch (...) {
        g.opening = false;
        g.message = "Could not start file-loading worker";
        InvalidateRect(g.hwnd, nullptr, FALSE);
    }
}

// --------------------------------------------------------------------
//  Generators
// --------------------------------------------------------------------
static std::unique_ptr<SeriesGen> makeGen(int k, size_t n) {
    switch (k) {
    case 0: return std::unique_ptr<SeriesGen>(new PiGen(n));
    case 1: return std::unique_ptr<SeriesGen>(new EGen(n));
    case 2: return std::unique_ptr<SeriesGen>(new TauGen(n));
    case 3: return std::unique_ptr<SeriesGen>(new PhiGen(n));
    case 4: return std::unique_ptr<SeriesGen>(new SqrtGen(n, 2, "sqrt2", 4));
    case 5: return std::unique_ptr<SeriesGen>(new PrefixGen(n, 5, "gamma"));
    case 6: return std::unique_ptr<SeriesGen>(new PrefixGen(n, 6, "delta_feig"));
    case 7: return std::unique_ptr<SeriesGen>(new PrefixGen(n, 7, "alpha_feig"));
    case 8: return std::unique_ptr<SeriesGen>(new Zeta3Gen(n));
    }
    return nullptr;
}

static void startStreamingGen(int k, size_t n) {
    if (n == 0) { g.message = "Count must be > 0"; return; }
    if (n > MAX_BUFFER) n = MAX_BUFFER;

    uint8_t cid = (uint8_t)k;
    // γ, δ, α are hardcoded-prefix constants with a genuine cap.
    // π, e, τ, φ, √2, ζ(3) are computed and have no cap.
    if (cid == 5 || cid == 6 || cid == 7) {
        uint64_t cap = dx::constantMaxDigits(cid);
        if (n > cap) {
            char b[200];
            std::snprintf(b, sizeof b,
                "%s is only available up to %llu digits (hardcoded prefix); clamping.",
                dx::constantName(cid), (unsigned long long)cap);
            g.message = b;
            n = cap;
        }
    }

    auto gen = makeGen(k, n);
    if (!gen) { g.message = "Unknown generator"; return; }

    g.digits.clear();
    g.digits.reserve(n);
    g.lazyMode = false;
    g.blockReader.clearCache();
    g.cursor = 0; g.anchor = 0; g.topLine = 0;
    g.dirty = true;
    g.lastConstantId = -1;
    resetEditHistory();

    g.gen = std::move(gen);
    g.genTarget = n;
    g.genStable = 0;
    g.genRendered = 0;
    g.genState = App::GenState::Running;
    g.pendingGen = k;

    refreshTitle();
    updateScrollbar();
    SetTimer(g.hwnd, TIMER_GEN, 1, nullptr);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void doInstantGenLcg(size_t n, uint64_t seed) {
    if (n == 0) { g.message = "Count must be > 0"; return; }
    if (n > MAX_BUFFER) n = MAX_BUFFER;
    g.digits = dx::lcgDigits(seed, n);
    dx::File f; f.kind = dx::Kind::Lcg; f.count = g.digits.size();
    for (int i = 0; i < 8; ++i)
        f.payload.push_back((uint8_t)(seed >> (8 * i)));
    g.file = f;
    g.lazyMode = false;
    g.cursor = 0; g.anchor = 0; g.topLine = 0;
    g.dirty = true; g.lastConstantId = -1;
    resetEditHistory();
    g.message = "Generated LCG " + std::to_string(g.digits.size()) + " digits";
    refreshTitle(); ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void doInstantGenPattern(size_t n, const std::string& patRaw) {
    std::string pat = patRaw;
    try { pat = dx::normalizeDigitStream(patRaw); }
    catch (...) {}
    if (pat.empty()) { g.message = "Pattern must have digits"; return; }
    if (n > MAX_BUFFER) n = MAX_BUFFER;
    std::string sample;
    sample.reserve(n);
    for (size_t i = 0; i < n; ++i)
        sample.push_back(pat[i % pat.size()]);
    g.digits = sample;
    g.file = dx::encode(sample, "pattern");
    g.lazyMode = false;
    g.cursor = 0; g.anchor = 0; g.topLine = 0;
    g.dirty = true; g.lastConstantId = -1;
    resetEditHistory();
    g.message = "Generated pattern " + std::to_string(g.digits.size()) + " chars";
    refreshTitle(); ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// --------------------------------------------------------------------
//  Clipboard
// --------------------------------------------------------------------
static void doCopy() {
    uint64_t total = totalDigits();
    if (total == 0) { g.message = "Nothing to copy"; return; }
    std::string data;
    if (hasSelection()) {
        size_t lo, hi; selRange(lo, hi);
        if (g.lazyMode) data = g.blockReader.readRange(lo, hi - lo);
        else            data = g.digits.substr(lo, hi - lo);
    }
    else {
        data = g.lazyMode ? g.blockReader.readRange(0, total) : g.digits;
    }
    if (!OpenClipboard(g.hwnd)) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, data.size() + 1);
    if (h) {
        char* p = (char*)GlobalLock(h);
        memcpy(p, data.data(), data.size());
        p[data.size()] = '\0';
        GlobalUnlock(h);
        SetClipboardData(CF_TEXT, h);
    }
    CloseClipboard();
    g.message = "Copied " + std::to_string(data.size()) + " chars";
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void doPaste() {
    if (!IsClipboardFormatAvailable(CF_TEXT)) { g.message = "Clipboard empty"; return; }
    if (!OpenClipboard(g.hwnd)) return;
    std::string raw;
    HANDLE h = GetClipboardData(CF_TEXT);
    if (h) {
        const char* p = (const char*)GlobalLock(h);
        if (p) { raw = p; GlobalUnlock(h); }
    }
    CloseClipboard();

    std::string txt = raw;
    for (unsigned char ch : txt) {
        if (ch < 32 || ch > 126) {
            g.message = "Clipboard contains unsupported non-printable or non-ASCII text";
            return;
        }
    }
    if (txt.empty()) { g.message = "Clipboard has no printable ASCII characters"; return; }

    ensureEditable();
    beginEdit(false);
    if (hasSelection()) {
        size_t lo, hi; selRange(lo, hi);
        g.digits.erase(lo, hi - lo);
        g.cursor = lo;
        g.anchor = lo;
    }
    if ((uint64_t)g.digits.size() + txt.size() > MAX_BUFFER) {
        g.message = "Buffer size limit exceeded"; return;
    }
    g.digits.insert(g.cursor, txt);
    g.cursor += txt.size();
    g.anchor = g.cursor;
    g.dirty = true;
    g.cursorVisible = true;
    g.message = "Pasted " + std::to_string(txt.size()) + " chars";
    ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void doSelectAll() {
    uint64_t total = totalDigits();
    g.anchor = 0;
    g.cursor = (size_t)total;
    ensureCursorVisible();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// --------------------------------------------------------------------
//  Input bar
// --------------------------------------------------------------------
static void showBar(App::Bar b, const std::string& prompt,
    const std::string& initial = "") {
    g.bar = b; g.barPrompt = prompt; g.barText = initial;
    InvalidateRect(g.hwnd, nullptr, FALSE);
}
static void hideBar() {
    g.bar = App::Bar::None;
    g.barPrompt.clear(); g.barText.clear();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

static void findNextFrom(size_t from) {
    if (g.lastFind.empty()) { g.message = "Nothing to find"; return; }
    std::string hay = g.lazyMode ? g.blockReader.readRange(0, g.blockReader.count())
        : g.digits;
    size_t pos = hay.find(g.lastFind, from);
    if (pos == std::string::npos) pos = hay.find(g.lastFind, 0);
    if (pos != std::string::npos) {
        g.cursor = pos;
        g.anchor = pos + g.lastFind.size();
        ensureCursorVisible();
        g.message = "Found at offset " + std::to_string(pos);
    }
    else {
        g.message = "Not found: " + g.lastFind;
    }
}

static void commitBar() {
    App::Bar b = g.bar;
    std::string text = g.barText;
    hideBar();
    switch (b) {
    case App::Bar::Find:
        g.lastFind = text;
        findNextFrom(0);
        break;
    case App::Bar::Jump:
        try {
            size_t n = (size_t)std::stoull(text);
            uint64_t total = totalDigits();
            if (total == 0) n = 0;
            else if ((uint64_t)n > total) n = (size_t)total;
            g.cursor = n;
            g.anchor = n;
            ensureCursorVisible();
            g.message = "Jumped to offset " + std::to_string(n);
        }
        catch (...) { g.message = "Invalid offset"; }
        break;
    case App::Bar::GenCount:
        try {
            size_t n = (size_t)std::stoull(text);
            if (n == 0) { g.message = "Count must be > 0"; break; }
            if (g.pendingGen == IDM_GEN_LCG) {
                g.pendingGenCount = n;
                showBar(App::Bar::GenPattern, "seed: ", "42");
            }
            else if (g.pendingGen == IDM_GEN_PATTERN) {
                g.pendingGenCount = n;
                showBar(App::Bar::GenPattern, "pattern: ", "3141592653");
            }
            else {
                startStreamingGen(g.pendingGen, n);
                g.pendingGen = 0;
            }
        }
        catch (...) { g.message = "Invalid count"; }
        break;
    case App::Bar::GenPattern:
        try {
            if (g.pendingGen == IDM_GEN_LCG) {
                uint64_t seed = std::strtoull(text.c_str(), nullptr, 10);
                doInstantGenLcg(g.pendingGenCount, seed);
            }
            else if (g.pendingGen == IDM_GEN_PATTERN) {
                doInstantGenPattern(g.pendingGenCount, text);
            }
        }
        catch (...) { g.message = "Invalid"; }
        g.pendingGen = 0;
        g.pendingGenCount = 0;
        break;
    default: break;
    }
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// --------------------------------------------------------------------
//  Menu
// --------------------------------------------------------------------
static HMENU buildMenu() {
    HMENU file = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, IDM_NEW, L"&New\tCtrl+N");
    AppendMenuW(file, MF_STRING, IDM_OPEN, L"&Open...\tCtrl+O");
    AppendMenuW(file, MF_STRING, IDM_SAVE, L"&Save\tCtrl+S");
    AppendMenuW(file, MF_STRING, IDM_SAVEAS, L"Save &As...\tCtrl+Shift+S");
    AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file, MF_STRING, IDM_EXIT, L"E&xit");

    HMENU edit = CreatePopupMenu();
    AppendMenuW(edit, MF_STRING, IDM_UNDO, L"&Undo\tCtrl+Z");
    AppendMenuW(edit, MF_STRING, IDM_REDO, L"&Redo\tCtrl+Y");
    AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(edit, MF_STRING, IDM_SELALL, L"Select &All\tCtrl+A");
    AppendMenuW(edit, MF_STRING, IDM_COPY, L"&Copy\tCtrl+C");
    AppendMenuW(edit, MF_STRING, IDM_PASTE, L"&Paste\tCtrl+V");
    AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(edit, MF_STRING, IDM_FIND, L"&Find...\tCtrl+F");
    AppendMenuW(edit, MF_STRING, IDM_FINDNEXT, L"Find &Next\tF3");
    AppendMenuW(edit, MF_STRING, IDM_JUMP, L"&Jump to offset...\tCtrl+G");

    HMENU gen = CreatePopupMenu();
    AppendMenuW(gen, MF_STRING, genId(0), L"First N digits of &pi");
    AppendMenuW(gen, MF_STRING, genId(1), L"First N digits of &e");
    AppendMenuW(gen, MF_STRING, genId(2), L"First N digits of &tau");
    AppendMenuW(gen, MF_STRING, genId(3), L"First N digits of &phi");
    AppendMenuW(gen, MF_STRING, genId(4), L"First N digits of sqrt(&2)");
    AppendMenuW(gen, MF_STRING, genId(5), L"First N digits of &gamma");
    AppendMenuW(gen, MF_STRING, genId(6), L"First N digits of Feigenbaum &delta");
    AppendMenuW(gen, MF_STRING, genId(7), L"First N digits of Feigenbaum &alpha");
    AppendMenuW(gen, MF_STRING, genId(8), L"First N digits of &zeta(3)");
    AppendMenuW(gen, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(gen, MF_STRING, IDM_GEN_LCG, L"&Random (LCG)");
    AppendMenuW(gen, MF_STRING, IDM_GEN_PATTERN, L"Repeating &pattern");

    HMENU tools = CreatePopupMenu();
    AppendMenuW(tools, MF_STRING, IDM_BENCHMARK, L"&Benchmark character storage...");

    HMENU help = CreatePopupMenu();
    AppendMenuW(help, MF_STRING, IDM_INFO, L"&Info");
    AppendMenuW(help, MF_STRING, IDM_ABOUT, L"&About");

    HMENU root = CreateMenu();
    AppendMenuW(root, MF_POPUP, (UINT_PTR)file, L"&File");
    AppendMenuW(root, MF_POPUP, (UINT_PTR)edit, L"&Edit");
    AppendMenuW(root, MF_POPUP, (UINT_PTR)gen, L"&Generate");
    AppendMenuW(root, MF_POPUP, (UINT_PTR)tools, L"&Tools");
    AppendMenuW(root, MF_POPUP, (UINT_PTR)help, L"&Help");
    return root;
}

// --------------------------------------------------------------------
//  Movement
// --------------------------------------------------------------------
static void moveCursor(int direction, long long amount, bool extend) {
    long long pos = (long long)g.cursor;
    long long total = (long long)totalDigits();
    pos += (direction < 0) ? -amount : amount;
    if (pos < 0) pos = 0;
    if (pos > total) pos = total;
    g.cursor = (size_t)pos;
    if (!extend) g.anchor = g.cursor;
}
static void moveCursorLineStart(bool extend) {
    g.cursor = (g.cursor / DPR) * DPR;
    if ((uint64_t)g.cursor > totalDigits()) g.cursor = (size_t)totalDigits();
    if (!extend) g.anchor = g.cursor;
}
static void moveCursorLineEnd(bool extend) {
    size_t lineEnd = (g.cursor / DPR + 1) * DPR;
    uint64_t total = totalDigits();
    g.cursor = (size_t)(std::min)((uint64_t)lineEnd, total);
    if (!extend) g.anchor = g.cursor;
}
static void moveCursorFileStart(bool extend) {
    g.cursor = 0; g.topLine = 0;
    if (!extend) g.anchor = 0;
}
static void moveCursorFileEnd(bool extend) {
    uint64_t total = totalDigits();
    g.cursor = (size_t)total;
    if (!extend) g.anchor = g.cursor;
    int rows = gridRowsVisible();
    size_t totalLines = (size_t)((total + DPR - 1) / DPR);
    g.topLine = totalLines > (size_t)rows ? totalLines - (size_t)rows : 0;
}

// --------------------------------------------------------------------
//  WndProc
// --------------------------------------------------------------------
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g.hwnd = hwnd;
        g.benchmarkButton = CreateWindowExW(0, L"BUTTON", L"Benchmark",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, 112, 28, hwnd, (HMENU)IDM_BENCHMARK,
            GetModuleHandleW(nullptr), nullptr);
        createFont();
        measureFont();
        SetTimer(hwnd, TIMER_CARET, 530, nullptr);
        updateScrollbar();
        return 0;

    case WM_SIZE:
        g.clientW = LOWORD(lp);
        g.clientH = HIWORD(lp);
        if (g.benchmarkButton)
            MoveWindow(g.benchmarkButton, (std::max)(8, g.clientW - 124), 6, 116, 28, TRUE);
        ensureCursorVisible();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = 720;
        mmi->ptMinTrackSize.y = 480;
        return 0;
    }

    case WM_OPEN_READY: {
        std::unique_ptr<OpenResult> result(reinterpret_cast<OpenResult*>(lp));
        if (!result) return 0;
        if (!result->error.empty()) {
            g.opening = false;
            g.openBuffer.clear();
            g.message = "Open error: " + result->error;
            refreshTitle();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        g.path = result->path;
        g.file = result->file;
        g.cursor = 0; g.anchor = 0; g.topLine = 0;
        g.dirty = false;
        g.lastConstantId = (g.file.kind == dx::Kind::Constant && !g.file.payload.empty())
            ? (int)g.file.payload[0] : -1;
        resetEditHistory();
        if (result->constant) {
            const dx::File savedFile = result->file;
            const int constantId = (int)savedFile.payload[0];
            const bool hasDecimal = savedFile.payload.size() >= 2;
            const size_t generatedCount = (size_t)savedFile.count - (hasDecimal ? 1u : 0u);
            if (savedFile.count == 0 || savedFile.count > MAX_BUFFER || generatedCount == 0 ||
                (hasDecimal && (savedFile.payload[1] == 0 || savedFile.payload[1] >= savedFile.count))) {
                g.opening = false;
                g.message = "Constant file digit count is outside the supported range";
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            g.path = result->path;
            g.file = savedFile;
            g.opening = false;
            g.openingConstant = true;
            g.openingConstantDot = hasDecimal ? (int)savedFile.payload[1] : -1;
            startStreamingGen(constantId, generatedCount);
            g.file = savedFile;
            g.path = result->path;
            g.dirty = false;
            g.lastConstantId = -1;
            g.message = std::string("Recalculating ") + dx::constantName((uint8_t)constantId) + " while opening...";
            refreshTitle();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (result->lazy) {
            g.blockReader = std::move(result->blockReader);
            g.digits.clear();
            g.lazyMode = true;
            g.opening = false;
            g.message = "Opened DXF2 lazy: " + std::to_string(g.blockReader.count()) +
                " chars in " + std::to_string(g.blockReader.blockCount()) + " blocks";
            refreshTitle();
            ensureCursorVisible();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        g.lazyMode = false;
        g.blockReader.clearCache();
        g.openBuffer = std::move(result->digits);
        g.openPosition = 0;
        g.digits.clear();
        g.digits.reserve(g.openBuffer.size());
        g.opening = true;
        if (g.openBuffer.empty()) {
            g.opening = false;
            g.message = "Opened empty file";
            refreshTitle();
            InvalidateRect(hwnd, nullptr, FALSE);
        } else {
            g.message = "Rendering decoded digits...";
            SetTimer(hwnd, TIMER_OPEN, 1, nullptr);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_CARET) {
            g.cursorVisible = !g.cursorVisible;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == TIMER_OPEN && g.opening && !g.openBuffer.empty()) {
            const size_t remaining = g.openBuffer.size() - g.openPosition;
            const size_t take = (std::min)(OPEN_RENDER_STEP, remaining);
            g.digits.append(g.openBuffer, g.openPosition, take);
            g.openPosition += take;
            updateScrollbar();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (g.openPosition >= g.openBuffer.size()) {
                KillTimer(hwnd, TIMER_OPEN);
                g.openBuffer.clear();
                g.openPosition = 0;
                g.opening = false;
                g.dirty = false;
                g.cursor = 0; g.anchor = 0; g.topLine = 0;
                g.message = "Opened " + std::to_string(g.digits.size()) +
                    " chars (" + dx::kindName(g.file.kind) + ")";
                refreshTitle();
                ensureCursorVisible();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == TIMER_GEN && g.genState == App::GenState::Running && g.gen) {
            DWORD start = GetTickCount();
            size_t stable = g.genStable;
            while (GetTickCount() - start < GEN_SLICE_MS) {
                stable = g.gen->step(GEN_ITER_PER_CHK);
                if (g.gen->done()) break;
            }
            if (g.gen->done()) stable = g.gen->target();
            if (stable > g.genTarget) stable = g.genTarget;
            g.genStable = stable;

            const bool finished = g.gen->done();
            if (stable > 0 && (finished || stable >= g.genRendered + GEN_RENDER_STEP)) {
                std::string snapshot = g.gen->digits(stable);
                if (g.openingConstant && g.openingConstantDot > 0 &&
                    (size_t)g.openingConstantDot <= snapshot.size())
                    snapshot.insert((size_t)g.openingConstantDot, 1, '.');
                g.digits.swap(snapshot);
                g.genRendered = stable;
                g.cursor = g.digits.size();
                g.anchor = g.cursor;
                g.cursorVisible = true;
                ensureCursorVisible();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                InvalidateRect(hwnd, nullptr, FALSE);
            }

            if (finished) {
                KillTimer(hwnd, TIMER_GEN);
                g.cursor = g.digits.size();
                g.anchor = g.cursor;
                g.dirty = !g.openingConstant;
                g.lastConstantId = (int)g.gen->constantId();
                g.openingConstant = false;
                g.openingConstantDot = -1;
                g.genState = App::GenState::Idle;
                g.gen.reset();
                ensureCursorVisible();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;

    case WM_ERASEBKGND: return 1;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && g.panning) {
            SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
            return TRUE;
        }
        break;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, memBmp);
        paint(memDC, w, h);
        BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        int steps = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 3;
        int rows = gridRowsVisible();
        uint64_t total = totalDigits();
        int totalLines = total == 0 ? 1 : int((total + DPR - 1) / DPR);
        int maxTop = (std::max)(0, totalLines - rows);
        int newTop = (int)g.topLine - steps;
        if (newTop < 0) newTop = 0;
        if (newTop > maxTop) newTop = maxTop;
        if ((size_t)newTop != g.topLine) {
            g.topLine = (size_t)newTop;
            updateScrollbar();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_VSCROLL: {
        int code = LOWORD(wp);
        int rows = gridRowsVisible();
        uint64_t total = totalDigits();
        int totalLines = total == 0 ? 1 : int((total + DPR - 1) / DPR);
        int maxTop = (std::max)(0, totalLines - rows);
        int newTop = (int)g.topLine;
        switch (code) {
        case SB_LINEUP:   newTop -= 1;    break;
        case SB_LINEDOWN: newTop += 1;    break;
        case SB_PAGEUP:   newTop -= rows; break;
        case SB_PAGEDOWN: newTop += rows; break;
        case SB_TOP:      newTop = 0;     break;
        case SB_BOTTOM:   newTop = maxTop;break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            SCROLLINFO si = {}; si.cbSize = sizeof(si); si.fMask = SIF_TRACKPOS;
            GetScrollInfo(hwnd, SB_VERT, &si);
            newTop = si.nTrackPos;
            break;
        }
        }
        if (newTop < 0) newTop = 0;
        if (newTop > maxTop) newTop = maxTop;
        if ((size_t)newTop != g.topLine) {
            g.topLine = (size_t)newTop;
            updateScrollbar();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MBUTTONDOWN:
        g.panning = true;
        g.panAnchorY = GET_Y_LPARAM(lp);
        g.panAnchorTop = g.topLine;
        SetCapture(hwnd);
        SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
        return 0;
    case WM_MBUTTONUP:
        if (g.panning) { g.panning = false; ReleaseCapture(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;

    case WM_MOUSEMOVE:
        if (g.panning) {
            int lines = (GET_Y_LPARAM(lp) - g.panAnchorY) / g.lineH;
            int rows = gridRowsVisible();
            uint64_t total = totalDigits();
            int totalLines = total == 0 ? 1 : int((total + DPR - 1) / DPR);
            int maxTop = (std::max)(0, totalLines - rows);
            long long newTop = (long long)g.panAnchorTop - lines;
            if (newTop < 0) newTop = 0;
            if (newTop > maxTop) newTop = maxTop;
            if ((size_t)newTop != g.topLine) {
                g.topLine = (size_t)newTop;
                updateScrollbar();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (g.selecting) {
            int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
            int statusH = g.lineH + 4;
            int barH = (g.bar != App::Bar::None) ? g.lineH + 8 : 0;
            int gridTop = 40;
            int gridBottom = g.clientH - statusH - barH - 4;
            if (my < gridTop) my = gridTop;
            if (my >= gridBottom) my = gridBottom - 1;
            int r = (my - gridTop) / g.lineH;
            size_t line = g.topLine + (size_t)r;
            size_t start = line * DPR;
            int x = mx - 8;
            int c = 0;
            if (x > 0) {
                while (c < DPR - 1 && digitX(c + 1) * g.charW <= x) c++;
            }
            uint64_t total = totalDigits();
            uint64_t idx = (uint64_t)start + (uint64_t)c;
            if (idx > total) idx = total;
            g.cursor = (size_t)idx;
            if (my <= gridTop + g.lineH && g.topLine > 0) g.topLine--;
            int rows = gridRowsVisible();
            size_t totalLines = (size_t)((total + DPR - 1) / DPR);
            if (my >= gridBottom - g.lineH && g.topLine + (size_t)rows < totalLines) g.topLine++;
            updateScrollbar();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        return 0;

    case WM_CAPTURECHANGED:
        if (g.panning) { g.panning = false; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;

    case WM_LBUTTONDOWN: {
        if (g.opening || g.genState == App::GenState::Running) return 0;
        int mx = GET_X_LPARAM(lp);
        int my = GET_Y_LPARAM(lp);
        int statusH = g.lineH + 4;
        int barH = (g.bar != App::Bar::None) ? g.lineH + 8 : 0;
        int gridTop = 40;
        int gridBottom = g.clientH - statusH - barH - 4;
        if (my < gridTop || my >= gridBottom) return 0;
        int r = (my - gridTop) / g.lineH;
        size_t line = g.topLine + (size_t)r;
        size_t start = line * DPR;
        int x = mx - 8;
        uint64_t total = totalDigits();
        size_t idx;
        if (x < 0) idx = (size_t)(std::min)((uint64_t)start, total);
        else {
            int c = 0;
            while (c < DPR - 1 && digitX(c + 1) * g.charW <= x) c++;
            uint64_t v = (uint64_t)start + (uint64_t)c;
            idx = (size_t)(std::min)(v, total);
        }
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        g.cursor = idx;
        if (!shift) g.anchor = idx;
        g.selecting = true;
        g.cursorVisible = true;
        SetCapture(hwnd);
        ensureCursorVisible();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
        if (g.selecting) {
            g.selecting = false;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_KEYDOWN: {
        if (g.opening) return 0;
        if (g.bar != App::Bar::None) {
            if (wp == VK_ESCAPE) { hideBar(); return 0; }
            if (wp == VK_RETURN) { commitBar(); return 0; }
            if (wp == VK_BACK) {
                if (!g.barText.empty()) g.barText.pop_back();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }

        if (g.genState == App::GenState::Running) {
            if (wp == VK_ESCAPE) {
                g.openingConstant = false;
                KillTimer(hwnd, TIMER_GEN);
                g.genState = App::GenState::Idle;
                g.gen.reset();
                g.genStable = 0; g.genTarget = 0; g.pendingGen = 0;
                g.message = "Generation cancelled";
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        g.cursorVisible = true;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

        if (ctrl) {
            switch (wp) {
            case 'Z': doUndo(); return 0;
            case 'Y': doRedo(); return 0;
            case 'A': doSelectAll(); return 0;
            case 'C': doCopy(); return 0;
            case 'V': doPaste(); return 0;
            case 'N': PostMessageW(hwnd, WM_COMMAND, IDM_NEW, 0); return 0;
            case 'O': PostMessageW(hwnd, WM_COMMAND, IDM_OPEN, 0); return 0;
            case 'S':
                PostMessageW(hwnd, WM_COMMAND, shift ? IDM_SAVEAS : IDM_SAVE, 0);
                return 0;
            case 'F': PostMessageW(hwnd, WM_COMMAND, IDM_FIND, 0); return 0;
            case 'G': PostMessageW(hwnd, WM_COMMAND, IDM_JUMP, 0); return 0;
            case VK_HOME: moveCursorFileStart(shift); ensureCursorVisible(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
            case VK_END:  moveCursorFileEnd(shift);   ensureCursorVisible(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
            }
        }

        if (wp == VK_F3) { findNextFrom(g.cursor + 1); InvalidateRect(hwnd, nullptr, FALSE); return 0; }

        switch (wp) {
        case VK_LEFT:  moveCursor(-1, 1, shift); break;
        case VK_RIGHT: moveCursor(+1, 1, shift); break;
        case VK_UP:    moveCursor(-1, DPR, shift); break;
        case VK_DOWN:  moveCursor(+1, DPR, shift); break;
        case VK_HOME:  moveCursorLineStart(shift); break;
        case VK_END:   moveCursorLineEnd(shift); break;
        case VK_PRIOR: moveCursor(-1, (long long)DPR * 20, shift); break;
        case VK_NEXT:  moveCursor(+1, (long long)DPR * 20, shift); break;
        case VK_BACK:
            if (hasSelection() || g.cursor > 0) {
                ensureEditable();
                beginEdit(true);
                if (hasSelection()) {
                    size_t lo, hi; selRange(lo, hi);
                    g.digits.erase(lo, hi - lo);
                    g.cursor = lo; g.anchor = lo;
                }
                else {
                    g.digits.erase(g.digits.begin() + (ptrdiff_t)(g.cursor - 1));
                    g.cursor--; g.anchor = g.cursor;
                }
                g.dirty = true;
            }
            break;
        case VK_DELETE:
            if (hasSelection() || (uint64_t)g.cursor < totalDigits()) {
                ensureEditable();
                beginEdit(true);
                if (hasSelection()) {
                    size_t lo, hi; selRange(lo, hi);
                    g.digits.erase(lo, hi - lo);
                    g.cursor = lo; g.anchor = lo;
                }
                else {
                    g.digits.erase(g.digits.begin() + (ptrdiff_t)g.cursor);
                }
                g.dirty = true;
            }
            break;
        case VK_INSERT:
            g.insert = !g.insert;
            g.message = g.insert ? "Insert mode" : "Overwrite mode";
            break;
        default: break;
        }
        ensureCursorVisible();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_CHAR: {
        if (g.opening) return 0;
        if (g.bar != App::Bar::None) {
            if (wp >= 32 && wp < 127) {
                g.barText += (char)wp;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (g.genState == App::GenState::Running) return 0;
        // DX Studio edits printable ASCII text and digit streams.
        // The native Packed writer preserves each accepted byte exactly.
        if (wp < 32 || wp > 126) return 0;
        const char ch = static_cast<char>(wp);

        if (totalDigits() >= MAX_BUFFER) {
            g.message = "Buffer size limit reached";
            return 0;
        }
        ensureEditable();
        beginEdit(true);
        if (hasSelection()) {
            size_t lo, hi; selRange(lo, hi);
            g.digits.erase(lo, hi - lo);
            g.cursor = lo;
            g.anchor = lo;
        }
        if (g.insert) {
            g.digits.insert(g.digits.begin() + (ptrdiff_t)g.cursor, ch);
            g.cursor++;
        }
        else {
            if (g.cursor < g.digits.size()) g.digits[g.cursor] = ch;
            else g.digits.push_back(ch);
            g.cursor++;
        }
        if (g.cursor > g.digits.size()) g.cursor = g.digits.size();
        g.anchor = g.cursor;
        g.dirty = true;
        g.cursorVisible = true;
        ensureCursorVisible();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_COMMAND: {
        if (g.opening) return 0;
        int id = LOWORD(wp);
        if (g.genState == App::GenState::Running) {
            if (id == IDM_EXIT) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }

        if (id >= IDM_GEN_BASE && id < IDM_GEN_BASE + 9) {
            g.pendingGen = id - IDM_GEN_BASE;
            g.pendingGenCount = 0;
            showBar(App::Bar::GenCount, "Count: ", "100000");
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDM_GEN_LCG) {
            g.pendingGen = IDM_GEN_LCG;
            showBar(App::Bar::GenCount, "Count: ", "100000");
            return 0;
        }
        if (id == IDM_GEN_PATTERN) {
            g.pendingGen = IDM_GEN_PATTERN;
            showBar(App::Bar::GenCount, "Count: ", "100000");
            return 0;
        }

        switch (id) {
        case IDM_NEW:  doNew(); break;
        case IDM_OPEN: doOpen(); break;
        case IDM_SAVE:
            if (g.lazyMode) ensureEditable();
            if (g.path.empty()) doSaveAs(); else doSaveTo(g.path);
            break;
        case IDM_SAVEAS:
            if (g.lazyMode) ensureEditable();
            doSaveAs();
            break;
        case IDM_EXIT: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
        case IDM_UNDO: doUndo(); break;
        case IDM_REDO: doRedo(); break;
        case IDM_SELALL: doSelectAll(); break;
        case IDM_COPY: doCopy(); break;
        case IDM_PASTE: doPaste(); break;
        case IDM_FIND:     showBar(App::Bar::Find, "Find: ", g.lastFind); break;
        case IDM_FINDNEXT: findNextFrom(g.cursor + 1); break;
        case IDM_JUMP:     showBar(App::Bar::Jump, "Jump to offset: "); break;
        case IDM_BENCHMARK:
            runBenchmark();
            break;
        case IDM_INFO: {
            char buf[640];
            std::snprintf(buf, sizeof buf,
                "lazy=%s\ncodec=%s\ntotal chars=%llu\neffective=%.2f\n"
                "payload=%zu B\nmode=%s\ncursor=%zu\nconstant-id=%d\ncache=%zu/%u\nstate=%s",
                g.lazyMode ? "yes" : "no", dx::kindName(g.file.kind),
                (unsigned long long)totalDigits(),
                dx::effectiveDigitCount(g.digits),
                g.file.payload.size(), g.mode.c_str(),
                g.cursor, g.lastConstantId,
                g.lazyMode ? g.blockReader.cachedBlockCount() : (size_t)0,
                g.lazyMode ? g.blockReader.blockCount() : 0u,
                g.dirty ? "modified" : "saved");
            MessageBoxA(hwnd, buf, "DX Studio - Info", MB_OK | MB_ICONINFORMATION);
            break;
        }
        case IDM_ABOUT:
            MessageBoxW(hwnd,
                L"DX Studio — DXFS editor\n\n"
                L"ASCII character editing with selection, undo, and\n"
                L"streaming generation of 9 mathematical constants.\n\n"
                L"Dots count as half a digit in the density statistic.\n\n"
                L"Ctrl+Z/Y undo/redo   Ctrl+A select all\n"
                L"Ctrl+C/V copy/paste  Ctrl+F F3 find\n"
                L"Ctrl+G jump          Ctrl+Home/End file ends\n"
                L"Ins insert/overwrite  Middle-drag scroll",
                L"About DX Studio", MB_OK | MB_ICONINFORMATION);
            break;
        // All saves use the native Packed representation. Generation modes remain intact.
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_CLOSE:
        if (g.genState == App::GenState::Running) {
            if (MessageBoxW(hwnd, L"A generation is running. Cancel and quit?",
                L"DX Studio", MB_YESNO | MB_ICONWARNING) != IDYES) return 0;
            KillTimer(hwnd, TIMER_GEN);
            g.genState = App::GenState::Idle;
            g.gen.reset();
        }
        if (g.dirty) {
            if (MessageBoxW(hwnd, L"Unsaved changes. Quit anyway?",
                L"DX Studio", MB_YESNO | MB_ICONWARNING) != IDYES) return 0;
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (g.openAlive) g.openAlive->store(false);
        KillTimer(hwnd, TIMER_CARET);
        KillTimer(hwnd, TIMER_GEN);
        KillTimer(hwnd, TIMER_OPEN);
        if (g.hFont) DeleteObject(g.hFont);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_IBEAM);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = APP_CLASS;
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hIconSm = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    HMENU menu = buildMenu();
    HWND hwnd = CreateWindowExW(
        0, APP_CLASS, APP_TITLE,
        WS_OVERLAPPEDWINDOW | WS_VSCROLL,
        CW_USEDEFAULT, CW_USEDEFAULT, 1100, 720,
        nullptr, menu, hInst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}