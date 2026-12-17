#include "widgets.h"

#include <QFontDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegularExpression>
#include <QAbstractItemView>
#include <QListView>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTime>
#include <QVector>

namespace {
const QColor kText = QColor(QStringLiteral("#E8E8E8"));
const QColor kMuted = QColor(QStringLiteral("#8C8C8C"));
const QColor kDim = QColor(QStringLiteral("#6A6A6A"));
const QColor kGreen = QColor(QStringLiteral("#6A9955"));
const QColor kRed = QColor(QStringLiteral("#F44747"));
const QColor kYellow = QColor(QStringLiteral("#DCDCAA"));
const QColor kTeal = QColor(QStringLiteral("#4EC9B0"));
const QColor kArg = QColor(QStringLiteral("#A8A8A8"));

QString escapeInline(const QString &raw)
{
    QString s = raw.toHtmlEscaped();

    // Inline code spans first, so emphasis never touches their content.
    QStringList codes;
    QString out;
    qsizetype last = 0;
    const QRegularExpression codeRe(QStringLiteral("`([^`]+)`"));
    auto it = codeRe.globalMatch(s);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        out += QString(QChar(1)) + QString::number(codes.size()) + QString(QChar(2));
        codes.append(m.captured(1));
        last = m.capturedEnd();
    }
    out += s.mid(last);
    s = out;

    static const QRegularExpression linkRe(
        QStringLiteral("\\[([^\\]]+)\\]\\((https?://[^)\\s]+)\\)"));
    s.replace(linkRe, QStringLiteral("<a href=\"\\2\" style=\"color:#A8A8A8;\">\\1</a>"));

    static const QRegularExpression strong1(QStringLiteral("\\*\\*([^*]+)\\*\\*"));
    static const QRegularExpression strong2(QStringLiteral("__([^_]+)__"));
    static const QRegularExpression strike(QStringLiteral("~~([^~]+)~~"));
    static const QRegularExpression em1(QStringLiteral("(?<![\\w*])\\*([^*\\n]+)\\*(?!\\*)"));
    static const QRegularExpression em2(QStringLiteral("(?<![\\w_])_([^_\\n]+)_(?![\\w_])"));
    s.replace(strong1, QStringLiteral("<b>\\1</b>"));
    s.replace(strong2, QStringLiteral("<b>\\1</b>"));
    s.replace(strike, QStringLiteral("<s>\\1</s>"));
    s.replace(em1, QStringLiteral("<i>\\1</i>"));
    s.replace(em2, QStringLiteral("<i>\\1</i>"));

    for (int i = 0; i < codes.size(); ++i) {
        const QString token = QString(QChar(1)) + QString::number(i) + QString(QChar(2));
        const QString html = QStringLiteral(
            "<code style=\"background-color:#2A2A2A; color:#D4D4D4; font-family:monospace;\">%1</code>")
            .arg(codes.at(i));
        s.replace(token, html);
    }
    return s;
}

QIcon iconFromDraw(const QString &name, const QColor &color)
{
    QPixmap pix(22, 22);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 1.6);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    if (name == QStringLiteral("chats")) {
        // Speech bubble with two text lines.
        p.drawRoundedRect(QRectF(3.5, 4.5, 15, 11), 2.5, 2.5);
        p.drawLine(QPointF(7, 15.5), QPointF(6, 19));
        p.drawLine(QPointF(6, 19), QPointF(10, 15.5));
        p.drawLine(QPointF(7, 8.5), QPointF(15, 8.5));
        p.drawLine(QPointF(7, 11.5), QPointF(12.5, 11.5));
    } else if (name == QStringLiteral("models")) {
        // Chip with pins.
        p.drawRoundedRect(QRectF(6, 6, 10, 10), 1.5, 1.5);
        p.drawRect(QRectF(9, 9, 4, 4));
        for (int i = 8; i <= 14; i += 3) {
            p.drawLine(QPointF(i, 3), QPointF(i, 6));
            p.drawLine(QPointF(i, 16), QPointF(i, 19));
            p.drawLine(QPointF(3, i), QPointF(6, i));
            p.drawLine(QPointF(16, i), QPointF(19, i));
        }
    } else if (name == QStringLiteral("settings")) {
        // Three sliders.
        p.drawLine(QPointF(4, 6), QPointF(18, 6));
        p.drawLine(QPointF(4, 11), QPointF(18, 11));
        p.drawLine(QPointF(4, 16), QPointF(18, 16));
        p.setBrush(color);
        p.drawEllipse(QPointF(8, 6), 2, 2);
        p.drawEllipse(QPointF(15, 11), 2, 2);
        p.drawEllipse(QPointF(10, 16), 2, 2);
    } else if (name == QStringLiteral("console")) {
        // Terminal: >_
        p.drawRoundedRect(QRectF(3.5, 4.5, 15, 13), 2, 2);
        p.drawLine(QPointF(7, 8.5), QPointF(10, 11));
        p.drawLine(QPointF(7, 13.5), QPointF(10, 11));
        p.drawLine(QPointF(11.5, 13.5), QPointF(15, 13.5));
    } else if (name == QStringLiteral("monitor")) {
        // Activity monitor: three bars on a baseline.
        p.drawRoundedRect(QRectF(3.5, 4.5, 15, 13), 2, 2);
        p.drawLine(QPointF(6.5, 14.5), QPointF(6.5, 11));
        p.drawLine(QPointF(11, 14.5), QPointF(11, 8));
        p.drawLine(QPointF(15.5, 14.5), QPointF(15.5, 10));
    } else if (name == QStringLiteral("about")) {
        // Information circle.
        p.drawEllipse(QPointF(11, 11), 8, 8);
        p.drawLine(QPointF(11, 10), QPointF(11, 15));
        p.setBrush(color);
        p.drawEllipse(QPointF(11, 7.2), 1, 1);
    } else {
        p.drawEllipse(QPointF(11, 11), 7, 7);
    }
    p.end();
    return QIcon(pix);
}
} // namespace

// ---- Markdown ----------------------------------------------------------

QList<MdBlock> parseMarkdownBlocks(const QString &full)
{
    QList<MdBlock> out;
    qsizetype pos = 0;
    while (pos <= full.size()) {
        const qsizetype fence = full.indexOf(QStringLiteral("```"), pos);
        if (fence < 0) {
            const QString chunk = full.mid(pos).trimmed();
            if (!chunk.isEmpty())
                out.append({false, chunk, QString()});
            break;
        }
        if (fence > pos) {
            const QString chunk = full.mid(pos, fence - pos).trimmed();
            if (!chunk.isEmpty())
                out.append({false, chunk, QString()});
        }
        const qsizetype nl = full.indexOf(QLatin1Char('\n'), fence);
        if (nl < 0)
            break; // the opening fence line is still streaming
        const QString langLine = full.mid(fence + 3, nl - (fence + 3)).trimmed();
        const QString lang = langLine.section(QLatin1Char(' '), 0, 0, QString::SectionSkipEmpty);
        const qsizetype close = full.indexOf(QStringLiteral("```"), nl + 1);
        auto cleanCode = [](QString c) {
            while (c.endsWith(QLatin1Char('\n')) || c.endsWith(QLatin1Char('\r')))
                c.chop(1);
            return c;
        };
        if (close < 0) {
            const QString code = cleanCode(full.mid(nl + 1));
            if (!code.isEmpty())
                out.append({true, code, lang});
            break;
        }
        const QString code = cleanCode(full.mid(nl + 1, close - (nl + 1)));
        if (!code.trimmed().isEmpty())
            out.append({true, code, lang});
        pos = close + 3;
        if (pos < full.size() && full.at(pos) == QLatin1Char('\n'))
            ++pos;
    }
    return out;
}

namespace {
bool isTableRow(const QString &t)
{
    const QString s = t.trimmed();
    if (!s.contains(QLatin1Char('|')))
        return false;
    // A table row has at least one pipe separating cells.
    return s.count(QLatin1Char('|')) >= 1;
}

bool isTableSeparator(const QString &t)
{
    const QString s = t.trimmed();
    if (!s.contains(QLatin1Char('|')) || !s.contains(QLatin1Char('-')))
        return false;
    QString cleaned = s;
    cleaned.remove(QLatin1Char('|'));
    cleaned.remove(QLatin1Char(':'));
    cleaned.remove(QLatin1Char('-'));
    cleaned.remove(QLatin1Char(' '));
    return cleaned.isEmpty();
}

QStringList splitTableRow(const QString &t)
{
    QString s = t.trimmed();
    if (s.startsWith(QLatin1Char('|')))
        s.remove(0, 1);
    if (s.endsWith(QLatin1Char('|')))
        s.chop(1);
    return s.split(QLatin1Char('|'));
}
} // namespace

