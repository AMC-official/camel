#ifndef ALPACAEDITOR_H
#define ALPACAEDITOR_H

#include <QDialog>
#include <QPlainTextEdit>
#include <QString>
#include "widgets.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTextEdit;

// Read-write Alpaca editor. Saves to an in-memory attachment snapshot instead
// of writing to disk.
class AlpacaEditor : public QDialog {
    Q_OBJECT
public:
    explicit AlpacaEditor(QWidget *parent = nullptr, bool readOnly = false);
    ~AlpacaEditor() override;

    void setContent(const QString &text, const QString &name = QStringLiteral("untitled.txt"),
                    int attachmentIndex = -1);
    void setAttachmentIndex(int index) { m_attachmentIndex = index; }

    QString content() const;
    QString fileName() const { return m_name; }
    int attachmentIndex() const { return m_attachmentIndex; }
    bool isDirty() const { return m_dirty; }

signals:
    // Emitted by Save. The content is kept as a read-only snapshot in the
    // pending composer state; no file is written to disk.
    void contentSaved(const QString &name, const QString &content, int attachmentIndex);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    bool onSave();
    void onExport();
    void onQuit();
    void onHelp();
    void onWrapToggle();
    void onFindNext();
    void onFindPrev();
    void onLanguageChanged(int index);

private:
    void buildUi();
    void updateStatus();
    void showHelp();
    void doFind(const QString &text, bool forward);
    void setLanguage(const QString &lang);
    bool confirmQuit();
    void markDirty(bool dirty);
    QString guessLanguage(const QString &name) const;

    QPlainTextEdit *m_edit = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_filenameLabel = nullptr;
    QComboBox *m_langCombo = nullptr;
    QLineEdit *m_findEdit = nullptr;
    QWidget *m_findBar = nullptr;
    QLabel *m_errorLabel = nullptr;
    CamelSyntaxHighlighter *m_highlighter = nullptr;

    QString m_name = QStringLiteral("untitled.txt");
    QString m_originalText;
    bool m_readOnly = false;
    bool m_dirty = false;
    bool m_wrap = true;
    int m_attachmentIndex = -1;
    int m_lastFindPos = 0;
};

// Read-only Alpaca viewer for saved attachment snapshots.
class AlpacaViewer : public AlpacaEditor {
    Q_OBJECT
public:
    explicit AlpacaViewer(QWidget *parent = nullptr)
        : AlpacaEditor(parent, true) { setWindowTitle(QStringLiteral("Alpaca Viewer")); }
    explicit AlpacaViewer(const QString &text, const QString &name, QWidget *parent = nullptr)
        : AlpacaEditor(parent, true) {
        setWindowTitle(QStringLiteral("Alpaca Viewer"));
        setContent(text, name, -1);
    }
};

#endif // ALPACAEDITOR_H