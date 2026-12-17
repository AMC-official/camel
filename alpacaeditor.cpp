#include "alpacaeditor.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QPushButton>
#include <QFileInfo>
#include <QSaveFile>
#include <QShortcut>
#include <QTextCursor>
#include <QVBoxLayout>

static const QStringList kLanguages = {
    QStringLiteral("C"), QStringLiteral("C#"), QStringLiteral("C++"),
    QStringLiteral("CSS"), QStringLiteral("Diff"), QStringLiteral("Go"),
    QStringLiteral("HTML"), QStringLiteral("INI"), QStringLiteral("Java"),
    QStringLiteral("JavaScript"), QStringLiteral("JSON"), QStringLiteral("Kotlin"),
    QStringLiteral("Lua"), QStringLiteral("Makefile"), QStringLiteral("Markdown"),
    QStringLiteral("PHP"), QStringLiteral("Plain text"), QStringLiteral("Python"),
    QStringLiteral("Ruby"), QStringLiteral("Rust"), QStringLiteral("Shell"),
    QStringLiteral("SQL"), QStringLiteral("Swift"), QStringLiteral("TOML"),
    QStringLiteral("TypeScript"), QStringLiteral("XML"), QStringLiteral("YAML")
};

AlpacaEditor::AlpacaEditor(QWidget *parent, bool readOnly)
    : QDialog(parent)
{
    setWindowTitle(readOnly ? QStringLiteral("Alpaca Viewer")
                            : QStringLiteral("Alpaca Editor"));
    resize(900, 600);
    setModal(true);
    m_readOnly = readOnly;
    buildUi();
    if (m_readOnly && m_edit)
        m_edit->setReadOnly(true);
    updateStatus();
}

AlpacaEditor::~AlpacaEditor()
{
    delete m_highlighter;
    m_highlighter = nullptr;
}

void AlpacaEditor::setContent(const QString &text, const QString &name, int attachmentIndex)
{
    if (!name.isEmpty())
        m_name = name;
    m_attachmentIndex = attachmentIndex;
    if (m_filenameLabel)
        m_filenameLabel->setText(m_name);
    m_originalText = text;
    if (m_edit) {
        m_edit->setPlainText(text);
        m_edit->moveCursor(QTextCursor::Start);
    }
    m_dirty = false;
    const QString lang = guessLanguage(m_name);
    if (m_langCombo)
        m_langCombo->setCurrentText(lang);
    updateStatus();
}

QString AlpacaEditor::content() const
{
    return m_edit ? m_edit->toPlainText() : QString();
}

