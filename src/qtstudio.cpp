#include "dx/format.hpp"
#include "dx/blockstore.hpp"

#include <QAbstractScrollArea>
#include <QAction>
#include <QCheckBox>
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
#include <functional>
#include <stdexcept>
#include <limits>
#include <string>
#include <vector>

namespace {

constexpr int DigitsPerRow = 80;

QString readDxFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(file.errorString().toStdString());

    const QByteArray raw = file.readAll();
    if (raw.size() < 4)
        throw std::runtime_error("File is too small to be a DXFS container.");

    std::vector<uint8_t> bytes(raw.begin(), raw.end());
    std::string digits;
    if (raw.startsWith("DXF2")) {
        dx::BlockReader reader;
        std::string error;
        if (!reader.open(bytes, &error))
            throw std::runtime_error(error);
        if (reader.count() > uint64_t((std::numeric_limits<int>::max)()))
            throw std::runtime_error("This file exceeds the current Qt viewer's addressable text size.");
        digits = reader.readRange(0, reader.count());
    } else if (raw.startsWith("DXF1")) {
        std::string error;
        auto decoded = dx::deserialize(bytes, &error);
        if (!decoded) throw std::runtime_error(error);
        if (decoded->count > uint64_t((std::numeric_limits<int>::max)()))
            throw std::runtime_error("This file exceeds the current Qt viewer's addressable text size.");
        digits = dx::materialize(*decoded);
    } else {
        digits = dx::normalizeDigitStream(std::string(raw.constData(), size_t(raw.size())));
        if (digits.empty() && !raw.isEmpty())
            throw std::runtime_error("The selected file is neither a DXFS container nor a valid digit stream.");
    }
    return QString::fromStdString(digits);
}

class DigitView final : public QAbstractScrollArea {
public:
    explicit DigitView(QWidget* parent = nullptr) : QAbstractScrollArea(parent) {
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::StrongFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void setDigits(QString digits) {
        digits_ = std::move(digits);
        cursor_ = 0;
        matchStart_ = -1;
        matchLength_ = 0;
        updateScrollbars();
        viewport()->update();
    }

    const QString& digits() const { return digits_; }
    void appendDigits(const QString& chunk) { digits_ += chunk; updateScrollbars(); verticalScrollBar()->setValue(verticalScrollBar()->maximum()); viewport()->update(); }
    void setOnChange(std::function<void()> callback) { onChange_ = std::move(callback); }

    void findNext(const QString& query) {
        if (query.isEmpty() || digits_.isEmpty()) return;
        qsizetype from = matchStart_ >= 0 ? matchStart_ + matchLength_ : 0;
        qsizetype found = digits_.indexOf(query, from);
        if (found < 0) found = digits_.indexOf(query, 0);
        matchStart_ = found;
        matchLength_ = found >= 0 ? query.size() : 0;
        if (found >= 0) {
            const int row = int(found / DigitsPerRow);
            verticalScrollBar()->setValue(row);
        }
        viewport()->update();
    }

protected:
    void keyPressEvent(QKeyEvent* event) override {
        const QString typed = event->text();
        bool changed = false;
        if (typed.size() == 1 && ((typed[0] >= QLatin1Char('0') && typed[0] <= QLatin1Char('9')) || typed[0] == QLatin1Char('.'))) {
            digits_.insert(cursor_, typed);
            ++cursor_;
            changed = true;
        } else {
            switch (event->key()) {
                case Qt::Key_Left: if (cursor_ > 0) --cursor_; break;
                case Qt::Key_Right: if (cursor_ < digits_.size()) ++cursor_; break;
                case Qt::Key_Home: cursor_ = (cursor_ / DigitsPerRow) * DigitsPerRow; break;
                case Qt::Key_End: cursor_ = std::min<qsizetype>(digits_.size(), (cursor_ / DigitsPerRow + 1) * DigitsPerRow); break;
                case Qt::Key_Backspace:
                    if (cursor_ > 0) { digits_.remove(cursor_ - 1, 1); --cursor_; changed = true; }
                    break;
                case Qt::Key_Delete:
                    if (cursor_ < digits_.size()) { digits_.remove(cursor_, 1); changed = true; }
                    break;
                default: QAbstractScrollArea::keyPressEvent(event); return;
            }
        }
        if (changed) {
            matchStart_ = -1;
            updateScrollbars();
            if (onChange_) onChange_();
        }
        const int row = int(cursor_ / DigitsPerRow);
        if (row < verticalScrollBar()->value()) verticalScrollBar()->setValue(row);
        else if (row >= verticalScrollBar()->value() + verticalScrollBar()->pageStep())
            verticalScrollBar()->setValue(row - verticalScrollBar()->pageStep() + 1);
        viewport()->update();
        event->accept();
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            const QFontMetrics fm(font());
            const int lineHeight = fm.height() + 7;
            const int row = verticalScrollBar()->value() + std::max(0, int((event->position().y() - 16) / lineHeight));
            const int col = std::max(0, int((event->position().x() - 22) / std::max(1, fm.horizontalAdvance(QLatin1Char('0')))));
            cursor_ = std::min<qsizetype>(digits_.size(), qsizetype(row) * DigitsPerRow + std::min(col, DigitsPerRow));
            viewport()->update();
            setFocus();
        }
        QAbstractScrollArea::mousePressEvent(event);
    }

