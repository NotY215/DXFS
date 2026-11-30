#include "dx/format.hpp"
#include "dx/blockstore.hpp"
#include "dx/bigint.hpp"

#include <QAbstractScrollArea>
#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QRegularExpression>
#include <QStringList>
#include <QCloseEvent>
#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMenu>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTimer>
#include <QToolBar>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QSaveFile>
#include <QStatusBar>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int DigitsPerRow = 80;

struct LoadedDocument {
    QString digits;
    std::shared_ptr<dx::BlockReader> lazyReader;
    uint64_t count = 0;
    int generatorId = -1;
};

LoadedDocument readDxFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(file.errorString().toStdString());
    const QByteArray raw = file.readAll();
    std::vector<uint8_t> bytes(raw.begin(), raw.end());
    LoadedDocument document;
    if (raw.startsWith("DXF2")) {
        auto reader = std::make_shared<dx::BlockReader>();
        std::string error;
        if (!reader->open(bytes, &error)) throw std::runtime_error(error);
        document.count = reader->count();
        document.lazyReader = std::move(reader);
        return document;
    }
    std::string digits;
    if (raw.startsWith("DXF1")) {
        if (raw.size() < 4) throw std::runtime_error("Truncated DXFS container.");
        std::string error;
        auto decoded = dx::deserialize(bytes, &error);
        if (!decoded) throw std::runtime_error(error);
        digits = dx::materialize(*decoded);
        if (decoded->kind == dx::Kind::Constant && !decoded->payload.empty())
            document.generatorId = int(decoded->payload.front());
    } else {
        digits = dx::normalizeDigitStream(std::string(raw.constData(), size_t(raw.size())));
        if (digits.empty() && !raw.isEmpty())
            throw std::runtime_error("The selected file is neither a DXFS container nor a valid digit stream.");
    }
    document.count = digits.size();
    document.digits = QString::fromStdString(digits);
    return document;
}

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
        std::string s = r.toDecimal(target_);
        if (s.size() > n) s.resize(n);
        return s;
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
        std::string s = r.toDecimal(target_);
        if (s.size() > n) s.resize(n);
        return s;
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


class DigitView final : public QAbstractScrollArea {
public:
    explicit DigitView(QWidget* parent = nullptr) : QAbstractScrollArea(parent) {
        QFont editorFont("Consolas", 14);
        editorFont.setStyleHint(QFont::Monospace);
        setFont(editorFont);
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::StrongFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
        caretTimer_.setInterval(530);
        connect(&caretTimer_, &QTimer::timeout, this, [this] { caretVisible_ = !caretVisible_; viewport()->update(); });
        caretTimer_.start();
    }

    void setDigits(QString digits) {
        lazyReader_.reset();
        lazyCount_ = 0;
        digits_ = std::move(digits);
        cursor_ = 0;
        anchor_ = 0;
        undoStack_.clear();
        redoStack_.clear();
        matchStart_ = -1;
        matchLength_ = 0;
        updateScrollbars();
        viewport()->update();
    }

    const QString& digits() const { return digits_; }
    void setLazyReader(std::shared_ptr<dx::BlockReader> reader, uint64_t count) {
        lazyReader_ = std::move(reader); lazyCount_ = count; digits_.clear(); cursor_ = 0; anchor_ = 0;
        undoStack_.clear(); redoStack_.clear(); updateScrollbars(); viewport()->update();
    }
    bool isLazy() const { return bool(lazyReader_); }
    bool insertMode() const { return insertMode_; }
    uint64_t cursorPosition() const { return uint64_t(cursor_) + 1; }
    void setOnStateChange(std::function<void()> callback) { onStateChange_ = std::move(callback); }
    uint64_t totalCount() const { return lazyReader_ ? lazyCount_ : uint64_t(digits_.size()); }
    QString materializeAll() const {
        if (!lazyReader_) return digits_;
        return QString::fromStdString(lazyReader_->readRange(0, lazyCount_));
    }
    void appendDigits(const QString& chunk) { digits_ += chunk; cursor_ = digits_.size(); anchor_ = cursor_; updateScrollbars(); verticalScrollBar()->setValue(verticalScrollBar()->maximum()); if (onStateChange_) onStateChange_(); viewport()->update(); }
    void setOnChange(std::function<void()> callback) { onChange_ = std::move(callback); }

    void selectAll() { if (lazyReader_) return; anchor_ = 0; cursor_ = digits_.size(); if (onStateChange_) onStateChange_(); viewport()->update(); }
    void copySelection() const {
        if (anchor_ != cursor_) QApplication::clipboard()->setText(digits_.mid(int(std::min(anchor_, cursor_)), int(std::abs(cursor_ - anchor_))));
    }
    void cutSelection() { if (anchor_ != cursor_) { copySelection(); replaceSelection(QString()); } }
    void pasteClipboard() {
        QString text = QApplication::clipboard()->text();
        text.remove(QRegularExpression("[^0-9.]"));
        const qsizetype lo = std::min(cursor_, anchor_);
        const qsizetype hi = std::max(cursor_, anchor_);
        const bool selectionContainsDot = digits_.mid(int(lo), int(hi - lo)).contains(QLatin1Char('.'));
        if (digits_.contains(QLatin1Char('.')) && !selectionContainsDot) text.remove(QLatin1Char('.'));
        const qsizetype firstDot = text.indexOf(QLatin1Char('.'));
        if (firstDot >= 0) text.remove(firstDot + 1, text.size() - firstDot - 1);
        if (!text.isEmpty()) replaceSelection(text);
    }
    void undo() {
        if (undoStack_.isEmpty()) return;
        redoStack_.push_back(digits_); digits_ = undoStack_.takeLast();
        cursor_ = std::min(cursor_, digits_.size()); anchor_ = cursor_; changed();
    }
    void redo() {
        if (redoStack_.isEmpty()) return;
        undoStack_.push_back(digits_); digits_ = redoStack_.takeLast();
        cursor_ = std::min(cursor_, digits_.size()); anchor_ = cursor_; changed();
    }