QString markdownToHtml(const QString &text)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    QString html;
    QString para;
    bool paraOpen = false;
    bool ul = false;
    bool ol = false;
    bool quote = false;

    auto closePara = [&]() {
        if (paraOpen) {
            html += QStringLiteral("<p style=\"margin:0 0 5px 0;\">") + para + QStringLiteral("</p>");
            para.clear();
            paraOpen = false;
        }
    };
    auto closeLists = [&]() {
        if (ul) {
            html += QStringLiteral("</ul>");
            ul = false;
        }
        if (ol) {
            html += QStringLiteral("</ol>");
            ol = false;
        }
    };
    auto closeQuote = [&]() {
        if (quote) {
            html += QStringLiteral("</blockquote>");
            quote = false;
        }
    };

    static const QRegularExpression headingRe(QStringLiteral("^(#{1,6})\\s+(.*)$"));
    static const QRegularExpression ulRe(QStringLiteral("^[-*+]\\s+(.*)$"));
    static const QRegularExpression olRe(QStringLiteral("^(\\d+)[.)]\\s+(.*)$"));
    static const QRegularExpression ruleRe(QStringLiteral("^(\\*\\*\\*|---|___)$"));

    int i = 0;
    while (i < static_cast<int>(lines.size())) {
        const QString t = lines.at(i).trimmed();
        if (t.isEmpty()) {
            closePara();
            closeLists();
            closeQuote();
            ++i;
            continue;
        }

        // Markdown table: header row followed by a separator row.
        if (i + 1 < lines.size() && isTableRow(t) && isTableSeparator(lines.at(i + 1).trimmed())) {
            closePara();
            closeLists();
            closeQuote();

            const QStringList headerCells = splitTableRow(t);
            const QStringList sepCells = splitTableRow(lines.at(i + 1).trimmed());
            QStringList aligns;
            for (const QString &s : sepCells) {
                const QString c = s.trimmed();
                const bool left = c.startsWith(QLatin1Char(':'));
                const bool right = c.endsWith(QLatin1Char(':'));
                if (left && right)
                    aligns.append(QStringLiteral("center"));
                else if (right)
                    aligns.append(QStringLiteral("right"));
                else
                    aligns.append(QStringLiteral("left"));
            }
            while (aligns.size() < headerCells.size())
                aligns.append(QStringLiteral("left"));

            QString tableHtml = QStringLiteral("<table width=\"100%\" style=\"border-collapse:collapse; margin:6px 0;\">");
            // header
            tableHtml += QStringLiteral("<tr>");
            for (int c = 0; c < headerCells.size(); ++c) {
                const QString al = (c < aligns.size()) ? aligns.at(c) : QStringLiteral("left");
                tableHtml += QStringLiteral(
                    "<th style=\"background-color:#222222; color:#E8E8E8; border:1px solid #333333; "
                    "padding:4px 8px; text-align:%1; font-weight:700;\">%2</th>")
                    .arg(al, escapeInline(headerCells.at(c).trimmed()));
            }
            tableHtml += QStringLiteral("</tr>");

            ++i; // skip header
            ++i; // skip separator
            int rowIdx = 0;
            while (i < static_cast<int>(lines.size()) && isTableRow(lines.at(i).trimmed())) {
                const QStringList cells = splitTableRow(lines.at(i).trimmed());
                tableHtml += QStringLiteral("<tr>");
                for (int c = 0; c < headerCells.size(); ++c) {
                    const QString cellText = (c < cells.size()) ? cells.at(c).trimmed() : QString();
                    const QString bg = (rowIdx % 2 == 0) ? QStringLiteral("#1E1E1E")
                                                          : QStringLiteral("#2A2A2A");
                    const QString al = (c < aligns.size()) ? aligns.at(c) : QStringLiteral("left");
                    tableHtml += QStringLiteral(
                        "<td style=\"background-color:%1; color:#E8E8E8; border:1px solid #333333; "
                        "padding:4px 8px; text-align:%2;\">%3</td>")
                        .arg(bg, al, escapeInline(cellText));
                }
                tableHtml += QStringLiteral("</tr>");
                ++i;
                ++rowIdx;
            }
            tableHtml += QStringLiteral("</table>");
            html += tableHtml;
            continue;
        }

        QRegularExpressionMatch m = headingRe.match(t);
        if (m.hasMatch()) {
            closePara();
            closeLists();
            closeQuote();
            const int level = qBound(1, int(m.captured(1).size()), 4);
            const int px = level == 1 ? 17 : level == 2 ? 15 : level == 3 ? 13 : 12;
            html += QStringLiteral("<h%1 style=\"font-size:%2px; font-weight:700; margin:6px 0 3px 0;\">%3</h%1>")
                        .arg(level)
                        .arg(px)
                        .arg(escapeInline(m.captured(2)));
            ++i;
            continue;
        }
        if (ruleRe.match(t).hasMatch()) {
            closePara();
            closeLists();
            closeQuote();
            html += QStringLiteral("<hr style=\"border:none; border-top:1px solid #3C3C3C; margin:6px 0;\"/>");
            ++i;
            continue;
        }
        if (t.startsWith(QLatin1Char('>'))) {
            closePara();
            closeLists();
            QString q = t.mid(1);
            if (q.startsWith(QLatin1Char(' ')))
                q.remove(0, 1);
            if (!quote) {
                html += QStringLiteral("<blockquote style=\"margin:4px 0 4px 0; padding-left:8px; "
                                       "border-left:2px solid #4A4A4A; color:#A8A8A8;\">");
                quote = true;
            } else {
                html += QStringLiteral("<br/>");
            }
            html += escapeInline(q);
            ++i;
            continue;
        }
        closeQuote();

        m = ulRe.match(t);
        if (m.hasMatch()) {
            closePara();
            if (ol) {
                html += QStringLiteral("</ol>");
                ol = false;
            }
            if (!ul) {
                html += QStringLiteral("<ul style=\"margin:3px 0 5px 0;\">");
                ul = true;
            }
            html += QStringLiteral("<li style=\"margin:1px 0;\">") + escapeInline(m.captured(1))
                    + QStringLiteral("</li>");
            ++i;
            continue;
        }
        m = olRe.match(t);
        if (m.hasMatch()) {
            closePara();
            if (ul) {
                html += QStringLiteral("</ul>");
                ul = false;
            }
            if (!ol) {
                html += QStringLiteral("<ol style=\"margin:3px 0 5px 0;\">");
                ol = true;
            }
            html += QStringLiteral("<li style=\"margin:1px 0;\">") + escapeInline(m.captured(2))
                    + QStringLiteral("</li>");
            ++i;
            continue;
        }
        if (ul || ol)
            closeLists();
        if (paraOpen)
            para += QStringLiteral("<br/>");
        para += escapeInline(t);
        paraOpen = true;
        ++i;
    }
    closePara();
    closeLists();
    closeQuote();
    if (html.isEmpty())
        html = QStringLiteral("<p style=\"margin:0;\"></p>");
    return html;
}

QIcon makeActivityIcon(const QString &name)
{
    QIcon icon;
    icon.addPixmap(iconFromDraw(name, QColor(QStringLiteral("#8C8C8C"))).pixmap(22, 22),
                   QIcon::Normal, QIcon::Off);
    icon.addPixmap(iconFromDraw(name, QColor(QStringLiteral("#E8E8E8"))).pixmap(22, 22),
                   QIcon::Normal, QIcon::On);
    icon.addPixmap(iconFromDraw(name, QColor(QStringLiteral("#555555"))).pixmap(22, 22),
                   QIcon::Disabled, QIcon::Off);
    return icon;
}

// ---- Console -----------------------------------------------------------

ConsoleView::ConsoleView(QWidget *parent)
    : QPlainTextEdit(parent)
{
    setObjectName(QStringLiteral("consoleEdit"));
    setReadOnly(true);
    setUndoRedoEnabled(false);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    setFrameShape(QFrame::NoFrame);
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setMaximumBlockCount(4000);
    QPalette p = palette();
    p.setColor(QPalette::Base, QColor(QStringLiteral("#1E1E1E")));
    p.setColor(QPalette::Window, QColor(QStringLiteral("#1E1E1E")));
    p.setColor(QPalette::Text, kText);
    p.setColor(QPalette::Highlight, QColor(QStringLiteral("#37373D")));
    p.setColor(QPalette::HighlightedText, kText);
    setPalette(p);
    viewport()->setPalette(p);
    viewport()->setAutoFillBackground(true);
}