void AlpacaEditor::buildUi()
{
    setStyleSheet(QStringLiteral("QDialog { background: #1E1E1E; color: #E8E8E8; }"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    auto *topRow = new QHBoxLayout;
    m_filenameLabel = new QLabel(m_name, this);
    m_filenameLabel->setStyleSheet(QStringLiteral("color:#E8E8E8;font-weight:bold;"));
    topRow->addWidget(m_filenameLabel, 1);

    m_langCombo = new QComboBox(this);
    m_langCombo->addItems(kLanguages);
    m_langCombo->setCurrentText(QStringLiteral("Plain text"));
    connect(m_langCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AlpacaEditor::onLanguageChanged);
    topRow->addWidget(m_langCombo);
    layout->addLayout(topRow);

    m_edit = new QPlainTextEdit(this);
    m_edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_edit->setStyleSheet(QStringLiteral("QPlainTextEdit { background:#1E1E1E; color:#E8E8E8; border:1px solid #333; }"));
    m_edit->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    if (m_readOnly)
        m_edit->setReadOnly(true);
    layout->addWidget(m_edit, 1);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setStyleSheet(QStringLiteral("color:#FF6B6B;font-size:13px;"));
    m_errorLabel->setAlignment(Qt::AlignCenter);
    m_errorLabel->setVisible(false);
    layout->addWidget(m_errorLabel);

    // Find bar
    m_findBar = new QWidget(this);
    auto *findRow = new QHBoxLayout(m_findBar);
    findRow->setContentsMargins(0, 0, 0, 0);
    m_findEdit = new QLineEdit(m_findBar);
    m_findEdit->setPlaceholderText(QStringLiteral("Find..."));
    findRow->addWidget(m_findEdit);
    QPushButton *nextBtn = new QPushButton(QStringLiteral("Next"), m_findBar);
    QPushButton *prevBtn = new QPushButton(QStringLiteral("Prev"), m_findBar);
    findRow->addWidget(nextBtn);
    findRow->addWidget(prevBtn);
    connect(nextBtn, &QPushButton::clicked, this, &AlpacaEditor::onFindNext);
    connect(prevBtn, &QPushButton::clicked, this, &AlpacaEditor::onFindPrev);
    m_findBar->setVisible(false);
    layout->addWidget(m_findBar);

    // Action buttons
    auto *btnRow = new QHBoxLayout;
    QPushButton *saveBtn = nullptr;
    QPushButton *exportBtn = nullptr;
    QPushButton *quitBtn = new QPushButton(QStringLiteral("Quit (Ctrl+Q)"), this);
    QPushButton *helpBtn = new QPushButton(QStringLiteral("Help (Ctrl+G)"), this);
    QPushButton *wrapBtn = new QPushButton(QStringLiteral("Wrap (Ctrl+W)"), this);
    QPushButton *findBtn = new QPushButton(QStringLiteral("Find (Ctrl+F)"), this);

    if (!m_readOnly) {
        saveBtn = new QPushButton(QStringLiteral("Save (Ctrl+S)"), this);
        exportBtn = new QPushButton(QStringLiteral("Export to disk..."), this);
        btnRow->addWidget(saveBtn);
        btnRow->addWidget(exportBtn);
    }
    btnRow->addWidget(quitBtn);
    btnRow->addWidget(helpBtn);
    btnRow->addWidget(wrapBtn);
    btnRow->addWidget(findBtn);
    btnRow->addStretch();
    layout->addLayout(btnRow);

    if (saveBtn)
        connect(saveBtn, &QPushButton::clicked, this, [this]() { onSave(); });
    if (exportBtn)
        connect(exportBtn, &QPushButton::clicked, this, [this]() { onExport(); });
    connect(quitBtn, &QPushButton::clicked, this, &AlpacaEditor::onQuit);
    connect(helpBtn, &QPushButton::clicked, this, &AlpacaEditor::onHelp);
    connect(wrapBtn, &QPushButton::clicked, this, &AlpacaEditor::onWrapToggle);
    connect(findBtn, &QPushButton::clicked, this, [this]() {
        m_findBar->setVisible(true);
        m_findEdit->setFocus();
    });

    m_status = new QLabel(this);
    m_status->setStyleSheet(QStringLiteral("color:#A0A0A0;font-size:11px;"));
    layout->addWidget(m_status);

    // Shortcuts
    auto addShortcut = [this](const QKeySequence &seq, const std::function<void()> &fn) {
        QShortcut *sc = new QShortcut(seq, this);
        connect(sc, &QShortcut::activated, this, [fn]() { fn(); });
    };
    if (!m_readOnly) {
        addShortcut(QKeySequence::Save, [this]() { onSave(); });
    }
    addShortcut(QKeySequence::Quit, [this]() { onQuit(); });
    addShortcut(QKeySequence(Qt::CTRL | Qt::Key_G), [this]() { onHelp(); });
    addShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), [this]() { onWrapToggle(); });
    addShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), [this]() {
        m_findBar->setVisible(true);
        m_findEdit->setFocus();
    });
    if (!m_readOnly) {
        addShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z), [this]() { m_edit->undo(); });
        addShortcut(QKeySequence(Qt::CTRL | Qt::Key_Y), [this]() { m_edit->redo(); });
    }

    connect(m_edit, &QPlainTextEdit::textChanged, this, [this]() {
        markDirty(m_edit->toPlainText() != m_originalText);
        updateStatus();
    });
    connect(m_edit, &QPlainTextEdit::cursorPositionChanged, this, [this]() { updateStatus(); });

    m_highlighter = new CamelSyntaxHighlighter(m_edit->document(), m_langCombo->currentText());
    updateStatus();
}