    void jumpToPosition(quint64 position) {
        cursor_ = qsizetype(std::min<uint64_t>(totalCount(), position));
        anchor_ = cursor_;
        ensureCursorVisible();
        if (onStateChange_) onStateChange_();
        setFocus();
        viewport()->update();
    }

    void findNext(const QString& query) {
        if (query.isEmpty() || totalCount() == 0 || uint64_t(query.size()) > totalCount()) return;
        qsizetype found = -1;
        if (!lazyReader_) {
            qsizetype from = matchStart_ >= 0 ? matchStart_ + matchLength_ : qsizetype(cursor_);
            found = digits_.indexOf(query, from);
            if (found < 0) found = digits_.indexOf(query, 0);
        } else {
            const uint64_t total = totalCount();
            const uint64_t startAt = matchStart_ >= 0 ? uint64_t(matchStart_ + matchLength_) : uint64_t(cursor_);
            auto searchRange = [&](uint64_t begin, uint64_t end) -> int64_t {
                constexpr uint64_t ChunkSize = 65536;
                const uint64_t overlap = query.size() > 1 ? uint64_t(query.size() - 1) : 0;
                for (uint64_t pos = begin; pos < end;) {
                    const uint64_t length = std::min<uint64_t>(end - pos, ChunkSize + overlap);
                    const QString chunk = QString::fromStdString(lazyReader_->readRange(pos, length));
                    const qsizetype at = chunk.indexOf(query);
                    if (at >= 0 && pos + uint64_t(at) < end) return int64_t(pos + uint64_t(at));
                    const uint64_t advance = length > overlap ? length - overlap : length;
                    if (advance == 0) break;
                    pos += advance;
                }
                return -1;
            };
            int64_t position = searchRange(startAt, total);
            if (position < 0 && startAt > 0) position = searchRange(0, startAt);
            if (position >= 0) found = qsizetype(position);
        }
        matchStart_ = found;
        matchLength_ = found >= 0 ? query.size() : 0;
        if (found >= 0) {
            cursor_ = found + query.size();
            anchor_ = found;
            ensureCursorVisible();
            if (onStateChange_) onStateChange_();
        }
        viewport()->update();
    }

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (lazyReader_) {
            switch (event->key()) {
                case Qt::Key_Left: cursor_ = std::max<qsizetype>(0, cursor_ - 1); break;
                case Qt::Key_Right: cursor_ = std::min<qsizetype>(qsizetype(totalCount()), cursor_ + 1); break;
                case Qt::Key_Home: cursor_ = 0; break;
                case Qt::Key_End: cursor_ = qsizetype(totalCount()); break;
                case Qt::Key_PageUp: cursor_ = std::max<qsizetype>(0, cursor_ - qsizetype(verticalScrollBar()->pageStep()) * DigitsPerRow); break;
                case Qt::Key_PageDown: cursor_ = std::min<qsizetype>(qsizetype(totalCount()), cursor_ + qsizetype(verticalScrollBar()->pageStep()) * DigitsPerRow); break;
                default: QAbstractScrollArea::keyPressEvent(event); return;
            }
            anchor_ = cursor_; ensureCursorVisible(); if (onStateChange_) onStateChange_(); viewport()->update(); event->accept(); return;
        }
        const auto mods = event->modifiers();
        if (mods.testFlag(Qt::ControlModifier)) {
            switch (event->key()) {
                case Qt::Key_A: selectAll(); return;
                case Qt::Key_C: copySelection(); return;
                case Qt::Key_X: cutSelection(); return;
                case Qt::Key_V: pasteClipboard(); return;
                case Qt::Key_Z: undo(); return;
                case Qt::Key_Y: redo(); return;
                default: break;
            }
        }
        const bool shift = mods.testFlag(Qt::ShiftModifier);
        const qsizetype oldCursor = cursor_;
        bool changedText = false;
        const QString typed = event->text();
        if (typed.size() == 1 && ((typed[0] >= QLatin1Char('0') && typed[0] <= QLatin1Char('9')) || typed[0] == QLatin1Char('.'))) {
            if (typed[0] == QLatin1Char('.') && digits_.contains('.')) { event->accept(); return; }
            replaceSelection(typed);
            changedText = true;
        } else {
            switch (event->key()) {
                case Qt::Key_Left: cursor_ = std::max<qsizetype>(0, cursor_ - 1); break;
                case Qt::Key_Right: cursor_ = std::min<qsizetype>(digits_.size(), cursor_ + 1); break;
                case Qt::Key_Up: cursor_ = std::max<qsizetype>(0, cursor_ - DigitsPerRow); break;
                case Qt::Key_Down: cursor_ = std::min<qsizetype>(digits_.size(), cursor_ + DigitsPerRow); break;
                case Qt::Key_PageUp: cursor_ = std::max<qsizetype>(0, cursor_ - qsizetype(verticalScrollBar()->pageStep()) * DigitsPerRow); break;
                case Qt::Key_PageDown: cursor_ = std::min<qsizetype>(digits_.size(), cursor_ + qsizetype(verticalScrollBar()->pageStep()) * DigitsPerRow); break;
                case Qt::Key_Home: cursor_ = mods.testFlag(Qt::ControlModifier) ? 0 : (cursor_ / DigitsPerRow) * DigitsPerRow; break;
                case Qt::Key_End: cursor_ = mods.testFlag(Qt::ControlModifier) ? digits_.size() : std::min<qsizetype>(digits_.size(), (cursor_ / DigitsPerRow + 1) * DigitsPerRow); break;
                case Qt::Key_Insert: insertMode_ = !insertMode_; if (onStateChange_) onStateChange_(); viewport()->update(); return;
                case Qt::Key_Backspace:
                    if (anchor_ != cursor_) { replaceSelection(QString()); changedText = true; }
                    else if (cursor_ > 0) { anchor_ = cursor_ - 1; replaceSelection(QString()); changedText = true; }
                    break;
                case Qt::Key_Delete:
                    if (anchor_ != cursor_) { replaceSelection(QString()); changedText = true; }
                    else if (cursor_ < digits_.size()) { anchor_ = cursor_ + 1; replaceSelection(QString()); changedText = true; }
                    break;
                default: QAbstractScrollArea::keyPressEvent(event); return;
            }
        }
        if (!changedText && !shift) anchor_ = cursor_;
        else if (!changedText && shift && oldCursor == anchor_) anchor_ = oldCursor;
        ensureCursorVisible();
        if (onStateChange_) onStateChange_();
        viewport()->update();
        event->accept();
    }

    void ensureCursorVisible() {
        const int row = int(cursor_ / DigitsPerRow);
        if (row < verticalScrollBar()->value()) verticalScrollBar()->setValue(row);
        else if (row >= verticalScrollBar()->value() + verticalScrollBar()->pageStep())
            verticalScrollBar()->setValue(row - verticalScrollBar()->pageStep() + 1);
    }

    void pushUndo() {
        undoStack_.push_back(digits_);
        if (undoStack_.size() > 200) undoStack_.removeFirst();
        redoStack_.clear();
    }

    void replaceSelection(const QString& insertion) {
        pushUndo();
        const qsizetype lo = std::min(cursor_, anchor_);
        qsizetype hi = std::max(cursor_, anchor_);
        if (lo == hi && !insertMode_ && !insertion.isEmpty() && hi < digits_.size())
            hi = std::min<qsizetype>(digits_.size(), hi + insertion.size());
        digits_.replace(int(lo), int(hi - lo), insertion);
        cursor_ = lo + insertion.size();
        anchor_ = cursor_;
        changed();
    }

    void changed() {
        matchStart_ = -1;
        updateScrollbars();
        ensureCursorVisible();
        if (onChange_) onChange_();
        if (onStateChange_) onStateChange_();
        viewport()->update();
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            const QFontMetrics fm(font());
            const int lineHeight = fm.height() + 7;
            const int row = verticalScrollBar()->value() + std::max(0, int((event->position().y() - 16) / lineHeight));
            const int col = std::max(0, int((event->position().x() - 22) / std::max(1, fm.horizontalAdvance(QLatin1Char('0')))));
            cursor_ = qsizetype(std::min<uint64_t>(totalCount(), uint64_t(row) * DigitsPerRow + uint64_t(std::min(col, DigitsPerRow))));
            anchor_ = cursor_;
            if (onStateChange_) onStateChange_();
            viewport()->update();
            setFocus();
        }
        QAbstractScrollArea::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons() & Qt::LeftButton) {
            const QFontMetrics fm(font());
            const int lineHeight = fm.height() + 7;
            const int row = verticalScrollBar()->value() + std::max(0, int((event->position().y() - 16) / lineHeight));
            const int col = std::max(0, int((event->position().x() - 22) / std::max(1, fm.horizontalAdvance(QLatin1Char('0')))));
            cursor_ = qsizetype(std::min<uint64_t>(totalCount(), uint64_t(row) * DigitsPerRow + uint64_t(std::min(col, DigitsPerRow))));
            if (onStateChange_) onStateChange_();
            viewport()->update();
        }
        QAbstractScrollArea::mouseMoveEvent(event);
    }

    void resizeEvent(QResizeEvent* event) override {
        QAbstractScrollArea::resizeEvent(event);
        updateScrollbars();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(viewport());
        painter.fillRect(viewport()->rect(), QColor("#181a1e"));

        const QFontMetrics fm(font());
        const int lineHeight = fm.height() + 7;
        const int firstRow = verticalScrollBar()->value();
        const int visibleRows = viewport()->height() / lineHeight + 2;
        const int left = 22;
        const int top = 16;
        painter.setFont(font());

        for (int r = 0; r < visibleRows; ++r) {
            const qsizetype start = qsizetype(firstRow + r) * DigitsPerRow;
            if (uint64_t(start) >= totalCount()) break;
            const int y = top + r * lineHeight;
            painter.setPen(QColor("#858b96"));
            painter.drawText(4, y + fm.ascent(), QString("%1").arg(firstRow + r + 1, 6, 10, QLatin1Char('0')));
            const qsizetype count = qsizetype(std::min<uint64_t>(DigitsPerRow, totalCount() - uint64_t(start)));
            const QString rowText = lazyReader_ ? QString::fromStdString(lazyReader_->readRange(uint64_t(start), uint64_t(count))) : digits_.mid(int(start), int(count));

            if (matchStart_ >= start && matchStart_ < start + count) {
                const qsizetype a = matchStart_ - start;
                const qsizetype b = std::min<qsizetype>(count, a + matchLength_);
                const int x1 = left + fm.horizontalAdvance(rowText.left(int(a)));
                const int x2 = x1 + fm.horizontalAdvance(rowText.mid(int(a), int(b - a)));
                painter.fillRect(QRect(x1, y, x2, lineHeight), QColor("#254a73"));
            }
            const qsizetype selLo = std::min(cursor_, anchor_);
            const qsizetype selHi = std::max(cursor_, anchor_);
            if (selLo < start + count && selHi > start) {
                const qsizetype sa = std::max(selLo, start) - start;
                const qsizetype sb = std::min(selHi, start + count) - start;
                const int sx = left + fm.horizontalAdvance(rowText.mid(0, int(sa)));
                const int sw = fm.horizontalAdvance(rowText.mid(int(sa), int(sb - sa)));
                painter.fillRect(QRect(sx, y, sw, lineHeight), QColor("#005aaa"));
            }
            painter.setPen(QColor("#dcdcdc"));
            painter.drawText(left, y + fm.ascent(), rowText);
            if (caretVisible_ && cursor_ >= start && cursor_ < start + count) {
                const int col = int(cursor_ - start);
                const int caretX = left + fm.horizontalAdvance(rowText.left(col));
                painter.setPen(QPen(QColor("#f0f0f0"), 2));
                painter.drawLine(caretX, y + 2, caretX, y + lineHeight - 2);
            }
        }
    }