QSize ConsoleView::minimumSizeHint() const
{
    const int ls = QFontMetrics(font()).lineSpacing();
    return QSize(80, qMax(40, 2 * ls + 4));
}

void ConsoleView::appendColored(const QList<QPair<QString, QColor>> &runs)
{
    QTextCursor cursor(document());
    cursor.movePosition(QTextCursor::End);
    if (!document()->isEmpty())
        cursor.insertBlock();

    for (const auto &run : runs) {
        QTextCharFormat fmt;
        if (run.second.isValid())
            fmt.setForeground(run.second);
        cursor.insertText(run.first, fmt);
    }
    QScrollBar *bar = verticalScrollBar();
    bar->setValue(bar->maximum());
}

void ConsoleView::insertParts(const QString &text, Kind kind)
{
    QList<QPair<QString, QColor>> runs;
    const QString stamp = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
    runs.append({QStringLiteral("[%1] ").arg(stamp), kDim});

    auto add = [&](const QString &s, const QColor &c) {
        if (!s.isEmpty())
            runs.append({s, c});
    };

    switch (kind) {
    case Prompt: {
        QString rest = text;
        if (rest.startsWith(QStringLiteral("> "))) {
            add(QStringLiteral("> "), kMuted);
            rest = rest.mid(2);
        }
        QString cmd = rest.section(QLatin1Char(' '), 0, 0);
        QString args = rest.mid(cmd.size());
        add(cmd, kYellow);
        // Flags and arguments get their own shade.
        add(args, kArg);
        break;
    }
    case Info:
        add(text, kText);
        break;
    case Output: {
        if (text.startsWith(QStringLiteral("✓"))) {
            add(text, kGreen);
            break;
        }
        if (text.startsWith(QStringLiteral("✗"))) {
            add(text, kRed);
            break;
        }
        if (text.startsWith(QStringLiteral("(")) || text.startsWith(QStringLiteral("  ("))) {
            add(text, kMuted);
            break;
        }
        // Colour a leading "Label:" part muted, then the value.
        const int colon = text.indexOf(QLatin1Char(':'));
        if (colon > 0 && colon <= 20 && !text.left(colon).contains(QLatin1Char(' '))) {
            add(text.left(colon + 1), kMuted);
            add(text.mid(colon + 1), kText);
        } else {
            add(text, kText);
        }
        break;
    }
    case Muted:
        add(text, kMuted);
        break;
    case Success:
        add(text, kGreen);
        break;
    case Error:
        add(text, kRed);
        break;
    case Warning:
        add(text, kYellow);
        break;
    case Thinking:
        add(text, kMuted);
        break;
    case Stats:
        add(text, kTeal);
        break;
    case Command:
        add(text, kYellow);
        break;
    }
    appendColored(runs);
}

void ConsoleView::appendLine(const QString &text, Kind kind)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines)
        insertParts(line, kind);
}

void ConsoleView::appendLines(const QStringList &lines, Kind kind)
{
    for (const QString &line : lines)
        appendLine(line, kind);
}

// ---- CamelComboBox ------------------------------------------------------

CamelComboBox::CamelComboBox(QWidget *parent)
    : QComboBox(parent)
{
    setMaxVisibleItems(18);
    setSizeAdjustPolicy(QComboBox::AdjustToContents);
    if (QAbstractItemView *v = view()) {
        v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        v->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }
}

void CamelComboBox::showPopup()
{
    QComboBox::showPopup();
    QWidget *popup = view() ? view()->window() : nullptr;
    if (!popup)
        return;
    const QPoint topLeft = mapToGlobal(QPoint(0, 0));
    int x = topLeft.x();
    int y = topLeft.y() + height() + 1;
    // Keep the popup on screen vertically when there is room below.
    const QScreen *scr = screen();
    if (scr) {
        const QRect avail = scr->availableGeometry();
        if (y + popup->height() > avail.bottom() && topLeft.y() - popup->height() >= avail.top())
            y = topLeft.y() - popup->height() - 1;
    }
    // Width: at least the combo width, expand to fit the longest item.
    int w = qMax(width(), view()->sizeHint().width() + 16);
    popup->setFixedWidth(w);
    popup->move(x, y);
    if (view() && view()->model())
        view()->scrollTo(view()->model()->index(currentIndex(), 0), QAbstractItemView::PositionAtTop);
}

// ---- CamelSyntaxHighlighter --------------------------------------------

namespace {
QTextCharFormat makeFormat(const QColor &color, bool bold = false, bool italic = false)
{
    QTextCharFormat f;
    f.setForeground(color);
    if (bold)
        f.setFontWeight(QFont::Bold);
    if (italic)
        f.setFontItalic(true);
    return f;
}

bool isOperatorChar(QChar c)
{
    static const QString ops = QStringLiteral("+-*/%=<>!&|^~?:");
    return ops.contains(c);
}

bool isPunctChar(QChar c)
{
    static const QString punct = QStringLiteral("(){}[];,.@\\");
    return punct.contains(c);
}

void addWords(QSet<QString> &set, const QStringList &words, bool upper = false)
{
    for (const QString &w : words)
        set.insert(upper ? w.toUpper() : w);
}

bool startsAt(const QString &s, int pos, const QString &prefix)
{
    return pos >= 0 && pos + prefix.size() <= s.size()
           && s.mid(pos, prefix.size()) == prefix;
}
} // namespace

CamelSyntaxHighlighter::CamelSyntaxHighlighter(QTextDocument *doc, const QString &language)
    : QSyntaxHighlighter(doc)
{
    configure(language);
}