bool AlpacaEditor::onSave()
{
    if (m_readOnly)
        return false;
    const QString text = m_edit->toPlainText();
    if (text.toUtf8().size() > 1024 * 1024) {
        m_status->setText(QStringLiteral("Error: file too large (>1MB)"));
        m_status->setStyleSheet(QStringLiteral("color:#FF6B6B;font-size:11px;"));
        return false;
    }
    m_originalText = text;
    markDirty(false);
    m_status->setText(QStringLiteral("Saved!"));
    m_status->setStyleSheet(QStringLiteral("color:#6A9955;font-size:11px;"));
    emit contentSaved(m_name, text, m_attachmentIndex);
    return true;
}

void AlpacaEditor::onExport()
{
    if (m_readOnly)
        return;
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export to disk"),
                                                     QDir::homePath() + QStringLiteral("/") + m_name);
    if (path.isEmpty())
        return;
    const QByteArray data = m_edit->toPlainText().toUtf8();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly)) {
        m_status->setText(QStringLiteral("Error: cannot export"));
        m_status->setStyleSheet(QStringLiteral("color:#FF6B6B;font-size:11px;"));
        return;
    }
    sf.write(data);
    if (!sf.commit()) {
        m_status->setText(QStringLiteral("Error: export failed"));
        m_status->setStyleSheet(QStringLiteral("color:#FF6B6B;font-size:11px;"));
        return;
    }
    m_status->setText(QStringLiteral("Exported!"));
    m_status->setStyleSheet(QStringLiteral("color:#6A9955;font-size:11px;"));
}

void AlpacaEditor::onQuit()
{
    if (!confirmQuit())
        return;
    accept();
}

void AlpacaEditor::onHelp()
{
    showHelp();
}