private:
    QString digits_;
    std::shared_ptr<dx::BlockReader> lazyReader_;
    uint64_t lazyCount_ = 0;
    QTimer caretTimer_;
    bool caretVisible_ = true;
    bool insertMode_ = true;
    qsizetype cursor_ = 0;
    qsizetype anchor_ = 0;
    QStringList undoStack_;
    QStringList redoStack_;
    std::function<void()> onChange_;
    std::function<void()> onStateChange_;
    qsizetype matchStart_ = -1;
    qsizetype matchLength_ = 0;

    void updateScrollbars() {
        const uint64_t total = totalCount();
        const int rows = int((total + DigitsPerRow - 1) / DigitsPerRow);
        const int visible = std::max(1, viewport()->height() / (fontMetrics().height() + 7));
        verticalScrollBar()->setPageStep(visible);
        verticalScrollBar()->setRange(0, std::max(0, rows - visible));
    }
};

class DxStudio final : public QMainWindow {
public:
    DxStudio() {
        setWindowTitle("DX Studio");
        resize(1280, 820);
        setMinimumSize(850, 560);
        buildUi();
        applyTheme();
        statusBar()->showMessage("Ready");
        setWindowOpacity(0.0);
        QTimer::singleShot(0, this, [this] {
            auto* fade = new QPropertyAnimation(this, "windowOpacity", this);
            fade->setDuration(240);
            fade->setStartValue(0.0);
            fade->setEndValue(1.0);
            fade->start(QAbstractAnimation::DeleteWhenStopped);
        });
    }