void CamelSyntaxHighlighter::configure(const QString &language)
{
    // Restrained grayscale/dark palette: muted colours, no neon.
    m_kwFmt = makeFormat(QColor(QStringLiteral("#8FAADC")), true);   // blue-violet
    m_strFmt = makeFormat(QColor(QStringLiteral("#8FBF9A")));        // sage green
    m_escFmt = makeFormat(QColor(QStringLiteral("#C9A7C7")));        // muted mauve
    m_cmtFmt = makeFormat(QColor(QStringLiteral("#6E7480")), false, true); // dim italic gray
    m_numFmt = makeFormat(QColor(QStringLiteral("#D8B26E")));        // muted amber
    m_typeFmt = makeFormat(QColor(QStringLiteral("#C7B8E8")));       // soft lavender
    m_funcFmt = makeFormat(QColor(QStringLiteral("#E6D8B8")));       // warm off-white
    m_opFmt = makeFormat(QColor(QStringLiteral("#8A919C")));         // mid gray
    m_preFmt = makeFormat(QColor(QStringLiteral("#C9A7C7")));        // muted mauve
    m_decFmt = makeFormat(QColor(QStringLiteral("#D6A77A")));        // muted peach
    m_headFmt = makeFormat(QColor(QStringLiteral("#D8D2E8")), true); // soft lavender bold
    m_linkFmt = makeFormat(QColor(QStringLiteral("#8FAADC")));
    m_linkFmt.setFontUnderline(true);
    m_keyFmt = makeFormat(QColor(QStringLiteral("#C7B8E8")));        // keys
    m_varFmt = makeFormat(QColor(QStringLiteral("#C7B8E8")));        // variables
    m_diffAddFmt = makeFormat(QColor(QStringLiteral("#8FBF9A")));
    m_diffDelFmt = makeFormat(QColor(QStringLiteral("#D97B7B")));
    m_diffHunkFmt = makeFormat(QColor(QStringLiteral("#8FAADC")));
    m_diffMetaFmt = makeFormat(QColor(QStringLiteral("#8C8C8C")), true);

    m_lang = Lang::CLike;
    m_lineComment = QStringLiteral("//");
    m_blockStart = QStringLiteral("/*");
    m_blockEnd = QStringLiteral("*/");

    const QString l = language.toLower().trimmed();
    if (l == QStringLiteral("plain text") || l == QStringLiteral("text")
        || l == QStringLiteral("txt")) {
        m_lang = Lang::Plain;
        return;
    }
    if (l == QStringLiteral("markdown") || l == QStringLiteral("md")) {
        m_lang = Lang::Markdown;
        return;
    }
    if (l == QStringLiteral("diff") || l == QStringLiteral("patch")) {
        m_lang = Lang::Diff;
        return;
    }
    if (l == QStringLiteral("html") || l == QStringLiteral("htm")) {
        m_lang = Lang::HTML;
        m_html = true;
        m_lineComment.clear();
        m_blockStart = QStringLiteral("<!--");
        m_blockEnd = QStringLiteral("-->");
    } else if (l == QStringLiteral("xml")) {
        m_lang = Lang::XML;
        m_html = true;
        m_lineComment.clear();
        m_blockStart = QStringLiteral("<!--");
        m_blockEnd = QStringLiteral("-->");
    } else if (l == QStringLiteral("css")) {
        m_lang = Lang::CSS;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("json")) {
        m_lang = Lang::JSON;
        m_lineComment.clear();
        m_blockStart.clear();
        m_blockEnd.clear();
    } else if (l == QStringLiteral("python") || l == QStringLiteral("py")) {
        m_lang = Lang::Python;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
        m_tripleDouble = true;
        m_tripleSingle = true;
    } else if (l == QStringLiteral("bash") || l == QStringLiteral("sh")
               || l == QStringLiteral("shell") || l == QStringLiteral("zsh")) {
        m_lang = Lang::Shell;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
        m_hashNeedsSpace = true;
    } else if (l == QStringLiteral("ruby") || l == QStringLiteral("rb")) {
        m_lang = Lang::Ruby;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
    } else if (l == QStringLiteral("yaml") || l == QStringLiteral("yml")) {
        m_lang = Lang::YAML;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
        m_hashNeedsSpace = true;
    } else if (l == QStringLiteral("toml")) {
        m_lang = Lang::TOML;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
    } else if (l == QStringLiteral("ini") || l == QStringLiteral("cfg")) {
        m_lang = Lang::INI;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
    } else if (l == QStringLiteral("sql")) {
        m_lang = Lang::SQL;
        m_lineComment = QStringLiteral("--");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
        m_caseInsensitive = true;
    } else if (l == QStringLiteral("lua")) {
        m_lang = Lang::Lua;
        m_lineComment = QStringLiteral("--");
        m_blockStart = QStringLiteral("--[[");
        m_blockEnd = QStringLiteral("]]");
    } else if (l == QStringLiteral("go")) {
        m_lang = Lang::Go;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
        m_backtick = true;
    } else if (l == QStringLiteral("rust") || l == QStringLiteral("rs")) {
        m_lang = Lang::Rust;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("javascript") || l == QStringLiteral("js")
               || l == QStringLiteral("jsx")) {
        m_lang = Lang::JavaScript;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
        m_backtick = true;
    } else if (l == QStringLiteral("typescript") || l == QStringLiteral("ts")
               || l == QStringLiteral("tsx")) {
        m_lang = Lang::TypeScript;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
        m_backtick = true;
    } else if (l == QStringLiteral("java")) {
        m_lang = Lang::Java;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("c#") || l == QStringLiteral("cs")) {
        m_lang = Lang::CSharp;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("kotlin") || l == QStringLiteral("kt")) {
        m_lang = Lang::Kotlin;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("swift")) {
        m_lang = Lang::Swift;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("php")) {
        m_lang = Lang::PHP;
        m_lineComment = QStringLiteral("//");
        m_blockStart = QStringLiteral("/*");
        m_blockEnd = QStringLiteral("*/");
    } else if (l == QStringLiteral("makefile") || l == QStringLiteral("make")
               || l == QStringLiteral("mk")) {
        m_lang = Lang::Makefile;
        m_lineComment = QStringLiteral("#");
        m_blockStart.clear();
        m_blockEnd.clear();
    }

    const bool upper = m_caseInsensitive;

    // ---- Constants (amber) ---------------------------------------------
    addWords(m_constants,
             {QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("null"),
              QStringLiteral("nullptr"), QStringLiteral("nil"), QStringLiteral("none"),
              QStringLiteral("undefined"), QStringLiteral("nan"), QStringLiteral("infinity"),
              QStringLiteral("iota"), QStringLiteral("True"), QStringLiteral("False"),
              QStringLiteral("None"), QStringLiteral("yes"), QStringLiteral("no"),
              QStringLiteral("on"), QStringLiteral("off")},
             upper);
    if (m_lang == Lang::SQL)
        addWords(m_constants, {QStringLiteral("NULL"), QStringLiteral("TRUE"),
                               QStringLiteral("FALSE")}, true);

    // ---- Types (lavender) ----------------------------------------------
    addWords(m_types,
             {QStringLiteral("int"), QStringLiteral("integer"), QStringLiteral("float"),
              QStringLiteral("double"), QStringLiteral("char"), QStringLiteral("void"),
              QStringLiteral("bool"), QStringLiteral("boolean"), QStringLiteral("byte"),
              QStringLiteral("short"), QStringLiteral("long"), QStringLiteral("unsigned"),
              QStringLiteral("signed"), QStringLiteral("string"), QStringLiteral("str"),
              QStringLiteral("bytes"), QStringLiteral("size_t"), QStringLiteral("uint8_t"),
              QStringLiteral("uint16_t"), QStringLiteral("uint32_t"), QStringLiteral("uint64_t"),
              QStringLiteral("int8_t"), QStringLiteral("int16_t"), QStringLiteral("int32_t"),
              QStringLiteral("int64_t"), QStringLiteral("usize"), QStringLiteral("isize"),
              QStringLiteral("i8"), QStringLiteral("i16"), QStringLiteral("i32"),
              QStringLiteral("i64"), QStringLiteral("i128"), QStringLiteral("u8"),
              QStringLiteral("u16"), QStringLiteral("u32"), QStringLiteral("u64"),
              QStringLiteral("u128"), QStringLiteral("f32"), QStringLiteral("f64"),
              QStringLiteral("rune"), QStringLiteral("error"), QStringLiteral("any"),
              QStringLiteral("never"), QStringLiteral("unknown"), QStringLiteral("symbol"),
              QStringLiteral("bigint"), QStringLiteral("number"), QStringLiteral("object"),
              QStringLiteral("list"), QStringLiteral("dict"), QStringLiteral("tuple"),
              QStringLiteral("set"), QStringLiteral("complex"), QStringLiteral("varchar"),
              QStringLiteral("text"), QStringLiteral("decimal"), QStringLiteral("numeric"),
              QStringLiteral("smallint"), QStringLiteral("date"),
              QStringLiteral("timestamp"), QStringLiteral("mixed"), QStringLiteral("array"),
              QStringLiteral("Int"), QStringLiteral("Long"),
              QStringLiteral("Double"), QStringLiteral("Float"), QStringLiteral("Boolean"),
              QStringLiteral("Char"), QStringLiteral("String"), QStringLiteral("Unit"),
              QStringLiteral("Any"), QStringLiteral("Void")},
             upper);

    // ---- Keywords (blue-violet, bold) ----------------------------------
    const QStringList clike = {
        QStringLiteral("auto"), QStringLiteral("break"), QStringLiteral("case"),
        QStringLiteral("catch"), QStringLiteral("class"), QStringLiteral("const"),
        QStringLiteral("constexpr"), QStringLiteral("continue"), QStringLiteral("default"),
        QStringLiteral("delete"), QStringLiteral("do"), QStringLiteral("else"),
        QStringLiteral("enum"), QStringLiteral("explicit"), QStringLiteral("export"),
        QStringLiteral("extern"), QStringLiteral("final"), QStringLiteral("finally"),
        QStringLiteral("for"), QStringLiteral("friend"), QStringLiteral("goto"),
        QStringLiteral("if"), QStringLiteral("import"), QStringLiteral("inline"),
        QStringLiteral("interface"), QStringLiteral("mutable"), QStringLiteral("namespace"),
        QStringLiteral("new"), QStringLiteral("noexcept"), QStringLiteral("operator"),
        QStringLiteral("override"), QStringLiteral("private"), QStringLiteral("protected"),
        QStringLiteral("public"), QStringLiteral("register"), QStringLiteral("return"),
        QStringLiteral("sizeof"), QStringLiteral("static"), QStringLiteral("struct"),
        QStringLiteral("switch"), QStringLiteral("template"), QStringLiteral("this"),
        QStringLiteral("throw"), QStringLiteral("throws"), QStringLiteral("try"),
        QStringLiteral("typedef"), QStringLiteral("typename"), QStringLiteral("union"),
        QStringLiteral("using"), QStringLiteral("virtual"), QStringLiteral("volatile"),
        QStringLiteral("while"), QStringLiteral("and"), QStringLiteral("or"),
        QStringLiteral("not"), QStringLiteral("xor"), QStringLiteral("extends"),
        QStringLiteral("implements"), QStringLiteral("abstract"), QStringLiteral("assert"),
        QStringLiteral("package"), QStringLiteral("super"), QStringLiteral("instanceof"),
        QStringLiteral("synchronized"), QStringLiteral("transient"), QStringLiteral("native"),
        QStringLiteral("strictfp"), QStringLiteral("sealed"), QStringLiteral("partial"),
        QStringLiteral("readonly"), QStringLiteral("delegate"), QStringLiteral("event"),
        QStringLiteral("record"), QStringLiteral("when"), QStringLiteral("fun"),
        QStringLiteral("val"), QStringLiteral("var"), QStringLiteral("companion"),
        QStringLiteral("data"), QStringLiteral("open"), QStringLiteral("lateinit"),
        QStringLiteral("init"), QStringLiteral("func"), QStringLiteral("let"),
        QStringLiteral("guard"), QStringLiteral("defer"), QStringLiteral("protocol"),
        QStringLiteral("extension"), QStringLiteral("self"), QStringLiteral("Self"),
        QStringLiteral("repeat"), QStringLiteral("rethrows"), QStringLiteral("async"),
        QStringLiteral("await"), QStringLiteral("yield"), QStringLiteral("some"),
        QStringLiteral("where"), QStringLiteral("in"), QStringLiteral("match"),
        QStringLiteral("loop"), QStringLiteral("impl"), QStringLiteral("trait"),
        QStringLiteral("pub"), QStringLiteral("crate"), QStringLiteral("mod"),
        QStringLiteral("unsafe"), QStringLiteral("use"), QStringLiteral("move"),
        QStringLiteral("ref"), QStringLiteral("mut"), QStringLiteral("as"),
        QStringLiteral("is"), QStringLiteral("of"), QStringLiteral("from"),
        QStringLiteral("echo"), QStringLiteral("print"), QStringLiteral("require"),
        QStringLiteral("include"), QStringLiteral("foreach"), QStringLiteral("elseif"),
        QStringLiteral("endif"), QStringLiteral("clone"), QStringLiteral("fn")
    };
    const QStringList js = {
        QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("break"),
        QStringLiteral("case"), QStringLiteral("catch"), QStringLiteral("class"),
        QStringLiteral("const"), QStringLiteral("continue"), QStringLiteral("debugger"),
        QStringLiteral("default"), QStringLiteral("delete"), QStringLiteral("do"),
        QStringLiteral("else"), QStringLiteral("export"), QStringLiteral("extends"),
        QStringLiteral("finally"), QStringLiteral("for"), QStringLiteral("function"),
        QStringLiteral("if"), QStringLiteral("import"), QStringLiteral("in"),
        QStringLiteral("instanceof"), QStringLiteral("let"), QStringLiteral("new"),
        QStringLiteral("of"), QStringLiteral("return"), QStringLiteral("super"),
        QStringLiteral("switch"), QStringLiteral("this"), QStringLiteral("throw"),
        QStringLiteral("try"), QStringLiteral("typeof"), QStringLiteral("var"),
        QStringLiteral("void"), QStringLiteral("while"), QStringLiteral("with"),
        QStringLiteral("yield"), QStringLiteral("interface"), QStringLiteral("type"),
        QStringLiteral("enum"), QStringLiteral("implements"), QStringLiteral("declare"),
        QStringLiteral("public"), QStringLiteral("private"), QStringLiteral("protected"),
        QStringLiteral("readonly"), QStringLiteral("static"), QStringLiteral("abstract"),
        QStringLiteral("namespace"), QStringLiteral("keyof"), QStringLiteral("infer"),
        QStringLiteral("satisfies"), QStringLiteral("as"), QStringLiteral("from"),
        QStringLiteral("get"), QStringLiteral("set")
    };
    const QStringList python = {
        QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("break"),
        QStringLiteral("class"), QStringLiteral("continue"), QStringLiteral("def"),
        QStringLiteral("del"), QStringLiteral("elif"), QStringLiteral("else"),
        QStringLiteral("except"), QStringLiteral("finally"), QStringLiteral("for"),
        QStringLiteral("from"), QStringLiteral("global"), QStringLiteral("if"),
        QStringLiteral("import"), QStringLiteral("in"), QStringLiteral("is"),
        QStringLiteral("lambda"), QStringLiteral("nonlocal"), QStringLiteral("not"),
        QStringLiteral("or"), QStringLiteral("and"), QStringLiteral("pass"),
        QStringLiteral("raise"), QStringLiteral("return"), QStringLiteral("try"),
        QStringLiteral("while"), QStringLiteral("with"), QStringLiteral("yield"),
        QStringLiteral("as"), QStringLiteral("assert"), QStringLiteral("match"),
        QStringLiteral("case")
    };
    const QStringList go = {
        QStringLiteral("break"), QStringLiteral("case"), QStringLiteral("chan"),
        QStringLiteral("const"), QStringLiteral("continue"), QStringLiteral("default"),
        QStringLiteral("defer"), QStringLiteral("else"), QStringLiteral("fallthrough"),
        QStringLiteral("for"), QStringLiteral("func"), QStringLiteral("go"),
        QStringLiteral("goto"), QStringLiteral("if"), QStringLiteral("import"),
        QStringLiteral("interface"), QStringLiteral("map"), QStringLiteral("package"),
        QStringLiteral("range"), QStringLiteral("return"), QStringLiteral("select"),
        QStringLiteral("struct"), QStringLiteral("switch"), QStringLiteral("type"),
        QStringLiteral("var")
    };
    const QStringList rust = {
        QStringLiteral("as"), QStringLiteral("async"), QStringLiteral("await"),
        QStringLiteral("break"), QStringLiteral("const"), QStringLiteral("continue"),
        QStringLiteral("crate"), QStringLiteral("dyn"), QStringLiteral("else"),
        QStringLiteral("enum"), QStringLiteral("extern"), QStringLiteral("fn"),
        QStringLiteral("for"), QStringLiteral("if"), QStringLiteral("impl"),
        QStringLiteral("in"), QStringLiteral("let"), QStringLiteral("loop"),
        QStringLiteral("match"), QStringLiteral("mod"), QStringLiteral("move"),
        QStringLiteral("mut"), QStringLiteral("pub"), QStringLiteral("ref"),
        QStringLiteral("return"), QStringLiteral("self"), QStringLiteral("Self"),
        QStringLiteral("static"), QStringLiteral("struct"), QStringLiteral("super"),
        QStringLiteral("trait"), QStringLiteral("type"), QStringLiteral("unsafe"),
        QStringLiteral("use"), QStringLiteral("where"), QStringLiteral("while")
    };
    const QStringList sql = {
        QStringLiteral("select"), QStringLiteral("from"), QStringLiteral("where"),
        QStringLiteral("insert"), QStringLiteral("into"), QStringLiteral("values"),
        QStringLiteral("update"), QStringLiteral("set"), QStringLiteral("delete"),
        QStringLiteral("create"), QStringLiteral("table"), QStringLiteral("drop"),
        QStringLiteral("alter"), QStringLiteral("join"), QStringLiteral("inner"),
        QStringLiteral("left"), QStringLiteral("right"), QStringLiteral("outer"),
        QStringLiteral("full"), QStringLiteral("cross"), QStringLiteral("on"),
        QStringLiteral("group"), QStringLiteral("by"), QStringLiteral("order"),
        QStringLiteral("having"), QStringLiteral("limit"), QStringLiteral("offset"),
        QStringLiteral("and"), QStringLiteral("or"), QStringLiteral("not"),
        QStringLiteral("primary"), QStringLiteral("key"), QStringLiteral("foreign"),
        QStringLiteral("references"), QStringLiteral("index"), QStringLiteral("distinct"),
        QStringLiteral("as"), QStringLiteral("case"), QStringLiteral("when"),
        QStringLiteral("then"), QStringLiteral("else"), QStringLiteral("end"),
        QStringLiteral("union"), QStringLiteral("all"), QStringLiteral("asc"),
        QStringLiteral("desc"), QStringLiteral("exists"), QStringLiteral("between"),
        QStringLiteral("like"), QStringLiteral("in"), QStringLiteral("is"),
        QStringLiteral("begin"), QStringLiteral("commit"), QStringLiteral("rollback"),
        QStringLiteral("transaction"), QStringLiteral("view"), QStringLiteral("trigger"),
        QStringLiteral("procedure"), QStringLiteral("function"), QStringLiteral("replace"),
        QStringLiteral("if"), QStringLiteral("returning"), QStringLiteral("conflict"),
        QStringLiteral("do"), QStringLiteral("nothing"), QStringLiteral("default"),
        QStringLiteral("constraint"), QStringLiteral("unique"), QStringLiteral("check"),
        QStringLiteral("auto_increment"), QStringLiteral("with")
    };
    const QStringList bash = {
        QStringLiteral("if"), QStringLiteral("then"), QStringLiteral("else"),
        QStringLiteral("elif"), QStringLiteral("fi"), QStringLiteral("for"),
        QStringLiteral("do"), QStringLiteral("done"), QStringLiteral("while"),
        QStringLiteral("until"), QStringLiteral("case"), QStringLiteral("esac"),
        QStringLiteral("function"), QStringLiteral("return"), QStringLiteral("exit"),
        QStringLiteral("export"), QStringLiteral("local"), QStringLiteral("readonly"),
        QStringLiteral("source"), QStringLiteral("alias"), QStringLiteral("echo"),
        QStringLiteral("cd"), QStringLiteral("ls"), QStringLiteral("in"),
        QStringLiteral("select"), QStringLiteral("time"), QStringLiteral("break"),
        QStringLiteral("continue"), QStringLiteral("shift"), QStringLiteral("unset"),
        QStringLiteral("set"), QStringLiteral("test")
    };
    const QStringList ruby = {
        QStringLiteral("BEGIN"), QStringLiteral("END"), QStringLiteral("alias"),
        QStringLiteral("and"), QStringLiteral("begin"), QStringLiteral("break"),
        QStringLiteral("case"), QStringLiteral("class"), QStringLiteral("def"),
        QStringLiteral("defined?"), QStringLiteral("do"), QStringLiteral("else"),
        QStringLiteral("elsif"), QStringLiteral("end"), QStringLiteral("ensure"),
        QStringLiteral("for"), QStringLiteral("if"), QStringLiteral("in"),
        QStringLiteral("module"), QStringLiteral("next"), QStringLiteral("not"),
        QStringLiteral("or"), QStringLiteral("redo"), QStringLiteral("rescue"),
        QStringLiteral("retry"), QStringLiteral("return"), QStringLiteral("self"),
        QStringLiteral("super"), QStringLiteral("then"), QStringLiteral("undef"),
        QStringLiteral("unless"), QStringLiteral("until"), QStringLiteral("when"),
        QStringLiteral("while"), QStringLiteral("yield"), QStringLiteral("require"),
        QStringLiteral("include"), QStringLiteral("extend"), QStringLiteral("lambda"),
        QStringLiteral("proc"), QStringLiteral("raise"), QStringLiteral("puts")
    };
    const QStringList lua = {
        QStringLiteral("and"), QStringLiteral("break"), QStringLiteral("do"),
        QStringLiteral("else"), QStringLiteral("elseif"), QStringLiteral("end"),
        QStringLiteral("for"), QStringLiteral("function"), QStringLiteral("goto"),
        QStringLiteral("if"), QStringLiteral("in"), QStringLiteral("local"),
        QStringLiteral("not"), QStringLiteral("or"), QStringLiteral("repeat"),
        QStringLiteral("return"), QStringLiteral("then"), QStringLiteral("until"),
        QStringLiteral("while")
    };
    const QStringList make = {
        QStringLiteral("ifeq"), QStringLiteral("ifneq"), QStringLiteral("ifdef"),
        QStringLiteral("ifndef"), QStringLiteral("else"), QStringLiteral("endif"),
        QStringLiteral("include"), QStringLiteral("define"), QStringLiteral("endef"),
        QStringLiteral("export"), QStringLiteral("unexport"), QStringLiteral("override"),
        QStringLiteral("wildcard"), QStringLiteral("patsubst"), QStringLiteral("shell"),
        QStringLiteral("foreach"), QStringLiteral("call"), QStringLiteral("eval"),
        QStringLiteral("filter"), QStringLiteral("sort"), QStringLiteral("word"),
        QStringLiteral("dir"), QStringLiteral("notdir"), QStringLiteral("suffix"),
        QStringLiteral("basename"), QStringLiteral("subst"), QStringLiteral("strip"),
        QStringLiteral("error"), QStringLiteral("warning"), QStringLiteral("info")
    };

    switch (m_lang) {
    case Lang::Python:
        addWords(m_keywords, python);
        break;
    case Lang::Go:
        addWords(m_keywords, go);
        break;
    case Lang::Rust:
        addWords(m_keywords, rust);
        break;
    case Lang::JavaScript:
    case Lang::TypeScript:
        addWords(m_keywords, js);
        break;
    case Lang::SQL:
        addWords(m_keywords, sql, true);
        break;
    case Lang::Shell:
        addWords(m_keywords, bash);
        break;
    case Lang::Ruby:
        addWords(m_keywords, ruby);
        break;
    case Lang::Lua:
        addWords(m_keywords, lua);
        break;
    case Lang::Makefile:
        addWords(m_keywords, make);
        break;
    case Lang::JSON:
    case Lang::YAML:
    case Lang::TOML:
    case Lang::INI:
    case Lang::HTML:
    case Lang::XML:
    case Lang::CSS:
        break;
    default:
        addWords(m_keywords, clike);
        break;
    }
}