void AlpacaEditor::onWrapToggle()
{
    m_wrap = !m_wrap;
    m_edit->setLineWrapMode(m_wrap ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
}

void AlpacaEditor::onFindNext()
{
    doFind(m_findEdit->text(), true);
}

void AlpacaEditor::onFindPrev()
{
    doFind(m_findEdit->text(), false);
}

void AlpacaEditor::onLanguageChanged(int index)
{
    Q_UNUSED(index);
    const QString lang = m_langCombo->currentText();
    delete m_highlighter;
    m_highlighter = new CamelSyntaxHighlighter(m_edit->document(), lang);
    if (!m_readOnly)
        updateStatus();
}

void AlpacaEditor::updateStatus()
{
    if (m_readOnly) {
        QTextCursor c = m_edit->textCursor();
        const int line = c.blockNumber() + 1;
        const int col = c.columnNumber() + 1;
        m_status->setText(QStringLiteral("Ln %1, Col %2  |  Read-only snapshot").arg(line).arg(col));
        m_status->setStyleSheet(QStringLiteral("color:#A0A0A0;font-size:11px;"));
        return;
    }
    QTextCursor c = m_edit->textCursor();
    const int line = c.blockNumber() + 1;
    const int col = c.columnNumber() + 1;
    QString dirty = m_dirty ? QStringLiteral(" [Modified]") : QString();
    m_status->setText(QStringLiteral("Ln %1, Col %2%3  |  %4").arg(line).arg(col).arg(dirty, m_name));
    m_status->setStyleSheet(QStringLiteral("color:#A0A0A0;font-size:11px;"));
}

void AlpacaEditor::showHelp()
{
    const QString text = m_readOnly
        ? QStringLiteral("Ctrl+Q Quit\nCtrl+G Help\nCtrl+W Wrap\nCtrl+F Find\nEsc Close")
        : QStringLiteral("Ctrl+S Save\nCtrl+Q Quit\nCtrl+G Help\nCtrl+W Wrap\nCtrl+F Find\nCtrl+Z Undo\nCtrl+Y Redo\nEsc Close");
    QMessageBox::information(this, QStringLiteral("Alpaca Help"), text);
}

void AlpacaEditor::doFind(const QString &text, bool forward)
{
    if (text.isEmpty())
        return;
    QTextDocument *doc = m_edit->document();
    QList<QTextEdit::ExtraSelection> sels;
    QTextCursor c(doc);
    while (true) {
        c = doc->find(text, c);
        if (c.isNull())
            break;
        QTextEdit::ExtraSelection sel;
        sel.cursor = c;
        sel.format.setBackground(QColor(QStringLiteral("#3A3A3A")));
        sels.append(sel);
        c.movePosition(QTextCursor::NextCharacter);
    }
    m_edit->setExtraSelections(sels);

    QTextCursor cur = m_edit->textCursor();
    QTextDocument::FindFlags flags = forward ? QTextDocument::FindFlags() : QTextDocument::FindBackward;
    QTextCursor found = doc->find(text, cur, flags);
    if (found.isNull()) {
        cur.movePosition(forward ? QTextCursor::Start : QTextCursor::End);
        found = doc->find(text, cur, flags);
    }
    if (!found.isNull()) {
        m_edit->setTextCursor(found);
    }
}

QString AlpacaEditor::guessLanguage(const QString &name) const
{
    const QString ext = QFileInfo(name).suffix().toLower();
    if (ext == QStringLiteral("go")) return QStringLiteral("Go");
    if (ext == QStringLiteral("py")) return QStringLiteral("Python");
    if (ext == QStringLiteral("js")) return QStringLiteral("JavaScript");
    if (ext == QStringLiteral("ts")) return QStringLiteral("TypeScript");
    if (ext == QStringLiteral("json")) return QStringLiteral("JSON");
    if (ext == QStringLiteral("yml") || ext == QStringLiteral("yaml")) return QStringLiteral("YAML");
    if (ext == QStringLiteral("toml")) return QStringLiteral("TOML");
    if (ext == QStringLiteral("html") || ext == QStringLiteral("htm")) return QStringLiteral("HTML");
    if (ext == QStringLiteral("css")) return QStringLiteral("CSS");
    if (ext == QStringLiteral("md")) return QStringLiteral("Markdown");
    if (ext == QStringLiteral("sh") || ext == QStringLiteral("bash")) return QStringLiteral("Shell");
    if (ext == QStringLiteral("c")) return QStringLiteral("C");
    if (ext == QStringLiteral("cpp") || ext == QStringLiteral("cc")) return QStringLiteral("C++");
    if (ext == QStringLiteral("cs")) return QStringLiteral("C#");
    if (ext == QStringLiteral("java")) return QStringLiteral("Java");
    if (ext == QStringLiteral("rs")) return QStringLiteral("Rust");
    if (ext == QStringLiteral("swift")) return QStringLiteral("Swift");
    if (ext == QStringLiteral("kt")) return QStringLiteral("Kotlin");
    if (ext == QStringLiteral("rb")) return QStringLiteral("Ruby");
    if (ext == QStringLiteral("php")) return QStringLiteral("PHP");
    if (ext == QStringLiteral("lua")) return QStringLiteral("Lua");
    if (ext == QStringLiteral("sql")) return QStringLiteral("SQL");
    if (ext == QStringLiteral("xml")) return QStringLiteral("XML");
    if (ext == QStringLiteral("diff") || ext == QStringLiteral("patch")) return QStringLiteral("Diff");
    if (ext == QStringLiteral("mk") || ext == QStringLiteral("makefile")) return QStringLiteral("Makefile");
    if (ext == QStringLiteral("ini") || ext == QStringLiteral("cfg")) return QStringLiteral("INI");
    return QStringLiteral("Plain text");
}

void AlpacaEditor::markDirty(bool dirty)
{
    m_dirty = dirty;
}

bool AlpacaEditor::confirmQuit()
{
    if (m_readOnly || !m_dirty)
        return true;
    const auto reply = QMessageBox::question(this, QStringLiteral("Alpaca"),
        QStringLiteral("Unsaved changes. Save before quit?"),
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
    if (reply == QMessageBox::Cancel)
        return false;
    if (reply == QMessageBox::Yes) {
        if (!onSave())
            return false;
    }
    return true;
}

void AlpacaEditor::closeEvent(QCloseEvent *event)
{
    if (!confirmQuit()) {
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

bool AlpacaEditor::eventFilter(QObject *watched, QEvent *event)
{
    Q_UNUSED(watched);
    return QDialog::eventFilter(watched, event);
}