    void resizeEvent(QResizeEvent* event) override {
        QAbstractScrollArea::resizeEvent(event);
        updateScrollbars();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(viewport());
        painter.fillRect(viewport()->rect(), QColor("#0b1020"));

        const QFontMetrics fm(font());
        const int lineHeight = fm.height() + 7;
        const int firstRow = verticalScrollBar()->value();
        const int visibleRows = viewport()->height() / lineHeight + 2;
        const int left = 22;
        const int top = 16;
        painter.setFont(font());

        for (int r = 0; r < visibleRows; ++r) {
            const qsizetype start = qsizetype(firstRow + r) * DigitsPerRow;
            if (start >= digits_.size()) break;
            const int y = top + r * lineHeight;
            painter.setPen(QColor("#596780"));
            painter.drawText(4, y + fm.ascent(), QString("%1").arg(firstRow + r + 1, 6, 10, QLatin1Char('0')));
            const qsizetype count = std::min<qsizetype>(DigitsPerRow, digits_.size() - start);

            if (matchStart_ >= start && matchStart_ < start + count) {
                const qsizetype a = matchStart_ - start;
                const qsizetype b = std::min<qsizetype>(count, a + matchLength_);
                const int x1 = left + fm.horizontalAdvance(digits_.left(int(a)));
                const int x2 = x1 + fm.horizontalAdvance(digits_.mid(int(a), int(b - a)));
                painter.fillRect(QRect(x1, y, x2, lineHeight), QColor("#254a73"));
            }
            painter.setPen(QColor("#dbe7ff"));
            painter.drawText(left, y + fm.ascent(), digits_.mid(int(start), int(count)));
            if (cursor_ >= start && cursor_ < start + count) {
                const int col = int(cursor_ - start);
                const int caretX = left + fm.horizontalAdvance(digits_.mid(int(start), col));
                painter.setPen(QPen(QColor("#78b4ff"), 2));
                painter.drawLine(caretX, y + 2, caretX, y + lineHeight - 2);
            }
        }
    }

private:
    QString digits_;
    qsizetype cursor_ = 0;
    std::function<void()> onChange_;
    qsizetype matchStart_ = -1;
    qsizetype matchLength_ = 0;