int CamelSyntaxHighlighter::findStringEnd(const QString &text, int from, const QString &delim,
                                          bool allowEscapes) const
{
    const int n = text.size();
    int i = from;
    while (i + delim.size() <= n) {
        if (allowEscapes && text.at(i) == QLatin1Char('\\')) {
            i += 2;
            continue;
        }
        if (delim == QStringLiteral("'") && m_lang == Lang::SQL && text.at(i) == QLatin1Char('\'')
            && i + 1 < n && text.at(i + 1) == QLatin1Char('\'')) {
            i += 2; // SQL doubled quote inside a string
            continue;
        }
        if (text.mid(i, delim.size()) == delim)
            return i;
        ++i;
    }
    return -1;
}

void CamelSyntaxHighlighter::markMask(QVector<quint8> &mask, int start, int len)
{
    for (int i = qMax(0, start); i < start + len && i < mask.size(); ++i)
        mask[i] = 1;
}

void CamelSyntaxHighlighter::formatStringSpan(const QString &text, int start, int len,
                                              QVector<quint8> &mask, bool keyStyle,
                                              bool allowEscapes)
{
    if (len <= 0)
        return;
    setFormat(start, len, keyStyle ? m_keyFmt : m_strFmt);
    markMask(mask, start, len);
    if (allowEscapes) {
        static const QRegularExpression escRe(
            QStringLiteral("\\\\(?:x[0-9A-Fa-f]{2}|u[0-9A-Fa-f]{4}|U[0-9A-Fa-f]{8}|[0-7]{1,3}|[nrtbfav0\\\\'\"?])"));
        const QString span = text.mid(start, len);
        auto it = escRe.globalMatch(span);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            setFormat(start + int(m.capturedStart()), int(m.capturedLength()), m_escFmt);
        }
    }
}