    void openInitialFile(const QString& path) { openPath(path); }

private:
    DigitView* view_ = nullptr;
    QLabel* fileLabel_ = nullptr;
    QLabel* countLabel_ = nullptr;
    QLabel* codecLabel_ = nullptr;
    QLabel* busyLabel_ = nullptr;
    QLabel* progressText_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QPushButton* stopButton_ = nullptr;
    QCheckBox* decimalCheck_ = nullptr;
    QTimer revealTimer_;
    QString revealBuffer_;
    qsizetype revealPosition_ = 0;
    bool dirty_ = false;
    bool generationActive_ = false;
    bool discardGenerationResult_ = false;
    int lastGeneratorId_ = -1;
    QString compressionMode_ = "auto";
    std::unique_ptr<SeriesGen> generator_;
    size_t generationTarget_ = 0;
    size_t generationStable_ = 0;
    QLineEdit* search_ = nullptr;
    QString currentPath_;
    QFutureWatcher<LoadedDocument> openWatcher_;
    QFutureWatcher<QString> actionWatcher_;

    void buildUi() {
        search_ = new QLineEdit(this);
        search_->hide();
        view_ = new DigitView(this);
        view_->setOnStateChange([this] {
            countLabel_->setText(QString("pos %1 / %2 • %3").arg(qulonglong(view_->cursorPosition())).arg(qulonglong(view_->totalCount())).arg(view_->insertMode() ? "INS" : "OVR"));
        });
        view_->setOnChange([this] {
            dirty_ = true;
            lastGeneratorId_ = -1;
            setWindowTitle("DX Studio *");
            countLabel_->setText(QString("pos %1 / %2 • %3").arg(qulonglong(view_->cursorPosition())).arg(qulonglong(view_->totalCount())).arg(view_->insertMode() ? "INS" : "OVR"));
            codecLabel_->setText("Modified");
        });
        setCentralWidget(view_);

        auto* fileMenu = menuBar()->addMenu("&File");
        addAction(fileMenu, "New", QKeySequence::New, [this] { newFile(); });
        addAction(fileMenu, "Open...", QKeySequence::Open, [this] { openFile(); });
        addAction(fileMenu, "Save", QKeySequence::Save, [this] { saveDx(); });
        addAction(fileMenu, "Export...", QKeySequence("Ctrl+Shift+S"), [this] { exportDigits(); });
        fileMenu->addSeparator();
        addAction(fileMenu, "Exit", QKeySequence::Quit, [this] { close(); });

        auto* editMenu = menuBar()->addMenu("&Edit");
        addAction(editMenu, "Undo", QKeySequence::Undo, [this] { view_->undo(); });
        addAction(editMenu, "Redo", QKeySequence::Redo, [this] { view_->redo(); });
        editMenu->addSeparator();
        addAction(editMenu, "Cut", QKeySequence::Cut, [this] { view_->cutSelection(); });
        addAction(editMenu, "Copy", QKeySequence::Copy, [this] { view_->copySelection(); });
        addAction(editMenu, "Paste", QKeySequence::Paste, [this] { view_->pasteClipboard(); });
        addAction(editMenu, "Select all", QKeySequence::SelectAll, [this] { view_->selectAll(); });

        auto* generateMenu = menuBar()->addMenu("&Generate");
        const std::pair<QString, uint8_t> constants[] = {
            {"Pi (π)", 0}, {"Euler's number (e)", 1}, {"Tau (τ)", 2},
            {"Golden ratio (φ)", 3}, {"Square root of 2", 4},
            {"Euler-Mascheroni constant (γ)", 5}, {"Feigenbaum delta (δ)", 6},
            {"Feigenbaum alpha (α)", 7}, {"Apéry's constant ζ(3)", 8}
        };
        for (const auto& item : constants)
            addAction(generateMenu, item.first, QKeySequence(), [this, id = item.second] { generate(id); });
        generateMenu->addSeparator();
        addAction(generateMenu, "Linear congruential sequence (LCG)...", QKeySequence(), [this] { generateLcg(); });
        addAction(generateMenu, "Repeating pattern...", QKeySequence(), [this] { generatePattern(); });
        addAction(generateMenu, "Stop generation", QKeySequence("Esc"), [this] { stopGeneration(); });

        auto* viewMenu = menuBar()->addMenu("&View");
        addAction(viewMenu, "Find...", QKeySequence("Ctrl+F"), [this] {
            bool ok = false;
            const QString query = QInputDialog::getText(this, "Find digits", "Search for:", QLineEdit::Normal, search_->text(), &ok);
            if (ok) { search_->setText(query); view_->findNext(query); }
        });
        addAction(viewMenu, "Find next", QKeySequence("F3"), [this] { view_->findNext(search_->text()); });
        addAction(viewMenu, "Jump to digit...", QKeySequence("Ctrl+G"), [this] {
            bool ok = false;
            const int position = QInputDialog::getInt(this, "Jump to digit", "Digit position (1-based):", 1, 1, 1000000000, 1, &ok);
            if (ok) view_->jumpToPosition(position - 1);
        });
        decimalCheck_ = new QCheckBox("Show decimal point", this);
        decimalCheck_->setChecked(true);
        statusBar()->addPermanentWidget(decimalCheck_);

        auto* codecMenu = menuBar()->addMenu("&Codec");
        const std::pair<QString, QString> modes[] = {
            {"Automatic", "auto"}, {"Packed", "packed"}, {"Run length", "rle"},
            {"Pattern", "pattern"}, {"Constant", "constant"}, {"Blocked", "blocked"}, {"LZ", "lz"}
        };
        for (const auto& mode : modes)
            addAction(codecMenu, mode.first, QKeySequence(), [this, value = mode.second] {
                compressionMode_ = value;
                codecLabel_->setText("mode=" + value);
                statusBar()->showMessage("Compression mode: " + value, 4000);
            });

        auto* helpMenu = menuBar()->addMenu("&Help");
        addAction(helpMenu, "About DX Studio", QKeySequence(), [this] {
            QMessageBox::about(this, "About DX Studio",
                "DX Studio\nQt 6 interface for the DXFS digit-stream editor.\n"
                "Supports live mathematical generation, editing, navigation and DXFS compression.");
        });

        fileLabel_ = new QLabel("Untitled");
        countLabel_ = new QLabel("0 digits • INS");
        codecLabel_ = new QLabel("codec=auto");
        progressText_ = new QLabel("Ready");
        progressBar_ = new QProgressBar;
        progressBar_->setRange(0, 1000);
        progressBar_->setValue(0);
        progressBar_->setTextVisible(false);
        progressBar_->setFixedWidth(120);
        stopButton_ = new QPushButton("Stop");
        stopButton_->setEnabled(false);
        stopButton_->setVisible(false);
        statusBar()->addWidget(fileLabel_, 1);
        statusBar()->addWidget(countLabel_);
        statusBar()->addWidget(codecLabel_);
        statusBar()->addWidget(progressText_);
        statusBar()->addPermanentWidget(progressBar_);
        statusBar()->addPermanentWidget(stopButton_);
        busyLabel_ = progressText_;

        connect(stopButton_, &QPushButton::clicked, this, [this] { stopGeneration(); });
        revealTimer_.setTimerType(Qt::PreciseTimer);
        connect(&revealTimer_, &QTimer::timeout, this, [this] { revealNextChunk(); });
        connect(&openWatcher_, &QFutureWatcher<LoadedDocument>::finished, this, [this] {
            try {
                const LoadedDocument document = openWatcher_.result();
                if (document.lazyReader) view_->setLazyReader(document.lazyReader, document.count);
                else view_->setDigits(document.digits);
                lastGeneratorId_ = document.generatorId;
                dirty_ = false;
                setWindowTitle("DX Studio");
                countLabel_->setText(QString("pos 1 / %1 • INS").arg(qulonglong(view_->totalCount())));
                fileLabel_->setText(QFileInfo(currentPath_).fileName());
                codecLabel_->setText(document.lazyReader ? "Blocked • lazy view" : "Decoded / ready");
                progressText_->setText(document.lazyReader ? "Viewport blocks loaded on demand" : "Loaded");
                progressBar_->setRange(0, 1000);
                progressBar_->setValue(1000);
                statusBar()->showMessage(document.lazyReader
                    ? "Opened DXF2 in lazy block mode" : "Loaded and rendered", 5000);
            } catch (const std::exception& e) {
                currentPath_.clear();
                QMessageBox::critical(this, "Open failed", e.what());
                progressText_->setText("Open failed");
            }
            busyLabel_->setVisible(false);
        });
        connect(&actionWatcher_, &QFutureWatcher<QString>::finished, this, [this] {
            try { statusBar()->showMessage(actionWatcher_.result(), 6000); }
            catch (const std::exception& e) { QMessageBox::critical(this, "Operation failed", e.what()); }
            busyLabel_->setVisible(false);
        });
    }