    void updateScrollbars() {
        const int rows = int((digits_.size() + DigitsPerRow - 1) / DigitsPerRow);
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
    QLineEdit* search_ = nullptr;
    QString currentPath_;
    QFutureWatcher<QString> openWatcher_;
    QFutureWatcher<QString> actionWatcher_;

    void buildUi() {
        auto* central = new QWidget(this);
        auto* root = new QVBoxLayout(central);
        root->setContentsMargins(18, 14, 18, 12);
        root->setSpacing(12);

        auto* header = new QWidget(central);
        auto* headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(0, 0, 0, 0);
        auto* brand = new QLabel("<span style='color:#72a7ff;font-weight:800'>DX</span> <b>STUDIO</b><br><span style='color:#8291ad;font-size:11px'>DIGIT CONTAINER WORKSPACE</span>");
        headerLayout->addWidget(brand);
        headerLayout->addStretch();
        search_ = new QLineEdit;
        search_->setPlaceholderText("Find digits...");
        search_->setMaximumWidth(260);
        auto* findButton = new QPushButton("Find next");
        headerLayout->addWidget(search_);
        headerLayout->addWidget(findButton);
        root->addWidget(header);

        auto* cards = new QWidget;
        auto* cardLayout = new QHBoxLayout(cards);
        cardLayout->setContentsMargins(0, 0, 0, 0);
        cardLayout->setSpacing(10);
        fileLabel_ = makeCard("ACTIVE FILE", "No file opened");
        countLabel_ = makeCard("DIGIT COUNT", "0");
        codecLabel_ = makeCard("WORKSPACE", "Ready");
        cardLayout->addWidget(fileLabel_->parentWidget());
        cardLayout->addWidget(countLabel_->parentWidget());
        cardLayout->addWidget(codecLabel_->parentWidget());
        root->addWidget(cards);

        view_ = new DigitView;
        view_->setOnChange([this] {
            countLabel_->setText(QString::number(qlonglong(view_->digits().size())));
            codecLabel_->setText("Modified");
        });
        root->addWidget(view_, 1);

        auto* progressRow = new QWidget;
        auto* progressLayout = new QHBoxLayout(progressRow);
        progressLayout->setContentsMargins(0, 0, 0, 0);
        progressText_ = new QLabel("Ready • 0 / 0 digits");
        progressBar_ = new QProgressBar;
        progressBar_->setRange(0, 1000);
        progressBar_->setValue(0);
        progressBar_->setTextVisible(false);
        progressBar_->setMaximumWidth(260);
        stopButton_ = new QPushButton("Stop");
        stopButton_->setEnabled(false);
        progressLayout->addWidget(progressText_, 1);
        progressLayout->addWidget(progressBar_);
        progressLayout->addWidget(stopButton_);
        root->addWidget(progressRow);
        busyLabel_ = progressText_;

        setCentralWidget(central);

        auto* fileMenu = menuBar()->addMenu("&File");
        addAction(fileMenu, "New file", QKeySequence::New, [this] { newFile(); });
        addAction(fileMenu, "Open DXFS...", QKeySequence::Open, [this] { openFile(); });
        addAction(fileMenu, "Save compressed .dx...", QKeySequence::Save, [this] { saveDx(); });
        addAction(fileMenu, "Export digits...", QKeySequence("Ctrl+Shift+S"), [this] { exportDigits(); });
        fileMenu->addSeparator();
        addAction(fileMenu, "Exit", QKeySequence::Quit, [this] { close(); });

        auto* generateMenu = menuBar()->addMenu("&Generate");
        const std::pair<QString, uint8_t> constants[] = {
            {"Pi (π)", 0}, {"Euler's number (e)", 1}, {"Tau (τ)", 2},
            {"Golden ratio (φ)", 3}, {"Square root of 2", 4}, {"Euler-Mascheroni constant (γ)", 5}, {"Feigenbaum delta (δ)", 6}, {"Feigenbaum alpha (α)", 7}, {"Apéry's constant ζ(3)", 8}
        };
        for (const auto& item : constants)
            addAction(generateMenu, item.first, QKeySequence(), [this, id = item.second] { generate(id); });

        auto* viewMenu = menuBar()->addMenu("&View");
        addAction(viewMenu, "Find next", QKeySequence("F3"), [this] { view_->findNext(search_->text()); });

        auto* toolbar = addToolBar("Main");
        toolbar->setMovable(false);
        addTool(toolbar, "New", [this] { newFile(); });
        addTool(toolbar, "Open DX", [this] { openFile(); });
        addTool(toolbar, "Save DX", [this] { saveDx(); });
        addTool(toolbar, "Export", [this] { exportDigits(); });
        addTool(toolbar, "Generate π", [this] { generate(0); });
        decimalCheck_ = new QCheckBox("Show decimal point");
        decimalCheck_->setChecked(true);
        toolbar->addWidget(decimalCheck_);
        connect(stopButton_, &QPushButton::clicked, this, [this] { stopGeneration(); });
        connect(&revealTimer_, &QTimer::timeout, this, [this] { revealNextChunk(); });

        statusBar()->addPermanentWidget(new QLabel("DXFS • Qt 6"));
        connect(findButton, &QPushButton::clicked, this, [this] { view_->findNext(search_->text()); });
        connect(search_, &QLineEdit::returnPressed, this, [this] { view_->findNext(search_->text()); });

        connect(&openWatcher_, &QFutureWatcher<QString>::finished, this, [this] {
            try {
                const QString result = openWatcher_.result();
                if (discardGenerationResult_) {
                    discardGenerationResult_ = false;
                    generationActive_ = false;
                    stopButton_->setEnabled(false);
                    progressText_->setText("Generation cancelled");
                } else if (generationActive_) {
                    revealBuffer_ = result;
                    revealPosition_ = 0;
                    view_->setDigits(QString());
                    progressBar_->setRange(0, int(result.size()));
                    progressBar_->setValue(0);
                    const qsizetype total = result.size() - (result.contains(QString(".")) ? 1 : 0);
                    progressText_->setText(QString("Generated 0 / %1 digits").arg(qlonglong(total)));
                    revealTimer_.start(12);
                    fileLabel_->setText("Generated data");
                    statusBar()->showMessage("Calculation complete. Streaming digits to the viewer...", 5000);
                } else {
                    view_->setDigits(result);
                    dirty_ = false;
                    setWindowTitle("DX Studio");
                    countLabel_->setText(QString::number(qlonglong(view_->digits().size())));
                    fileLabel_->setText(QFileInfo(currentPath_).fileName());
                    codecLabel_->setText("Decoded / ready");
                    progressText_->setText(QString("Loaded %1 digits").arg(qlonglong(view_->digits().size())));
                    progressBar_->setRange(0, 1000);
                    progressBar_->setValue(1000);
                    statusBar()->showMessage("Loaded and rendered", 5000);
                }
            } catch (const std::exception& e) {
                generationActive_ = false;
                stopButton_->setEnabled(false);
                QMessageBox::critical(this, "Operation failed", e.what());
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
            QMainWindow, QWidget { background:#0b1020; color:#e5edff; }
            QMenuBar { background:#10182b; padding:7px; border-bottom:1px solid #24324d; }
            QMenuBar::item { padding:7px 12px; border-radius:6px; }
            QMenuBar::item:selected, QMenu::item:selected { background:#243c61; }
            QMenu { background:#111b30; border:1px solid #2b3c5b; padding:6px; }
            QMenu::item { padding:7px 24px; }
            QToolBar { background:#10182b; border:0; border-bottom:1px solid #24324d; spacing:8px; padding:8px 14px; }
            QToolButton, QPushButton { background:#182640; border:1px solid #304565; border-radius:8px; padding:8px 13px; color:#e8f0ff; }
            QToolButton:hover, QPushButton:hover { background:#25436b; border-color:#5c8bc9; }
            QLineEdit { background:#111b30; border:1px solid #304565; border-radius:8px; padding:9px 12px; selection-background-color:#3979c8; }
            QFrame#infoCard { background:#111b30; border:1px solid #263956; border-radius:12px; }
            QLabel#cardHeading { color:#8194b4; font-size:10px; font-weight:700; letter-spacing:1px; }
            QLabel#cardValue { color:#e7efff; font-size:16px; font-weight:600; }
            QStatusBar { background:#10182b; color:#9eacc5; border-top:1px solid #24324d; }
            QScrollBar:vertical { background:#0e1728; width:12px; margin:2px; }
            QScrollBar::handle:vertical { background:#344b6d; border-radius:5px; min-height:30px; }
            QScrollBar::handle:vertical:hover { background:#5279aa; }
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
        const QString path = QFileDialog::getOpenFileName(this, "Open DXFS file", {}, "DXFS containers (*.dx)");
        if (!path.isEmpty()) openPath(path);
    }

    bool confirmUnsaved() {
        if (generationActive_ && !dirty_) stopGeneration();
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
        view_->setDigits(QString());
        dirty_ = false;
        setWindowTitle("DX Studio");
        fileLabel_->setText("Untitled");
        countLabel_->setText("0");
        codecLabel_->setText("New document");
        progressText_->setText("New file • 0 digits");
        progressBar_->setValue(0);
    }

    void generate(uint8_t id) {
        if (!confirmUnsaved()) return;
        bool ok = false;
        const int count = QInputDialog::getInt(this, "Generate digits", "Number of digits:", 100000, 1, 10000000, 1000, &ok);
        if (!ok) return;
        revealTimer_.stop();
        revealBuffer_.clear();
        revealPosition_ = 0;
        view_->setDigits(QString());
        currentPath_.clear();
        generationActive_ = true;
        discardGenerationResult_ = false;
        stopButton_->setEnabled(true);
        progressBar_->setRange(0, count);
        progressBar_->setValue(0);
        progressText_->setText(QString("Calculating %1 digits...").arg(count));
        codecLabel_->setText(QString("Generator • %1").arg(dx::constantName(id)));
        fileLabel_->setText("Generated data");
        countLabel_->setText("0");
        setBusy("Calculating in background...");
        openWatcher_.setFuture(QtConcurrent::run([id, count, decimal = decimalCheck_->isChecked()] {
            std::string result = dx::constantDigits(id, uint64_t(count));
            if (decimal && result.size() > 1) result.insert(1, ".");
            return QString::fromStdString(result);
        }));
    }

    void revealNextChunk() {
        if (!generationActive_) { revealTimer_.stop(); return; }
        const qsizetype chunk = 320;
        const qsizetype end = std::min<qsizetype>(revealBuffer_.size(), revealPosition_ + chunk);
        view_->appendDigits(revealBuffer_.mid(int(revealPosition_), int(end - revealPosition_)));
        revealPosition_ = end;
        const qsizetype totalDigits = revealBuffer_.size() - (revealBuffer_.contains('.') ? 1 : 0);
        const qsizetype shownDigits = revealPosition_ - (revealBuffer_.left(int(revealPosition_)).contains('.') ? 1 : 0);
        progressBar_->setValue(int(revealPosition_));
        progressText_->setText(QString("Generated %1 / %2 digits").arg(qlonglong(shownDigits)).arg(qlonglong(totalDigits)));
        countLabel_->setText(QString::number(qlonglong(shownDigits)));
        if (revealPosition_ >= revealBuffer_.size()) {
            revealTimer_.stop();
            generationActive_ = false;
            stopButton_->setEnabled(false);
            dirty_ = true;
            setWindowTitle("DX Studio *");
            codecLabel_->setText("Generator • ready to save");
            statusBar()->showMessage("Generation display complete", 5000);
        }
    }

    void stopGeneration() {
        if (!generationActive_) return;
        revealTimer_.stop();
        if (openWatcher_.isRunning()) discardGenerationResult_ = true;
        generationActive_ = false;
        stopButton_->setEnabled(false);
        dirty_ = !view_->digits().isEmpty();
        setWindowTitle(dirty_ ? "DX Studio *" : "DX Studio");
        codecLabel_->setText(view_->digits().isEmpty() ? "Generation stopped" : "Partial generation");
        statusBar()->showMessage("Stopped displaying generated digits. Visible digits remain in the document.", 6000);
    }

    bool saveDx() {
        const QString initial = currentPath_.isEmpty() ? "untitled.dx" : currentPath_;
        const QString path = QFileDialog::getSaveFileName(this, "Save DXFS container", initial, "DXFS containers (*.dx)");
        if (path.isEmpty()) return false;
        try {
            const std::string digits = view_->digits().toStdString();
            dx::File encoded = dx::encode(digits, "auto");
            const auto bytes = dx::serialize(encoded);
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly)) throw std::runtime_error(file.errorString().toStdString());
            if (file.write(reinterpret_cast<const char*>(bytes.data()), qint64(bytes.size())) != qint64(bytes.size()))
                throw std::runtime_error(file.errorString().toStdString());
            if (!file.commit()) throw std::runtime_error(file.errorString().toStdString());
            currentPath_ = path;
            dirty_ = false;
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
        if (view_->digits().isEmpty()) return;
        const QString path = QFileDialog::getSaveFileName(this, "Export document", "digits.txt",
            "Text (*.txt);;Markdown (*.md);;CSV (*.csv);;JSON (*.json);;HTML (*.html);;XML (*.xml);;All files (*)");
        if (path.isEmpty()) return;
        const QString digitData = view_->digits();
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