void CamelSyntaxHighlighter::formatDiff(const QString &text)
{
    if (text.startsWith(QStringLiteral("+++")) || text.startsWith(QStringLiteral("---"))
        || text.startsWith(QStringLiteral("diff ")) || text.startsWith(QStringLiteral("index "))
        || text.startsWith(QStringLiteral("new file")) || text.startsWith(QStringLiteral("deleted file"))
        || text.startsWith(QStringLiteral("rename ")) || text.startsWith(QStringLiteral("similarity"))) {
        setFormat(0, text.size(), m_diffMetaFmt);
    } else if (text.startsWith(QLatin1Char('+'))) {
        setFormat(0, text.size(), m_diffAddFmt);
    } else if (text.startsWith(QLatin1Char('-'))) {
        setFormat(0, text.size(), m_diffDelFmt);
    } else if (text.startsWith(QStringLiteral("@@"))) {
        setFormat(0, text.size(), m_diffHunkFmt);
    }
}

void CamelSyntaxHighlighter::formatMarkdown(const QString &text)
{
    static const QRegularExpression headingRe(QStringLiteral("^\\s{0,3}#{1,6}\\s+.*$"));
    static const QRegularExpression ruleRe(QStringLiteral("^\\s{0,3}(?:---+|\\*\\*\\*+|___+)\\s*$"));
    static const QRegularExpression fenceRe(QStringLiteral("^\\s*(?:```|~~~).*$"));
    static const QRegularExpression quoteRe(QStringLiteral("^\\s{0,3}>.*$"));
    static const QRegularExpression listRe(QStringLiteral("^(\\s*)([-*+]|\\d+[.)])(\\s+)"));
    static const QRegularExpression linkRe(
        QStringLiteral("(!?)\\[([^\\]]*)\\]\\(([^)]*)\\)"));
    static const QRegularExpression codeRe(QStringLiteral("`[^`]+`"));
    static const QRegularExpression boldRe(QStringLiteral("\\*\\*([^*]+)\\*\\*|__([^_]+)__"));
    static const QRegularExpression italicRe(QStringLiteral("(?<![*\\w])\\*([^*\\n]+)\\*(?!\\*)|(?<![_\\w])_([^_\\n]+)_(?![_\\w])"));

    if (fenceRe.match(text).hasMatch()) {
        setFormat(0, text.size(), m_strFmt);
        return;
    }
    if (headingRe.match(text).hasMatch()) {
        setFormat(0, text.size(), m_headFmt);
        return;
    }
    if (ruleRe.match(text).hasMatch()) {
        setFormat(0, text.size(), m_opFmt);
        return;
    }
    if (quoteRe.match(text).hasMatch()) {
        setFormat(0, text.size(), m_cmtFmt);
        return;
    }
    {
        const QRegularExpressionMatch m = listRe.match(text);
        if (m.hasMatch())
            setFormat(int(m.capturedStart(2)), int(m.capturedLength(2)), m_numFmt);
    }
    {   // links: text in warm off-white, target in muted blue
        auto it = linkRe.globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            setFormat(int(m.capturedStart(2)), int(m.capturedLength(2)), m_funcFmt);
            setFormat(int(m.capturedStart(3)), int(m.capturedLength(3)), m_linkFmt);
        }
    }
    {
        auto it = codeRe.globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            setFormat(int(m.capturedStart()), int(m.capturedLength()), m_strFmt);
        }
    }
    {
        auto it = boldRe.globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            setFormat(int(m.capturedStart()), int(m.capturedLength()), m_headFmt);
        }
    }
    {
        auto it = italicRe.globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            setFormat(int(m.capturedStart()), int(m.capturedLength()), m_cmtFmt);
        }
    }
}

