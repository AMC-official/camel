#ifndef WIDGETS_H
#define WIDGETS_H

#include <QComboBox>
#include <QIcon>
#include <QList>
#include <QPlainTextEdit>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QTextDocument>
#include <QVector>

// One block of an AI reply: either Markdown text or a fenced code block.
struct MdBlock {
    bool code = false;
    QString text;
    QString lang;
};

// Split Markdown into text blocks and fenced code blocks. An open fence that
// is still streaming is returned as a code block with the text so far.
QList<MdBlock> parseMarkdownBlocks(const QString &full);

// Render Markdown (headings, bold, italic, inline code, lists, quotes, links,
// rules) to the small HTML subset that QLabel rich text understands.
QString markdownToHtml(const QString &text);

// Monochrome line icons for the activity bar (drawn, no image assets).
QIcon makeActivityIcon(const QString &name);

// A QComboBox whose popup opens from the top edge of the combo box
// (not centred on the selected item), expands to fit the longest item,
// and scrolls after a limited number of visible rows.
class CamelComboBox : public QComboBox {
    Q_OBJECT
public:
    explicit CamelComboBox(QWidget *parent = nullptr);
protected:
    void showPopup() override;
};

// Per-language syntax highlighter for fenced code blocks and the Alpaca
// editor/viewer. Uses a small scanner so comments and strings win over
// keywords, with multi-line comment/string state across lines.
class CamelSyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    explicit CamelSyntaxHighlighter(QTextDocument *doc, const QString &language);
protected:
    void highlightBlock(const QString &text) override;
private:
    enum class Lang {
        Plain, CLike, Python, Shell, Go, Rust, Java, CSharp, JavaScript, TypeScript,
        Kotlin, Swift, PHP, Ruby, Lua, SQL, JSON, HTML, XML, CSS, YAML, INI, TOML,
        Diff, Markdown, Makefile
    };
    void configure(const QString &language);
    int findStringEnd(const QString &text, int from, const QString &delim,
                      bool allowEscapes) const;
    void markMask(QVector<quint8> &mask, int start, int len);
    void formatStringSpan(const QString &text, int start, int len, QVector<quint8> &mask,
                          bool keyStyle = false, bool allowEscapes = true);
    void formatMarkdown(const QString &text);
    void formatDiff(const QString &text);
    void formatCode(const QString &text, const QVector<quint8> &mask);
    void formatCodeSegment(const QString &text, int start, int len,
                           const QVector<quint8> &mask);

    Lang m_lang = Lang::CLike;
    QString m_lineComment;
    QString m_blockStart;
    QString m_blockEnd;
    bool m_tripleDouble = false;
    bool m_tripleSingle = false;
    bool m_backtick = false;
    bool m_html = false;
    bool m_caseInsensitive = false;
    bool m_hashNeedsSpace = false;
    QSet<QString> m_keywords;
    QSet<QString> m_constants;
    QSet<QString> m_types;
    QTextCharFormat m_kwFmt;
    QTextCharFormat m_strFmt;
    QTextCharFormat m_escFmt;
    QTextCharFormat m_cmtFmt;
    QTextCharFormat m_numFmt;
    QTextCharFormat m_typeFmt;
    QTextCharFormat m_funcFmt;
    QTextCharFormat m_opFmt;
    QTextCharFormat m_preFmt;
    QTextCharFormat m_decFmt;
    QTextCharFormat m_headFmt;
    QTextCharFormat m_linkFmt;
    QTextCharFormat m_keyFmt;
    QTextCharFormat m_varFmt;
    QTextCharFormat m_diffAddFmt;
    QTextCharFormat m_diffDelFmt;
    QTextCharFormat m_diffHunkFmt;
    QTextCharFormat m_diffMetaFmt;
};

// Console log view with timestamped, syntax-coloured lines.
class ConsoleView : public QPlainTextEdit {
    Q_OBJECT
public:
    enum Kind {
        Info,     // neutral event line
        Prompt,   // the "> :command args" the user typed
        Output,   // engine output / command result
        Muted,    // hints and secondary notes
        Success,  // ✓ lines
        Error,    // ✗ lines
        Warning,  // caveats
        Thinking, // model thinking text
        Stats,    // token / speed stats
        Command   // request lines (POST /config ...)
    };

    explicit ConsoleView(QWidget *parent = nullptr);

    QSize minimumSizeHint() const override;

    void appendLine(const QString &text, Kind kind = Info);
    void appendLines(const QStringList &lines, Kind kind = Output);

private:
    void appendColored(const QList<QPair<QString, QColor>> &runs);
    void insertParts(const QString &text, Kind kind);
};

#endif // WIDGETS_H