    QLabel* makeCard(const QString& title, const QString& value) {
        auto* panel = new QFrame;
        panel->setObjectName("infoCard");
        auto* layout = new QVBoxLayout(panel);
        layout->setContentsMargins(14, 10, 14, 10);
        auto* heading = new QLabel(title);
        heading->setObjectName("cardHeading");
        auto* label = new QLabel(value);
        label->setObjectName("cardValue");
        layout->addWidget(heading);
        layout->addWidget(label);
        label->setProperty("cardValue", true);
        return label;
    }

    void addAction(QMenu* menu, const QString& title, const QKeySequence& shortcut, std::function<void()> fn) {
        auto* action = menu->addAction(title);
        if (!shortcut.isEmpty()) action->setShortcut(shortcut);
        connect(action, &QAction::triggered, this, [fn] { fn(); });
    }

    void addTool(QToolBar* bar, const QString& title, std::function<void()> fn) {
        auto* action = bar->addAction(title);
        connect(action, &QAction::triggered, this, [fn] { fn(); });
    }

    void applyTheme() {
        setStyleSheet(R"(
            QMainWindow, QWidget { background:#181a1e; color:#dedede; }
            QMenuBar { background:#2d3038; color:#e5e5e5; padding:3px 5px; border-bottom:1px solid #41454e; }
            QMenuBar::item { padding:5px 10px; }
            QMenuBar::item:selected, QMenu::item:selected { background:#005a9e; }
            QMenu { background:#25282e; border:1px solid #454a54; padding:4px; }
            QMenu::item { padding:6px 24px; }
            QPushButton { background:#303640; border:1px solid #505966; border-radius:3px; padding:4px 10px; color:#eeeeee; }
            QPushButton:hover { background:#3d4652; border-color:#6e879f; }
            QStatusBar { background:#2d3038; color:#c7cbd2; border-top:1px solid #41454e; }
            QProgressBar { background:#202329; border:1px solid #555b65; height:8px; }
            QProgressBar::chunk { background:#1683c7; }
            QCheckBox { color:#dedede; spacing:5px; }
            QScrollBar:vertical { background:#202329; width:12px; margin:0; }
            QScrollBar::handle:vertical { background:#555d68; min-height:28px; }
            QScrollBar::handle:vertical:hover { background:#788493; }
        )");
    }

    void setBusy(const QString& text) {
        busyLabel_->setText(text);
        busyLabel_->setVisible(true);
        statusBar()->showMessage(text);
    }

    void openPath(const QString& path) {
        if (path.isEmpty() || !confirmUnsaved()) return;
        currentPath_ = path;
        setBusy("Opening and decoding in background...");
        openWatcher_.setFuture(QtConcurrent::run([path] { return readDxFile(path); }));
    }

    void openFile() {
        const QString path = QFileDialog::getOpenFileName(this, "Open DXFS or digit text", {}, "DXFS and digit text (*.dx *.txt);;DXFS containers (*.dx);;Text files (*.txt)");
        if (!path.isEmpty()) openPath(path);
    }

    bool confirmUnsaved() {
        if (generationActive_) stopGeneration();
        if (!dirty_) return true;
        const auto answer = QMessageBox::question(this, "Unsaved changes",
            "This document has unsaved changes. Do you want to save them?",
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Cancel) return false;
        if (answer == QMessageBox::Yes) return saveDx();
        return true;
    }

    void newFile() {
        if (!confirmUnsaved()) return;
        currentPath_.clear();
        lastGeneratorId_ = -1;
        view_->setDigits(QString());
        dirty_ = false;
        setWindowTitle("DX Studio");
        fileLabel_->setText("Untitled");
        countLabel_->setText("0");
        codecLabel_->setText("New document");
        progressText_->setText("New file • 0 digits");
        progressBar_->setValue(0);
    }

    std::unique_ptr<SeriesGen> makeGenerator(uint8_t id, size_t count) {
        switch (id) {
            case 0: return std::make_unique<PiGen>(count);
            case 1: return std::make_unique<EGen>(count);
            case 2: return std::make_unique<TauGen>(count);
            case 3: return std::make_unique<PhiGen>(count);
            case 4: return std::make_unique<SqrtGen>(count, 2, "sqrt2", 4);
            case 5: return std::make_unique<PrefixGen>(count, 5, "gamma");
            case 6: return std::make_unique<PrefixGen>(count, 6, "delta_feig");
            case 7: return std::make_unique<PrefixGen>(count, 7, "alpha_feig");
            case 8: return std::make_unique<Zeta3Gen>(count);
            default: return nullptr;
        }
    }

    void generate(uint8_t id) {
        if (!confirmUnsaved()) return;
        bool ok = false;
        int count = QInputDialog::getInt(this, "Generate digits", "Number of digits:", 100000, 1, 10000000, 1000, &ok);
        if (!ok) return;
        const uint64_t cap = dx::constantMaxDigits(id);
        if (cap && uint64_t(count) > cap) {
            QMessageBox::information(this, "Generator limit", QString("%1 is available up to %2 digits in this build. The request will be limited.").arg(dx::constantName(id)).arg(qulonglong(cap)));
            count = int(cap);
        }
        try {
            generator_ = makeGenerator(id, size_t(count));
            if (!generator_) throw std::runtime_error("Unknown generator.");
            revealTimer_.stop();
            view_->setDigits(QString());
            currentPath_.clear();
            generationTarget_ = size_t(count);
            generationStable_ = 0;
            lastGeneratorId_ = int(id);
            generationActive_ = true;
            dirty_ = true;
            stopButton_->setEnabled(true);
            stopButton_->setVisible(true);
            progressBar_->setRange(0, count);
            progressBar_->setValue(0);
            progressText_->setText(QString("Generating 0 / %1 digits").arg(count));
            codecLabel_->setText(QString("Generator • %1").arg(generator_->name()));
            fileLabel_->setText("Generated data");
            countLabel_->setText("0");
            setWindowTitle("DX Studio *");
            statusBar()->showMessage(QString("Live calculation: %1").arg(generator_->name()));
            revealTimer_.start(5);
        } catch (const std::exception& e) {
            generator_.reset();
            generationActive_ = false;
            stopButton_->setEnabled(false);
            stopButton_->setVisible(false);
            QMessageBox::critical(this, "Generation failed", e.what());
        }
    }

    void revealNextChunk() {
        if (!generationActive_ || !generator_) {
            revealTimer_.stop();
            return;
        }
        try {
            const size_t stable = generator_->step(64);
            const size_t available = std::min(generationTarget_, std::max(generationStable_, stable));
            if (available > generationStable_) {
                std::string fresh = generator_->digits(available);
                if (fresh.size() > generationStable_) {
                    fresh.erase(0, generationStable_);
                    QString chunk = QString::fromStdString(fresh);
                    if (decimalCheck_->isChecked() && generationStable_ == 0 && !chunk.isEmpty()) {
                        if (view_->digits().isEmpty() && generationTarget_ > 1)
                            chunk.insert(1, QLatin1Char('.'));
                    }
                    view_->appendDigits(chunk);
                    generationStable_ = available;
                }
            }
            progressBar_->setValue(int(generationStable_));
            progressText_->setText(QString("Generated %1 / %2 digits")
                .arg(qlonglong(generationStable_)).arg(qlonglong(generationTarget_)));
            countLabel_->setText(QString::number(qlonglong(generationStable_)));
            if (generator_->done() || generationStable_ >= generationTarget_) {
                if (generationStable_ < generationTarget_) {
                    const size_t finalCount = generationTarget_;
                    std::string finalDigits = generator_->digits(finalCount);
                    if (finalDigits.size() > generationStable_) {
                        finalDigits.erase(0, generationStable_);
                        QString chunk = QString::fromStdString(finalDigits);
                        if (decimalCheck_->isChecked() && generationStable_ == 0 && !chunk.isEmpty() && generationTarget_ > 1)
                            chunk.insert(1, QLatin1Char('.'));
                        view_->appendDigits(chunk);
                    }
                    generationStable_ = finalCount;
                }
                revealTimer_.stop();
                generationActive_ = false;
                stopButton_->setEnabled(false);
                stopButton_->setVisible(false);
                generator_.reset();
                progressBar_->setValue(progressBar_->maximum());
                progressText_->setText(QString("Generation complete • %1 digits").arg(qlonglong(generationStable_)));
                codecLabel_->setText("Generator • complete");
                statusBar()->showMessage("Live digit generation completed", 5000);
            }
        } catch (const std::exception& e) {
            revealTimer_.stop();
            generationActive_ = false;
            generator_.reset();
            stopButton_->setEnabled(false);
            QMessageBox::critical(this, "Generation failed", e.what());
        }
    }

    void stopGeneration() {
        if (!generationActive_) return;
        revealTimer_.stop();
        generationActive_ = false;
        generator_.reset();
        stopButton_->setEnabled(false);
        stopButton_->setVisible(false);
        dirty_ = !view_->digits().isEmpty();
        setWindowTitle(dirty_ ? "DX Studio *" : "DX Studio");
        codecLabel_->setText(view_->digits().isEmpty() ? "Generation stopped" : "Partial generation");
        progressText_->setText(QString("Stopped at %1 / %2 digits")
            .arg(qlonglong(generationStable_)).arg(qlonglong(generationTarget_)));
        statusBar()->showMessage("Generation stopped. Already generated digits remain editable.", 6000);
    }

    void generateLcg() {
        if (!confirmUnsaved()) return;
        bool ok = false;
        const int count = QInputDialog::getInt(this, "Generate LCG", "Number of digits:", 100000, 1, 10000000, 1000, &ok);
        if (!ok) return;
        const QString seedText = QInputDialog::getText(this, "Generate LCG", "Seed (unsigned integer):", QLineEdit::Normal, "1", &ok);
        if (!ok) return;
        bool seedOk = false;
        const qulonglong seed = seedText.toULongLong(&seedOk);
        if (!seedOk) { QMessageBox::warning(this, "Invalid seed", "Enter a valid unsigned integer seed."); return; }
        setBusy("Generating LCG sequence...");
        actionWatcher_.setFuture(QtConcurrent::run([count, seed] {
            return QString::fromStdString(dx::lcgDigits(seed, uint64_t(count)));
        }));
        connect(&actionWatcher_, &QFutureWatcher<QString>::finished, this, [this, seed] {
            if (!generationActive_) {
                const QString generated = actionWatcher_.result();
                view_->setDigits(generated);
                dirty_ = true;
                lastGeneratorId_ = -1;
                setWindowTitle("DX Studio *");
                countLabel_->setText(QString("pos 1 / %1 • INS").arg(qlonglong(generated.size())));
                codecLabel_->setText(QString("LCG • seed %1").arg(seed));
                progressText_->setText(QString("Generated %1 digits").arg(qlonglong(generated.size())));
            }
        }, Qt::SingleShotConnection);
    }

    void generatePattern() {
        if (!confirmUnsaved()) return;
        bool ok = false;
        const QString pattern = QInputDialog::getText(this, "Generate repeating pattern", "Digit pattern:", QLineEdit::Normal, "12345", &ok);
        if (!ok || pattern.isEmpty()) return;
        const int count = QInputDialog::getInt(this, "Generate repeating pattern", "Number of digits:", 100000, 1, 10000000, 1000, &ok);
        if (!ok) return;
        const std::string normalized = dx::normalizeDigitStream(pattern.toStdString());
        if (normalized.empty()) { QMessageBox::warning(this, "Invalid pattern", "Enter at least one digit."); return; }
        QString generated;
        generated.reserve(count);
        for (int i = 0; i < count; ++i) generated.append(QChar::fromLatin1(normalized[size_t(i) % normalized.size()]));
        view_->setDigits(generated);
        dirty_ = true;
        lastGeneratorId_ = -1;
        setWindowTitle("DX Studio *");
        countLabel_->setText(QString("pos 1 / %1 • INS").arg(count));
        codecLabel_->setText("Repeating pattern");
        progressText_->setText(QString("Generated %1 digits").arg(count));
    }

    bool saveDx() {
        if (view_->isLazy()) { QMessageBox::information(this, "Read-only lazy view", "This blocked DXFS file is open in lazy view mode. Create a new document or export the data before editing."); return false; }
        const QString initial = currentPath_.isEmpty() ? "untitled.dx" : currentPath_;
        const QString path = QFileDialog::getSaveFileName(this, "Save DXFS container", initial, "DXFS containers (*.dx)");
        if (path.isEmpty()) return false;
        try {
            const std::string digits = view_->digits().toStdString();
            dx::File encoded;
            if (compressionMode_ == "auto" && lastGeneratorId_ >= 0 && digits.size() > 0) {
                encoded.kind = dx::Kind::Constant;
                encoded.count = uint64_t(std::count_if(digits.begin(), digits.end(), [](char ch) { return ch >= '0' && ch <= '9'; }));
                encoded.payload.push_back(uint8_t(lastGeneratorId_));
            } else if (compressionMode_ == "blocked") {
                encoded.kind = dx::Kind::Blocked;
                encoded.count = uint64_t(digits.size());
            } else {
                encoded = dx::encode(digits, compressionMode_.toStdString());
            }
            std::vector<uint8_t> bytes;
            if (compressionMode_ == "blocked" && !(encoded.kind == dx::Kind::Constant && lastGeneratorId_ >= 0)) {
                dx::BlockWriter writer;
                writer.append(digits);
                bytes = writer.finish();
                encoded.kind = dx::Kind::Blocked;
                encoded.count = uint64_t(digits.size());
            } else {
                bytes = dx::serialize(encoded);
            }
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly)) throw std::runtime_error(file.errorString().toStdString());
            if (file.write(reinterpret_cast<const char*>(bytes.data()), qint64(bytes.size())) != qint64(bytes.size()))
                throw std::runtime_error(file.errorString().toStdString());
            if (!file.commit()) throw std::runtime_error(file.errorString().toStdString());
            currentPath_ = path;
            dirty_ = false;
            lastGeneratorId_ = -1;
            setWindowTitle("DX Studio");
            fileLabel_->setText(QFileInfo(path).fileName());
            codecLabel_->setText(QString("Compressed • %1").arg(dx::kindName(encoded.kind)));
            progressText_->setText(QString("Saved %1 digits • %2 bytes • method: %3").arg(qlonglong(digits.size())).arg(qulonglong(bytes.size())).arg(dx::kindName(encoded.kind)));
            statusBar()->showMessage("Saved DXFS container", 5000);
            return true;
        } catch (const std::exception& e) {
            QMessageBox::critical(this, "Save failed", e.what());
            return false;
        }
    }

    void exportDigits() {
        if (view_->totalCount() == 0) return;
        const QString path = QFileDialog::getSaveFileName(this, "Export document", "digits.txt",
            "Text (*.txt);;Markdown (*.md);;CSV (*.csv);;JSON (*.json);;HTML (*.html);;XML (*.xml);;All files (*)");
        if (path.isEmpty()) return;
        const QString digitData = view_->materializeAll();
        const QString suffix = QFileInfo(path).suffix().toLower();
        QString output;
        if (suffix == "md") {
            output = "# DXFS digit data\n\n" + digitData + "\n";
        } else if (suffix == "csv") {
            output = "index,value\n";
            for (qsizetype i = 0; i < digitData.size(); ++i)
                if (digitData[i] != QLatin1Char('.'))
                    output += QString::number(qlonglong(i + 1)) + "," + digitData[i] + "\n";
        } else if (suffix == "json") {
            QString escaped = digitData;
            escaped.replace("\\", "\\\\");
            escaped.replace("\"", "\\\"");
            output = "{\n  \"type\": \"dxfs-digit-stream\",\n  \"data\": \"" + escaped + "\"\n}\n";
        } else if (suffix == "html") {
            output = "<!doctype html><html><head><meta charset=\"utf-8\"><title>DXFS export</title></head><body><pre>" + digitData.toHtmlEscaped() + "</pre></body></html>";
        } else if (suffix == "xml") {
            output = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<dxfs-data>" + digitData.toHtmlEscaped() + "</dxfs-data>\n";
        } else {
            output = digitData;
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) { QMessageBox::critical(this, "Export failed", file.errorString()); return; }
        const QByteArray bytes = output.toUtf8();
        if (file.write(bytes) != bytes.size() || !file.commit()) {
            QMessageBox::critical(this, "Export failed", file.errorString());
            return;
        }
        statusBar()->showMessage(QString("Exported %1 characters to %2").arg(qlonglong(digitData.size())).arg(QFileInfo(path).fileName()), 5000);
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        if (confirmUnsaved()) event->accept();
        else event->ignore();
    }
};

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("DX Studio");
    QApplication::setOrganizationName("NotY215");
    DxStudio window;
    window.show();
    if (argc > 1) {
        const QString path = QString::fromLocal8Bit(argv[1]);
        QTimer::singleShot(0, &window, [&window, path] { window.openInitialFile(path); });
    }
    return app.exec();
}