void CamelSyntaxHighlighter::highlightBlock(const QString &text)
{
    if (m_lang == Lang::Plain)
        return;
    if (m_lang == Lang::Markdown) {
        formatMarkdown(text);
        return;
    }
    if (m_lang == Lang::Diff) {
        formatDiff(text);
        return;
    }

    const int n = text.size();
    QVector<quint8> mask(n, 0);
    int state = previousBlockState();
    if (state < 0)
        state = 0;
    int i = 0;
    while (i < n) {
        if (state == 1) { // inside a block comment
            const int end = m_blockEnd.isEmpty() ? -1 : text.indexOf(m_blockEnd, i);
            if (end < 0) {
                setFormat(i, n - i, m_cmtFmt);
                markMask(mask, i, n - i);
                i = n;
                break;
            }
            const int len = end - i + int(m_blockEnd.size());
            setFormat(i, len, m_cmtFmt);
            markMask(mask, i, len);
            i += len;
            state = 0;
            continue;
        }
        if (state == 2 || state == 3 || state == 4) { // inside a multi-line string
            const QString delim = state == 2 ? QStringLiteral("\"\"\"")
                                : state == 3 ? QStringLiteral("'''")
                                             : QStringLiteral("`");
            const bool escapes = state != 4 && m_lang != Lang::Go;
            const int end = findStringEnd(text, i, delim, escapes);
            if (end < 0) {
                formatStringSpan(text, i, n - i, mask, false, escapes);
                i = n;
                break; // keep the same state for the next line
            }
            const int len = end - i + int(delim.size());
            formatStringSpan(text, i, len, mask, false, escapes);
            i += len;
            state = 0;
            continue;
        }

        // Block comment start.
        if (!m_blockStart.isEmpty() && startsAt(text, i, m_blockStart)) {
            const int end = text.indexOf(m_blockEnd, i + int(m_blockStart.size()));
            if (end < 0) {
                setFormat(i, n - i, m_cmtFmt);
                markMask(mask, i, n - i);
                i = n;
                state = 1;
                break;
            }
            const int len = end - i + int(m_blockEnd.size());
            setFormat(i, len, m_cmtFmt);
            markMask(mask, i, len);
            i += len;
            continue;
        }

        // Line comment start.
        if (!m_lineComment.isEmpty() && startsAt(text, i, m_lineComment)) {
            bool allowed = true;
            if (m_hashNeedsSpace && i > 0 && !text.at(i - 1).isSpace())
                allowed = false;
            if (allowed) {
                setFormat(i, n - i, m_cmtFmt);
                markMask(mask, i, n - i);
                i = n;
                break;
            }
        }

        // Python triple-quoted strings.
        if (m_tripleDouble && startsAt(text, i, QStringLiteral("\"\"\""))) {
            const int end = findStringEnd(text, i + 3, QStringLiteral("\"\"\""), true);
            if (end < 0) {
                formatStringSpan(text, i, n - i, mask);
                i = n;
                state = 2;
                break;
            }
            const int len = end - i + 3;
            formatStringSpan(text, i, len, mask);
            i += len;
            continue;
        }
        if (m_tripleSingle && startsAt(text, i, QStringLiteral("'''"))) {
            const int end = findStringEnd(text, i + 3, QStringLiteral("'''"), true);
            if (end < 0) {
                formatStringSpan(text, i, n - i, mask);
                i = n;
                state = 3;
                break;
            }
            const int len = end - i + 3;
            formatStringSpan(text, i, len, mask);
            i += len;
            continue;
        }

        const QChar c = text.at(i);
        if (m_backtick && c == QLatin1Char('`')) {
            const bool escapes = m_lang != Lang::Go;
            const int end = findStringEnd(text, i + 1, QStringLiteral("`"), escapes);
            if (end < 0) {
                formatStringSpan(text, i, n - i, mask, false, escapes);
                i = n;
                state = 4;
                break;
            }
            const int len = end - i + 1;
            formatStringSpan(text, i, len, mask, false, escapes);
            i += len;
            continue;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            // Single/double quoted string on one line (backslash escapes).
            const QString delim(c);
            const int end = findStringEnd(text, i + 1, delim, true);
            if (end < 0) {
                formatStringSpan(text, i, n - i, mask);
                i = n;
                break;
            }
            const int len = end - i + 1;
            bool keyStyle = false;
            if (m_lang == Lang::JSON && c == QLatin1Char('"')) {
                int j = end + 1;
                while (j < n && text.at(j).isSpace())
                    ++j;
                keyStyle = (j < n && text.at(j) == QLatin1Char(':'));
            }
            formatStringSpan(text, i, len, mask, keyStyle);
            i += len;
            continue;
        }
        ++i;
    }
    setCurrentBlockState(state);

    // Highlight code tokens only outside comments/strings.
    formatCode(text, mask);
}

void CamelSyntaxHighlighter::formatCode(const QString &text, const QVector<quint8> &mask)
{
    const int n = text.size();
    int i = 0;
    while (i < n) {
        while (i < n && mask[i])
            ++i;
        const int start = i;
        while (i < n && !mask[i])
            ++i;
        if (i > start)
            formatCodeSegment(text, start, i - start, mask);
    }
}

void CamelSyntaxHighlighter::formatCodeSegment(const QString &text, int start, int len,
                                               const QVector<quint8> &mask)
{
    Q_UNUSED(mask);
    if (len <= 0)
        return;
    const QString seg = text.mid(start, len);
    const int n = seg.size();
    QVector<quint8> used(n, 0);

    auto markUsed = [&](int s, int l) {
        for (int k = qMax(0, s); k < s + l && k < n; ++k)
            used[k] = 1;
    };
    auto applyRegex = [&](const QRegularExpression &re, const QTextCharFormat &fmt, int group = 0) {
        auto it = re.globalMatch(seg);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const int s = int(m.capturedStart(group));
            const int l = int(m.capturedLength(group));
            if (s < 0 || l <= 0)
                continue;
            bool overlap = false;
            for (int k = s; k < s + l && k < n; ++k) {
                if (used[k]) {
                    overlap = true;
                    break;
                }
            }
            if (overlap)
                continue;
            setFormat(start + s, l, fmt);
            markUsed(s, l);
        }
    };

    // HTML / XML: tags, attribute names, entities, punctuation.
    if (m_html) {
        applyRegex(QRegularExpression(QStringLiteral("</?([A-Za-z][\\w:.-]*)")), m_typeFmt, 1);
        applyRegex(QRegularExpression(QStringLiteral("<!DOCTYPE|[A-Za-z_:][\\w:.-]*(?=\\s*=)")),
                   m_funcFmt);
        applyRegex(QRegularExpression(QStringLiteral("&[A-Za-z#0-9]+;")), m_numFmt);
        applyRegex(QRegularExpression(QStringLiteral("[<>/=]")), m_opFmt);
        return;
    }

    const bool cStyle = m_lang == Lang::CLike || m_lang == Lang::CSharp;

    // Preprocessor / directives.
    if (cStyle && start == 0 && !seg.trimmed().isEmpty()
        && seg.trimmed().startsWith(QLatin1Char('#'))) {
        static const QRegularExpression preRe(QStringLiteral("^\\s*#\\s*[A-Za-z_]+"));
        auto it = preRe.globalMatch(seg);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            setFormat(start + int(m.capturedStart()), int(m.capturedLength()), m_preFmt);
            markUsed(int(m.capturedStart()), int(m.capturedLength()));
        }
        applyRegex(QRegularExpression(QStringLiteral("<[^>]+>")), m_strFmt);
    }
    if (m_lang == Lang::Rust) {
        applyRegex(QRegularExpression(QStringLiteral("#!?\\[[^\\]]*\\]")), m_decFmt);
    }
    // Attributes / decorators.
    if (m_lang == Lang::Python || m_lang == Lang::JavaScript || m_lang == Lang::TypeScript
        || m_lang == Lang::Java || m_lang == Lang::Kotlin || m_lang == Lang::Swift
        || m_lang == Lang::CSharp) {
        applyRegex(QRegularExpression(QStringLiteral("@[A-Za-z_]\\w*(?:\\.[A-Za-z_]\\w*)*")),
                   m_decFmt);
    }
    if (m_lang == Lang::CSharp) {
        applyRegex(QRegularExpression(QStringLiteral("\\[[A-Z][A-Za-z0-9_]*(?:,?\\s*\\([^)]*\\))?\\]")),
                   m_decFmt);
    }

    // Language-specific keys / selectors / variables.
    if (m_lang == Lang::CSS) {
        applyRegex(QRegularExpression(QStringLiteral("@[a-zA-Z-]+")), m_decFmt);
        applyRegex(QRegularExpression(QStringLiteral("^\\s*([*#.]?[A-Za-z][\\w-]*)")), m_typeFmt, 1);
        applyRegex(QRegularExpression(QStringLiteral("^\\s*([A-Za-z-]+)(?=\\s*:)")), m_funcFmt, 1);
        applyRegex(QRegularExpression(QStringLiteral("#[0-9A-Fa-f]{3,8}\\b")), m_numFmt);
    } else if (m_lang == Lang::YAML || m_lang == Lang::TOML || m_lang == Lang::INI) {
        if (m_lang == Lang::INI || m_lang == Lang::TOML)
            applyRegex(QRegularExpression(QStringLiteral("^\\s*(\\[[^\\]]+\\])")), m_typeFmt, 1);
        applyRegex(QRegularExpression(QStringLiteral("^\\s*([A-Za-z0-9_.-]+)\\s*(?=[:=])")),
                   m_keyFmt, 1);
    } else if (m_lang == Lang::Makefile) {
        applyRegex(QRegularExpression(QStringLiteral("^([A-Za-z0-9_.-]+)(?=\\s*:(?!=))")),
                   m_funcFmt, 1);
        applyRegex(QRegularExpression(QStringLiteral("\\$\\([^)]*\\)|\\$[@<^?*]")), m_varFmt);
    }

    if (m_lang == Lang::Shell) {
        applyRegex(QRegularExpression(
                       QStringLiteral("\\$(?:\\{[^}]*\\}|[A-Za-z_][A-Za-z0-9_]*|[0-9?$#@*!-])")),
                   m_varFmt);
    }

    // Function / class declarations.
    applyRegex(QRegularExpression(QStringLiteral(
                   "\\b(?:class|struct|enum|trait|interface|type|record|protocol|extension|impl|namespace|module)\\s+([A-Za-z_][A-Za-z0-9_]*)")),
               m_typeFmt, 1);
    applyRegex(QRegularExpression(QStringLiteral(
                   "\\b(?:def|func|fn|function|sub|proc|method)\\s+([A-Za-z_][A-Za-z0-9_]*)")),
               m_funcFmt, 1);

    // Function calls: identifier followed by '('.
    {
        static const QRegularExpression callRe(QStringLiteral("\\b([A-Za-z_][A-Za-z0-9_]*)\\s*(?=\\()"));
        auto it = callRe.globalMatch(seg);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const int s = int(m.capturedStart(1));
            const int l = int(m.capturedLength(1));
            if (s < 0 || l <= 0 || used[s])
                continue;
            const QString word = m.captured(1);
            const QString norm = m_caseInsensitive ? word.toUpper() : word;
            if (m_keywords.contains(norm) || m_types.contains(norm) || m_constants.contains(norm))
                continue;
            setFormat(start + s, l, m_funcFmt);
            markUsed(s, l);
        }
    }

    // Main token scan.
    int i = 0;
    while (i < n) {
        if (used[i]) {
            ++i;
            continue;
        }
        const QChar c = seg.at(i);
        if (c.isLetter() || c == QLatin1Char('_')) {
            int j = i + 1;
            while (j < n && (seg.at(j).isLetterOrNumber() || seg.at(j) == QLatin1Char('_')))
                ++j;
            const QString word = seg.mid(i, j - i);
            const QString norm = m_caseInsensitive ? word.toUpper() : word;
            if (m_constants.contains(norm)) {
                setFormat(start + i, j - i, m_numFmt);
            } else if (m_types.contains(norm)) {
                setFormat(start + i, j - i, m_typeFmt);
            } else if (m_keywords.contains(norm)) {
                setFormat(start + i, j - i, m_kwFmt);
            } else {
                bool hasUpper = false;
                bool hasLower = false;
                for (const QChar &wc : word) {
                    if (wc.isUpper())
                        hasUpper = true;
                    else if (wc.isLower())
                        hasLower = true;
                }
                // ALL_CAPS names are treated as constants.
                if (hasUpper && !hasLower && word.size() >= 2 && word.at(0).isLetter())
                    setFormat(start + i, j - i, m_numFmt);
                else if (word.at(0).isUpper() && m_lang != Lang::SQL
                         && m_lang != Lang::Shell && m_lang != Lang::Makefile
                         && m_lang != Lang::YAML && m_lang != Lang::INI
                         && m_lang != Lang::TOML)
                    setFormat(start + i, j - i, m_typeFmt);
            }
            i = j;
            continue;
        }
        if (c.isDigit()) {
            static const QRegularExpression numRe(QStringLiteral(
                "^(?:0[xX][0-9A-Fa-f_]+|0[bB][01_]+|\\d[\\d_]*(?:\\.\\d[\\d_]*)?(?:[eE][+-]?\\d+)?)[uUlLfFdD]*"));
            const QRegularExpressionMatch m = numRe.match(seg.mid(i));
            if (m.hasMatch() && m.capturedLength() > 0) {
                setFormat(start + i, int(m.capturedLength()), m_numFmt);
                i += int(m.capturedLength());
                continue;
            }
        }
        if (c == QLatin1Char('$') && m_lang == Lang::Shell) {
            static const QRegularExpression varRe(QStringLiteral(
                "^\\$(?:\\{[^}]*\\}|[A-Za-z_][A-Za-z0-9_]*|[0-9?$#@*!-])"));
            const QRegularExpressionMatch m = varRe.match(seg.mid(i));
            if (m.hasMatch()) {
                setFormat(start + i, int(m.capturedLength()), m_varFmt);
                i += int(m.capturedLength());
                continue;
            }
        }
        if (isOperatorChar(c)) {
            int j = i + 1;
            while (j < n && isOperatorChar(seg.at(j)))
                ++j;
            setFormat(start + i, j - i, m_opFmt);
            i = j;
            continue;
        }
        if (isPunctChar(c)) {
            setFormat(start + i, 1, m_opFmt);
            ++i;
            continue;
        }
        ++i;
    }
}
