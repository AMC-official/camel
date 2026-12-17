#include "mainwindow.h"
#include "alpacaeditor.h"
#include "modelexplorer.h"
#include "monitorpage.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QCursor>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QTemporaryFile>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QHelpEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QCursor>
#include <QMouseEvent>
#include <QPainter>
#include <QSvgRenderer>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSet>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSaveFile>
#include <QStringDecoder>
#include <QtConcurrent>
#include <QFutureWatcher>
#include <QDesktopServices>
#include <QUrl>
#include <QFileInfo>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QScrollBar>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QSettings>
#include <QShortcut>
#include <QSplitterHandle>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTime>
#include <QToolTip>
#include <QTextLayout>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <QVersionNumber>
#include <QWidget>
#include <algorithm>
#include <cmath>

static bool s_adjusting = false;
class ClampingSplitterHandle;

class ClampingSplitter : public QSplitter {
public:
    ClampingSplitter(Qt::Orientation o, QWidget *parent = nullptr) : QSplitter(o, parent) {}
    void setMainWindow(MainWindow *w) { m_window = w; }
    void moveSplitterPublic(int pos, int index) { moveSplitter(pos, index); }
    MainWindow *mainWindow() const { return m_window; }
    QSplitterHandle *createHandle() override;
protected:
    void resizeEvent(QResizeEvent *e) override {
        QSplitter::resizeEvent(e);
    }
private:
    MainWindow *m_window = nullptr;
};

class ClampingSplitterHandle : public QSplitterHandle {
public:
    ClampingSplitterHandle(Qt::Orientation o, QSplitter *parent) : QSplitterHandle(o, parent) {}

    // Snapshot of the vertical column: chat | composer | console.
    // Invariant: chat + hw + comp + hwLow + cons == H  (hwLow == 0 when console hidden).
    struct Column {
        bool valid = false;
        bool consVisible = false;
        int hw = 6;
        int hwLow = 0;
        int lowPad = 0;   // margins/padding of the lower splitter (outer height - inner height)
        int H = 0;        // usable (contents) height of the center splitter
        int chat = 0, comp = 0, cons = 0;
        int chatMin = 120, compMin = 40, consMin = 96;
    };

    static int composerMin(MainWindow *w) {
        int m = 40;
        if (w->m_composer)
            m = qMax(m, qMax(w->m_composer->minimumHeight(), w->m_composer->minimumSizeHint().height()));
        if (w->m_input)
            m = qMax(m, 2 * QFontMetrics(w->m_input->font()).lineSpacing() + 8);
        return m;
    }
    static int consoleMin(MainWindow *w) {
        int m = 96;
        if (w->m_consolePanel)
            m = qMax(m, qMax(w->m_consolePanel->minimumHeight(), w->m_consolePanel->minimumSizeHint().height()));
        return m;
    }
    static Column column(MainWindow *w) {
        Column c;
        if (!w || !w->m_centerSplitter || !w->m_lowerSplitter)
            return c;
        c.hw = w->m_centerSplitter->handleWidth();
        c.consVisible = w->m_consolePanel && !w->m_consolePanel->isHidden();
        c.hwLow = c.consVisible ? w->m_lowerSplitter->handleWidth() : 0;
        c.H = w->m_centerSplitter->contentsRect().height();
        c.lowPad = qMax(0, w->m_lowerSplitter->height() - w->m_lowerSplitter->contentsRect().height());
        const QList<int> cs = w->m_centerSplitter->sizes();
        const QList<int> ls = w->m_lowerSplitter->sizes();
        if (cs.size() != 2 || ls.size() != 2)
            return c;
        c.chat = cs[0];
        c.comp = ls[0];
        c.cons = c.consVisible ? ls[1] : 0;
        // Measure the REAL handle thickness from what Qt laid out. A theme/stylesheet can make
        // handles thicker than setHandleWidth(), which silently eats space and squeezes panels.
        const int measuredHw = c.H - cs[0] - cs[1];
        if (measuredHw >= 0 && measuredHw <= 64)
            c.hw = measuredHw;
        if (c.consVisible) {
            const int measuredLow = w->m_lowerSplitter->contentsRect().height() - ls[0] - ls[1];
            if (measuredLow >= 0 && measuredLow <= 64)
                c.hwLow = measuredLow;
        }
        c.compMin = composerMin(w);
        c.consMin = consoleMin(w);
        if (w->m_chatArea)
            c.chatMin = qMax(120, qMax(w->m_chatArea->minimumHeight(), w->m_chatArea->minimumSizeHint().height()));
        c.valid = true;
        return c;
    }
    // The ONLY place that sets sizes on both splitters. One guarded block, exact values.
    static void applyColumn(MainWindow *w, int chat, int comp, int cons) {
        const Column c = column(w);
        const bool vis = c.consVisible;
        const int hwLow = c.hwLow;
        const int lowPad = c.lowPad;
        const bool prev = s_adjusting;
        s_adjusting = true;
        w->m_centerSplitter->setSizes({chat, comp + hwLow + (vis ? cons : 0) + lowPad});
        w->m_lowerSplitter->setSizes({comp, vis ? cons : 0});
        s_adjusting = prev;
    }

protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) {
            m_lastGlobal = e->globalPosition().toPoint();
            m_pressGlobal = m_lastGlobal;
            if (MainWindow *w = owner()) {
                const Column c = column(w);
                m_startComp = c.comp;
                m_startCons = c.cons;
            }
        }
        QSplitterHandle::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!(e->buttons() & Qt::LeftButton)) {
            QSplitterHandle::mouseMoveEvent(e);
            return;
        }
        QSplitter *sp = splitter();
        MainWindow *w = owner();
        if (!w || !sp) {
            QSplitterHandle::mouseMoveEvent(e);
            return;
        }
        const QPoint g = e->globalPosition().toPoint();

        // ---- Vertical column (Handle A and Handle B) ----
        // Targets are computed from the state captured at press + total pointer travel,
        // so hitting a wall just stops the handle (no drift, no bounce).
        if (sp == w->m_centerSplitter || sp == w->m_lowerSplitter) {
            const Column c = column(w);
            if (!c.valid)
                return;
            const int dy = g.y() - m_pressGlobal.y();
            int chat = c.chat, comp = c.comp, cons = c.cons;

            if (sp == w->m_centerSplitter) {
                // Handle A: console frozen; composer trades with chat.
                const int frozenCons = m_startCons;
                const int S = c.H - c.hw - c.hwLow - c.lowPad - frozenCons; // chat + composer
                int lo = c.compMin;
                int hi = qMax(lo, qMin(S / 2, S - c.chatMin));   // composer <= chat, chat >= 120
                lo = qMin(lo, m_startComp);                      // never force a jump at drag start
                hi = qMax(hi, m_startComp);
                comp = qBound(lo, m_startComp - dy, hi);
                cons = frozenCons;
                chat = S - comp;
            } else {
                // Handle B: composer frozen; console trades with chat.
                if (!c.consVisible)
                    return;
                const int frozenComp = m_startComp;
                const int S = c.H - c.hw - c.hwLow - c.lowPad - frozenComp; // chat + console
                int lo = c.consMin;
                int hi = qMax(lo, qMin(c.H / 2, S - c.chatMin)); // console <= H/2, chat >= 120
                lo = qMin(lo, m_startCons);
                hi = qMax(hi, m_startCons);
                cons = qBound(lo, m_startCons - dy, hi);
                comp = frozenComp;
                chat = S - cons;
            }
            if (chat != c.chat || comp != c.comp || cons != c.cons) {
                applyColumn(w, chat, comp, cons);
                // Read back what Qt really laid out. If a child refused to shrink to the
                // requested size, honour its real minimum and re-apply with the FROZEN panel
                // untouched, so the leftover pixels never leak into it.
                const bool isA = (sp == w->m_centerSplitter);
                for (int i = 0; i < 3; ++i) {
                    const Column r = column(w);
                    if (r.chat == chat && r.comp == comp && r.cons == cons)
                        break;
                    if (isA) {
                        const int S = chat + comp;
                        if (r.chat > chat)      { chat = r.chat; comp = S - chat; }
                        else if (r.comp > comp) { comp = r.comp; chat = S - comp; }
                        else break;
                    } else {
                        const int S = chat + cons;
                        if (r.chat > chat)      { chat = r.chat; cons = S - chat; }
                        else if (r.cons > cons) { cons = r.cons; chat = S - cons; }
                        else break;
                    }
                    applyColumn(w, chat, comp, cons);
                }
            }
            m_lastGlobal = g;
            return;
        }

        // ---- Side splitter: generic clamped movement ----
        int index = -1;
        for (int i = 1; i < sp->count(); ++i) {
            if (sp->handle(i) == this) {
                index = i;
                break;
            }
        }
        if (index < 0) {
            QSplitterHandle::mouseMoveEvent(e);
            return;
        }
        const int delta = (orientation() == Qt::Horizontal) ? (g.x() - m_lastGlobal.x())
                                                             : (g.y() - m_lastGlobal.y());
        if (delta == 0) {
            m_lastGlobal = g;
            return;
        }
        const int current = (orientation() == Qt::Horizontal)
                                ? mapToParent(QPoint(0, 0)).x()
                                : mapToParent(QPoint(0, 0)).y();
        const int clamped = w->clampSplitterHandle(sp, index, current + delta);
        s_adjusting = true;
        static_cast<ClampingSplitter *>(sp)->moveSplitterPublic(clamped, index);
        s_adjusting = false;
        m_lastGlobal = g;
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        // Deliberately no clamping / setSizes here: no post-drag correction.
        QSplitterHandle::mouseReleaseEvent(e);
    }
private:
    MainWindow *owner() const {
        ClampingSplitter *csp = static_cast<ClampingSplitter *>(splitter());
        return csp ? csp->mainWindow() : nullptr;
    }
    QPoint m_lastGlobal;
    QPoint m_pressGlobal;
    int m_startComp = 0;
    int m_startCons = 0;
};

QSplitterHandle *ClampingSplitter::createHandle()
{
    return new ClampingSplitterHandle(orientation(), this);
}


namespace {
const QString kBaseUrl = QStringLiteral("http://127.0.0.1:11435");
const QString kOllamaHost = QStringLiteral("http://127.0.0.1:11434");
const QString kVersion = QStringLiteral("0.2.0");

QLabel *makeLabel(const QString &text, const QString &objectName = QString())
{
    QLabel *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    if (!objectName.isEmpty())
        label->setObjectName(objectName);
    return label;
}

QPushButton *makeToggle(const QString &text)
{
    QPushButton *btn = new QPushButton(text);
    btn->setObjectName(QStringLiteral("pillToggle"));
    btn->setCheckable(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    return btn;
}

static QIcon coloredIcon(const QString &path, const QColor &color)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QIcon(path);
    QByteArray data = f.readAll();
    f.close();
    data.replace("stroke=\"#FFFFFF\"", ("stroke=\"" + color.name().toUtf8() + "\"").constData());
    QSvgRenderer renderer(data);
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    renderer.render(&p);
    p.end();
    return QIcon(pm);
}

void repolish(QWidget *w)
{
    if (!w)
        return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

// Force a dark palette on text editors and their viewports. This is what
// prevents the black/unpainted rectangles over text lines.
void applyTextPalette(QPlainTextEdit *edit, const QColor &base)
{
    QPalette p = edit->palette();
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::Window, base);
    p.setColor(QPalette::Text, QColor(QStringLiteral("#E8E8E8")));
    p.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#6A6A6A")));
    p.setColor(QPalette::Highlight, QColor(QStringLiteral("#37373D")));
    p.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#FFFFFF")));
    edit->setPalette(p);
    edit->viewport()->setPalette(p);
    edit->setAutoFillBackground(true);
    edit->viewport()->setAutoFillBackground(true);
}

void applyLabelPalette(QLabel *label, const QColor &background)
{
    QPalette p = label->palette();
    p.setColor(QPalette::Window, background);
    p.setColor(QPalette::Base, background);
    p.setColor(QPalette::Text, QColor(QStringLiteral("#E8E8E8")));
    p.setColor(QPalette::WindowText, QColor(QStringLiteral("#E8E8E8")));
    label->setPalette(p);
    label->setAutoFillBackground(false);
}

constexpr int kCodeMaxHeight = 400;

// Height of a code editor for the given width. Short snippets stay compact
// (padding + the lines they need); very long blocks are capped at maxHeight
// and scroll inside the editor.
int codeEditorHeight(QPlainTextEdit *editor, int availableWidth, int maxHeight = -1,
                     bool *capped = nullptr)
{
    if (capped)
        *capped = false;
    const int editorWidth = qMax(80, availableWidth);
    const QTextDocument *doc = editor->document();
    const qreal docMargin = doc ? doc->documentMargin() : 4.0;
    const int marginPx = int(std::ceil(docMargin * 2.0));
    // Editor padding is 2px on each side in the stylesheet.
    const int textWidth = qMax(40, editorWidth - marginPx - 4);
    const QFontMetricsF fm(editor->font());
    int wrappedLines = 0;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        const QString text = block.text();
        if (text.isEmpty()) {
            ++wrappedLines;
            continue;
        }
        QTextLayout layout(text, editor->font());
        layout.beginLayout();
        int lines = 0;
        for (;;) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(textWidth);
            ++lines;
        }
        layout.endLayout();
        wrappedLines += qMax(1, lines);
    }
    // Document margins + editor padding + small breathing room.
    const int extra = marginPx + 6;
    int h = qMax(30, int(std::ceil(wrappedLines * fm.lineSpacing())) + extra);
    if (maxHeight > 0 && h > maxHeight) {
        h = maxHeight;
        if (capped)
            *capped = true;
    }
    return h;
}

static QString attachmentLanguage(const QString &name)
{
    const QString ext = QFileInfo(name).suffix().toLower();
    if (ext == QStringLiteral("py")) return QStringLiteral("Python");
    if (ext == QStringLiteral("go")) return QStringLiteral("Go");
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
    if (ext == QStringLiteral("ini") || ext == QStringLiteral("cfg")) return QStringLiteral("INI");
    if (ext.isEmpty()) return QStringLiteral("Plain text");
    return ext.toUpper();
}

QList<SavedMessage> sessionMessages(const QJsonArray &messages)
{
    QList<SavedMessage> out;
    for (const QJsonValue &v : messages) {
        const QJsonObject msg = v.toObject();
        SavedMessage m;
        m.role = msg.value(QStringLiteral("role")).toString();
        m.content = msg.value(QStringLiteral("content")).toString();
        if (m.content.isEmpty())
            m.content = msg.value(QStringLiteral("text")).toString();
        m.thinking = msg.value(QStringLiteral("thinking")).toString();
        m.toolCalls = msg.value(QStringLiteral("tool_calls")).toArray();
        m.toolName = msg.value(QStringLiteral("tool_name")).toString();
        m.toolCallId = msg.value(QStringLiteral("tool_call_id")).toString();
        m.context = msg.value(QStringLiteral("context")).toString();
        const QJsonArray imgs = msg.value(QStringLiteral("images")).toArray();
        for (const QJsonValue &v : imgs)
            m.images.append(v.toString());
        m.attachments = msg.value(QStringLiteral("attachments")).toArray();
        // Normalise legacy attachment snapshots so chips/snapshots survive.
        QJsonArray norm;
        for (const QJsonValue &av : m.attachments) {
            QJsonObject ao = av.toObject();
            if (!ao.contains(QStringLiteral("content"))) {
                if (ao.value(QStringLiteral("isImage")).toBool(false)) {
                    if (ao.contains(QStringLiteral("base64")))
                        ao.insert(QStringLiteral("content"), ao.value(QStringLiteral("base64")).toString());
                } else {
                    if (ao.contains(QStringLiteral("text")))
                        ao.insert(QStringLiteral("content"), ao.value(QStringLiteral("text")).toString());
                }
            }
            if (!ao.contains(QStringLiteral("text")) && !ao.value(QStringLiteral("isImage")).toBool(false)
                && ao.contains(QStringLiteral("content")))
                ao.insert(QStringLiteral("text"), ao.value(QStringLiteral("content")).toString());
            if (!ao.contains(QStringLiteral("base64")) && ao.value(QStringLiteral("isImage")).toBool(false)
                && ao.contains(QStringLiteral("content")))
                ao.insert(QStringLiteral("base64"), ao.value(QStringLiteral("content")).toString());
            if (!ao.contains(QStringLiteral("extension")))
                ao.insert(QStringLiteral("extension"), QFileInfo(ao.value(QStringLiteral("name")).toString()).suffix().toLower());
            if (!ao.contains(QStringLiteral("language")))
                ao.insert(QStringLiteral("language"), ao.value(QStringLiteral("extension")).toString());
            ao.insert(QStringLiteral("readOnly"), true);
            ao.insert(QStringLiteral("snapshot"), true);
            norm.append(ao);
        }
        m.attachments = norm;
        m.usage = msg.value(QStringLiteral("usage")).toString();
        m.elapsed = msg.value(QStringLiteral("elapsed")).toString();
        if (m.role == QStringLiteral("user") || m.role == QStringLiteral("You"))
            m.role = QStringLiteral("You");
        else if (m.role == QStringLiteral("assistant") || m.role == QStringLiteral("AI"))
            m.role = QStringLiteral("AI");
        else if (m.role == QStringLiteral("tool") || m.role == QStringLiteral("Tool"))
            m.role = QStringLiteral("Tool");
        else if (m.role == QStringLiteral("Summary"))
            m.role = QStringLiteral("System");
        else if (m.role.isEmpty() || m.role == QStringLiteral("system") || m.role == QStringLiteral("System"))
            m.role = QStringLiteral("System");
        if (m.content.isEmpty() && m.thinking.isEmpty() && m.toolCalls.isEmpty()
            && m.attachments.isEmpty() && m.images.isEmpty() && m.context.isEmpty())
            continue;
        out.append(m);
    }
    return out;
}

QJsonArray savedMessagesToJson(const QList<SavedMessage> &messages)
{
    QJsonArray arr;
    for (const SavedMessage &m : messages) {
        QJsonObject o;
        o.insert(QStringLiteral("role"), m.role);
        o.insert(QStringLiteral("content"), m.content);
        if (!m.thinking.isEmpty())
            o.insert(QStringLiteral("thinking"), m.thinking);
        if (!m.toolCalls.isEmpty())
            o.insert(QStringLiteral("tool_calls"), m.toolCalls);
        if (!m.toolName.isEmpty())
            o.insert(QStringLiteral("tool_name"), m.toolName);
        if (!m.toolCallId.isEmpty())
            o.insert(QStringLiteral("tool_call_id"), m.toolCallId);
        if (!m.context.isEmpty())
            o.insert(QStringLiteral("context"), m.context);
        if (!m.images.isEmpty()) {
            QJsonArray imgs;
            for (const QString &s : m.images)
                imgs.append(s);
            o.insert(QStringLiteral("images"), imgs);
        }
        if (!m.attachments.isEmpty())
            o.insert(QStringLiteral("attachments"), m.attachments);
        if (!m.usage.isEmpty())
            o.insert(QStringLiteral("usage"), m.usage);
        if (!m.elapsed.isEmpty())
            o.insert(QStringLiteral("elapsed"), m.elapsed);
        arr.append(o);
    }
    return arr;
}

bool parseOnOff(const QString &arg, bool &out)
{
    const QString a = arg.trimmed().toLower();
    if (a == QStringLiteral("on") || a == QStringLiteral("1") || a == QStringLiteral("true")
        || a == QStringLiteral("yes")) {
        out = true;
        return true;
    }
    if (a == QStringLiteral("off") || a == QStringLiteral("0") || a == QStringLiteral("false")
        || a == QStringLiteral("no")) {
        out = false;
        return true;
    }
    return false;
}

bool capabilityListed(const QStringList &caps, const QString &needle)
{
    for (const QString &c : caps) {
        if (c.compare(needle, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QString money(double usd)
{
    if (usd <= 0.0)
        return QStringLiteral("$0.00");
    if (usd < 0.01)
        return QStringLiteral("$") + QString::number(usd, 'f', 4);
    return QStringLiteral("$") + QString::number(usd, 'f', 2);
}

} // namespace

// Paints the saved-chat rows and the Duplicate/Delete buttons that appear on
// the row under the pointer. Mouse and scroll handling stays in MainWindow.
class SessionListDelegate : public QStyledItemDelegate {
public:
    enum Button {
        NoButton = -1,
        DuplicateButton = 0,
        DeleteButton = 1,
    };

    explicit SessionListDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
    {
        m_dupIcon = coloredIcon(QStringLiteral(":/icons/actions/duplicate.svg"),
                                QColor(QStringLiteral("#A8A8A8")));
        m_dupHoverIcon = coloredIcon(QStringLiteral(":/icons/actions/duplicate.svg"),
                                     QColor(QStringLiteral("#FFFFFF")));
        m_delIcon = coloredIcon(QStringLiteral(":/icons/actions/delete.svg"),
                                QColor(QStringLiteral("#A8A8A8")));
        m_delHoverIcon = coloredIcon(QStringLiteral(":/icons/actions/delete.svg"),
                                     QColor(QStringLiteral("#F44747")));
    }

    void setHover(int row, int button)
    {
        m_hoverRow = row;
        m_hoverButton = button;
    }

    static QRect buttonRect(const QRect &row, int which)
    {
        const int size = 20;
        const int y = row.top() + (row.height() - size) / 2;
        const QRect del(row.right() - 4 - size + 1, y, size, size);
        if (which == DeleteButton)
            return del;
        return QRect(del.left() - 2 - size, y, size, size);
    }

    static int buttonAt(const QRect &row, const QPoint &pos)
    {
        if (buttonRect(row, DeleteButton).contains(pos))
            return DeleteButton;
        if (buttonRect(row, DuplicateButton).contains(pos))
            return DuplicateButton;
        return NoButton;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

        const QRect textRect = opt.rect.adjusted(10, 0, -44, 0);
        if (textRect.width() > 0 && !text.isEmpty()) {
            painter->save();
            painter->setFont(opt.font);
            painter->setPen((opt.state & QStyle::State_Selected)
                                ? QColor(QStringLiteral("#FFFFFF"))
                                : QColor(QStringLiteral("#C8C8C8")));
            const QString shown = opt.fontMetrics.elidedText(text, Qt::ElideRight,
                                                            textRect.width());
            painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, shown);
            painter->restore();
        }

        if (index.row() != m_hoverRow
            || index.data(Qt::UserRole).toString() != QStringLiteral("saved"))
            return;

        const bool dupHover = (m_hoverButton == DuplicateButton);
        const bool delHover = (m_hoverButton == DeleteButton);
        auto drawButton = [&](int which, const QIcon &icon, const QIcon &hoverIcon, bool hovered) {
            const QRect br = buttonRect(opt.rect, which);
            if (hovered) {
                painter->save();
                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(which == DeleteButton ? QStringLiteral("#3A2A2A")
                                                               : QStringLiteral("#3A3A40")));
                painter->drawRoundedRect(br, 3, 3);
                painter->restore();
            }
            (hovered ? hoverIcon : icon)
                .paint(painter, br.adjusted(2, 2, -2, -2), Qt::AlignCenter,
                       hovered ? QIcon::Active : QIcon::Normal);
        };
        drawButton(DuplicateButton, m_dupIcon, m_dupHoverIcon, dupHover);
        drawButton(DeleteButton, m_delIcon, m_delHoverIcon, delHover);
    }

    bool helpEvent(QHelpEvent *event, QAbstractItemView *view,
                   const QStyleOptionViewItem &option, const QModelIndex &index) override
    {
        if (event && event->type() == QEvent::ToolTip
            && index.data(Qt::UserRole).toString() == QStringLiteral("saved")) {
            const int button = buttonAt(option.rect, event->pos());
            if (button >= 0) {
                QToolTip::showText(event->globalPos(),
                                   button == DeleteButton ? QStringLiteral("Delete chat")
                                                          : QStringLiteral("Duplicate chat"),
                                   view);
                return true;
            }
        }
        return QStyledItemDelegate::helpEvent(event, view, option, index);
    }

private:
    int m_hoverRow = -1;
    int m_hoverButton = NoButton;
    QIcon m_dupIcon;
    QIcon m_dupHoverIcon;
    QIcon m_delIcon;
    QIcon m_delHoverIcon;
};

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("Camel — The (un)official GUI wrapper for the Ollama-TUI framework"));
    resize(1380, 880);
    setMinimumSize(980, 640);

    loadSavedSessions();

    m_ollamaServerUrl = qEnvironmentVariable("OLLAMA_HOST");
    if (m_ollamaServerUrl.trimmed().isEmpty())
        m_ollamaServerUrl = QStringLiteral("http://127.0.0.1:11434");
    if (!m_ollamaServerUrl.contains(QStringLiteral("://")))
        m_ollamaServerUrl = QStringLiteral("http://") + m_ollamaServerUrl;
    while (m_ollamaServerUrl.endsWith(QLatin1Char('/')))
        m_ollamaServerUrl.chop(1);

    m_client = new ApiClient(kBaseUrl, this, m_ollamaServerUrl);

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(400);
    connect(m_pollTimer, &QTimer::timeout, this, &MainWindow::pollStatus);

    m_engine = new QProcess(this);
    m_engine->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_engine, &QProcess::readyReadStandardOutput, this, [this]() {
        const QString out = QString::fromUtf8(m_engine->readAllStandardOutput()).trimmed();
        if (!out.isEmpty())
            logConsole(out, ConsoleView::Muted);
    });
    connect(m_engine, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError) { logConsole(QStringLiteral("Engine process error."), ConsoleView::Error); });
    connect(m_engine, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus) {
                if (m_engineSpawnedByUs) {
                    logConsole(QStringLiteral("Engine exited (code %1).").arg(code), ConsoleView::Warning);
                    if (!m_generating)
                        showBanner(QStringLiteral("Engine stopped. Start “ollama-tui --api” or press Restart Engine."));
                    startStatusPolling();
                }
            });

    buildUi();

    // Double-click splitter handles to reset to defaults.
    for (QSplitter *sp : {m_sideSplitter, m_centerSplitter, m_lowerSplitter}) {
        if (!sp)
            continue;
        for (int i = 1; i < sp->count(); ++i) {
            if (QSplitterHandle *h = sp->handle(i))
                h->installEventFilter(this);
        }
    }

    restoreLayout();
    QTimer::singleShot(0, this, [this] { clampSplitters(); });

    if (m_scroll && m_scroll->verticalScrollBar()) {
        connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this,
                [this](int) {
                    QScrollBar *bar = m_scroll->verticalScrollBar();
                    m_stickToBottom = (bar->value() >= bar->maximum() - 40);
                    updateScrollButtonVisibility();
                });
        connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, this,
                [this](int, int) {
                    if (m_stickToBottom) {
                        QScrollBar *bar = m_scroll->verticalScrollBar();
                        bar->setValue(bar->maximum());
                    }
                    updateScrollButtonVisibility();
                });
    }

    connect(m_client, &ApiClient::statusReceived, this, &MainWindow::onStatusReceived);
    connect(m_client, &ApiClient::configReceived, this, &MainWindow::onConfigReceived);
    connect(m_client, &ApiClient::sessionReceived, this, &MainWindow::onSessionReceived);
    connect(m_client, &ApiClient::sessionLoadReceived, this, &MainWindow::onSessionLoadReceived);
    connect(m_client, &ApiClient::newAckReceived, this, &MainWindow::onNewAckReceived);
    connect(m_client, &ApiClient::cancelAckReceived, this, &MainWindow::onCancelAckReceived);
    connect(m_client, &ApiClient::approveAckReceived, this, &MainWindow::onApproveAckReceived);
    connect(m_client, &ApiClient::chatStarted, this, &MainWindow::onChatStarted);
    connect(m_client, &ApiClient::thinkingReceived, this, &MainWindow::onThinkingReceived);
    connect(m_client, &ApiClient::tokenReceived, this, &MainWindow::onTokenReceived);
    connect(m_client, &ApiClient::pendingChangeReceived, this, &MainWindow::onPendingChangeReceived);
    connect(m_client, &ApiClient::statsReceived, this, &MainWindow::onStatsReceived);
    connect(m_client, &ApiClient::chatError, this, &MainWindow::onChatError);
    connect(m_client, &ApiClient::chatDone, this, &MainWindow::onChatDone);
    connect(m_client, &ApiClient::generationFinished, this, &MainWindow::onGenerationFinished);
    connect(m_client, &ApiClient::requestFailed, this, &MainWindow::onRequestFailed);
    connect(m_client, &ApiClient::ollamaTagsReceived, this, &MainWindow::onOllamaTagsReceived);
    connect(m_client, &ApiClient::modelCapabilitiesReceived, this, &MainWindow::onModelCapabilitiesReceived);
    connect(m_client, &ApiClient::ollamaPsReceived, this, &MainWindow::onOllamaPsReceived);
    connect(m_client, &ApiClient::cloudModelsReceived, this, &MainWindow::onCloudModelsReceived);
    connect(m_client, &ApiClient::cloudModelsFailed, this, &MainWindow::onCloudModelsFailed);
    connect(m_client, (void (ApiClient::*)(const OllamaVersionInfo &))&ApiClient::ollamaVersionReceived,
            this, [this](const OllamaVersionInfo &info) {
        onOllamaVersionReceived(info);
    });
    connect(m_client, &ApiClient::ollamaVersionFailed, this, &MainWindow::onOllamaVersionFailed);

    const QString minEnv = []() {
        for (const char *name : {"CAMEL_MIN_OLLAMA_VERSION", "OLLAMA_MIN_VERSION", "OLLAMA_MINIMUM_VERSION"}) {
            const QString v = qEnvironmentVariable(name);
            if (!v.trimmed().isEmpty())
                return v;
        }
        return QString();
    }();
    if (!minEnv.trimmed().isEmpty())
        setMinimumOllamaVersion(minEnv);
    QTimer::singleShot(100, this, &MainWindow::refreshOllamaVersion);
    connect(m_client, &ApiClient::commandFinished, this, &MainWindow::onCommandFinished);

    connect(m_newChatButton, &QPushButton::clicked, this, &MainWindow::startNewChat);
    connect(m_viewingNewChatButton, &QPushButton::clicked, this, &MainWindow::startNewChat);
    connect(m_refreshButton, &QPushButton::clicked, this, &MainWindow::refreshStatus);
    connect(m_refreshModelsButton, &QPushButton::clicked, this, [this]() { refreshModelListForBackend(true); });
    connect(m_saveApiKeyButton, &QPushButton::clicked, this, &MainWindow::onSaveApiKey);
    connect(m_clearApiKeyButton, &QPushButton::clicked, this, &MainWindow::onClearApiKey);
    connect(m_chooseDirButton, &QPushButton::clicked, this, &MainWindow::onChooseWorkingDirectory);
    connect(m_sendButton, &QPushButton::clicked, this, [this]() {
        if (m_generating)
            cancelCurrent();
        else
            sendCurrentMessage();
    });
    connect(m_attachButton, &QPushButton::clicked, this, &MainWindow::attachFile);
    connect(m_saveSettingsButton, &QPushButton::clicked, this, &MainWindow::saveSettingsFromUi);
    connect(m_resetSettingsButton, &QPushButton::clicked, this, &MainWindow::resetSettingsToDefaults);
    connect(m_clearConsoleButton, &QPushButton::clicked, this, [this]() { m_console->clear(); });
    connect(m_collapseConsoleButton, &QPushButton::clicked, this, [this]() { toggleConsolePanel(); });

    connect(m_thinkingToggle, &QPushButton::toggled, this, [this](bool) { applyConfigFromUi(); });
    connect(m_toolsToggle, &QPushButton::toggled, this, [this](bool) { applyConfigFromUi(); });
    connect(m_writesToggle, &QPushButton::toggled, this, [this](bool) { applyConfigFromUi(); });

    connect(m_backendCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::onBackendChanged);
    connect(m_modelCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::onModelChanged);
    connect(m_sessionList, &QListWidget::itemClicked, this, &MainWindow::onSessionItemClicked);

    connect(m_tempSlider, &QSlider::valueChanged, this, [this](int) {
        if (!m_loadingSettings) m_tempTouched = true;
        updateSettingValueLabels();
    });
    connect(m_topPSlider, &QSlider::valueChanged, this, [this](int) {
        if (!m_loadingSettings) m_topPTouched = true;
        updateSettingValueLabels();
    });
    connect(m_topKSlider, &QSlider::valueChanged, this, [this](int) {
        if (!m_loadingSettings) m_topKTouched = true;
        updateSettingValueLabels();
    });

    m_input->installEventFilter(this);
    if (m_input->viewport()) m_input->viewport()->installEventFilter(this);
    m_consoleInput->installEventFilter(this);
    m_scroll->viewport()->installEventFilter(this);
    if (m_chatContainer) m_chatContainer->installEventFilter(this);
    // Only the composer accepts file drops; disable broad drop targets.
    m_scroll->viewport()->setAcceptDrops(false);
    if (m_chatContainer) m_chatContainer->setAcceptDrops(false);
    m_input->setAcceptDrops(true);
    if (m_input->viewport()) m_input->viewport()->setAcceptDrops(true);

    m_ctxDraftTimer = new QTimer(this);
    m_ctxDraftTimer->setSingleShot(true);
    m_ctxDraftTimer->setInterval(150);
    connect(m_ctxDraftTimer, &QTimer::timeout, this, [this]() { refreshContextMeter(false); });

    m_streamFlushTimer = new QTimer(this);
    m_streamFlushTimer->setSingleShot(true);
    m_streamFlushTimer->setInterval(40);
    connect(m_streamFlushTimer, &QTimer::timeout, this, [this]() {
        if (m_streamPendingText.isEmpty())
            return;
        if (!m_currentCard)
            beginAiCard();
        if (m_currentCard) {
            m_currentCard->text += m_streamPendingText;
            m_streamPendingText.clear();
            rebuildAiBody(m_currentCard);
        }
        refreshContextMeter(false);
    });
    connect(m_input, &QPlainTextEdit::textChanged, this, [this]() { scheduleContextUpdate(); });

    {
        QShortcut *sc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_B), this);
        connect(sc, &QShortcut::activated, this, &MainWindow::toggleSidebar);
    }

    updateCapabilityBadges();
    updateSettingValueLabels();
    updateComposerToggles();
    updateComposerState();
    updateSessionList();
    refreshContextMeter(true);

    logConsole(QStringLiteral("Camel started. Connecting to ") + kBaseUrl + QStringLiteral(" ..."), ConsoleView::Info);
    startStatusPolling();
}

MainWindow::~MainWindow() = default;

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonDblClick) {
        if (QSplitterHandle *handle = qobject_cast<QSplitterHandle *>(watched)) {
            QSplitter *sp = qobject_cast<QSplitter *>(handle->parent());
            if (sp == m_sideSplitter) {
                const int w = sp->width();
                s_adjusting = true;
                sp->setSizes({236, w - 236});
                s_adjusting = false;
                return true;
            }
            if ((sp == m_centerSplitter || sp == m_lowerSplitter) && m_lowerSplitter && m_centerSplitter) {
                // Reset column to defaults: composer 120, console 230, chat takes the rest.
                const ClampingSplitterHandle::Column c = ClampingSplitterHandle::column(this);
                if (c.valid) {
                    const int comp = qMax(c.compMin, 120);
                    const int cons = c.consVisible ? qMax(c.consMin, 230) : 0;
                    const int chat = c.H - c.hw - c.hwLow - c.lowPad - comp - cons;
                    if (chat >= c.chatMin)
                        ClampingSplitterHandle::applyColumn(this, chat, comp, cons);
                }
                return true;
            }
        }
    }
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        QKeyEvent *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Escape) {
            if (m_composer) { m_composer->setProperty("dropActive", false); repolish(m_composer); }
        }
        if ((key->modifiers() & Qt::ControlModifier) && key->key() == Qt::Key_V) {
            const QMimeData *md = QApplication::clipboard()->mimeData();
            if (md && md->hasImage()) {
                QImage img = qvariant_cast<QImage>(QApplication::clipboard()->image());
                if (!img.isNull()) {
                    const QString path = QDir::tempPath() + QStringLiteral("/pasted_image.png");
                    img.save(path, "PNG");
                    PendingAttachment a;
                    a.path = path;
                    a.name = QStringLiteral("pasted_image.png");
                    a.size = QFileInfo(path).size();
                    a.isImage = true;
                    a.extension = QStringLiteral("png");
                    m_pendingAttachments.append(a);
                    refreshAttachmentChips();
                    return true;
                }
            }
        }

        if (!m_editMode && (key->modifiers() & Qt::ControlModifier) && key->key() == Qt::Key_Z) {
            undoLastChange();
            return true;
        }
        if (m_editMode && key->key() == Qt::Key_Escape) {
            exitEditMode(false);
            m_editingBubble.clear();
            return true;
        }
        if (m_editMode && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            m_input->insertPlainText(QStringLiteral("\n"));
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            if (key->modifiers() & Qt::ShiftModifier) {
                m_input->insertPlainText(QStringLiteral("\n"));
                return true;
            }
            sendCurrentMessage();
            return true;
        }
    }
    if (watched == m_consoleInput && event->type() == QEvent::KeyPress) {
        QKeyEvent *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Up && !m_consoleHistory.isEmpty()) {
            m_consoleHistoryPos = qMax(0, m_consoleHistoryPos - 1);
            m_consoleInput->setText(m_consoleHistory.value(m_consoleHistoryPos));
            return true;
        }
        if (key->key() == Qt::Key_Down && !m_consoleHistory.isEmpty()) {
            m_consoleHistoryPos = qMin(m_consoleHistory.size(), m_consoleHistoryPos + 1);
            m_consoleInput->setText(m_consoleHistoryPos < m_consoleHistory.size()
                                        ? m_consoleHistory.value(m_consoleHistoryPos)
                                        : QString());
            return true;
        }
    }
    if (m_sessionList && watched == m_sessionList->viewport()) {
        auto buttonAtPos = [this](const QPoint &pos, QString *idOut) -> int {
            if (!m_sessionList || !m_sessionDelegate)
                return SessionListDelegate::NoButton;
            QListWidgetItem *item = m_sessionList->itemAt(pos);
            if (!item || item->data(Qt::UserRole).toString() != QStringLiteral("saved"))
                return SessionListDelegate::NoButton;
            const int button = SessionListDelegate::buttonAt(m_sessionList->visualItemRect(item), pos);
            if (button >= 0 && idOut)
                *idOut = item->data(Qt::UserRole + 1).toString();
            return button;
        };
        if (event->type() == QEvent::MouseMove) {
            auto *me = static_cast<QMouseEvent *>(event);
            updateSessionHover(me->position().toPoint());
        } else if (event->type() == QEvent::Leave) {
            clearSessionHover();
        } else if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                QString id;
                const int button = buttonAtPos(me->position().toPoint(), &id);
                if (button >= 0) {
                    m_sessionPressedButton = button;
                    m_sessionPressedId = id;
                    return true;
                }
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                QString id;
                const int button = buttonAtPos(me->position().toPoint(), &id);
                const bool hadPress = m_sessionPressedButton >= 0;
                const bool same = hadPress && button == m_sessionPressedButton
                                  && id == m_sessionPressedId;
                if (hadPress) {
                    m_sessionPressedButton = -1;
                    m_sessionPressedId.clear();
                }
                if (same)
                    performSessionAction(id, button);
                if (hadPress || button >= 0)
                    return true;
            }
        }
    }
    if (m_scroll && watched == m_scroll->viewport() && event->type() == QEvent::Resize) {
        updateBubbleWidths();
    }
    const bool isComposerDropTarget = (watched == m_input || (m_input && m_input->viewport() && watched == m_input->viewport()));
    if (isComposerDropTarget && (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove
                             || event->type() == QEvent::DragLeave || event->type() == QEvent::Drop)) {
        if (event->type() == QEvent::DragLeave) {
            if (m_composer) { m_composer->setProperty("dropActive", false); repolish(m_composer); }
            return true;
        }
        if (event->type() == QEvent::DragMove) {
            auto *dme = static_cast<QDragMoveEvent *>(event);
            bool hasLocal = false;
            if (dme->mimeData()->hasUrls())
                for (const QUrl &u : dme->mimeData()->urls())
                    if (u.isLocalFile()) { hasLocal = true; break; }
            if (hasLocal) {
                dme->acceptProposedAction();
                if (m_composer) { m_composer->setProperty("dropActive", true); repolish(m_composer); }
                return true;
            }
            dme->ignore();
            if (m_composer) { m_composer->setProperty("dropActive", false); repolish(m_composer); }
            return true;
        }
        if (event->type() == QEvent::DragEnter) {
            auto *dee = static_cast<QDragEnterEvent *>(event);
            bool hasLocal = false;
            if (dee->mimeData()->hasUrls())
                for (const QUrl &u : dee->mimeData()->urls())
                    if (u.isLocalFile()) { hasLocal = true; break; }
            if (hasLocal) {
                dee->acceptProposedAction();
                if (m_composer) { m_composer->setProperty("dropActive", true); repolish(m_composer); }
                return true;
            }
            dee->ignore();
            if (m_composer) { m_composer->setProperty("dropActive", false); repolish(m_composer); }
            return true;
        }
        // Drop
        auto *dpe = static_cast<QDropEvent *>(event);
        if (m_composer) { m_composer->setProperty("dropActive", false); repolish(m_composer); }
        if (!dpe->mimeData()->hasUrls()) {
            dpe->ignore();
            return true;
        }
        QStringList errors;
        bool any = false;
        for (const QUrl &u : dpe->mimeData()->urls()) {
            if (!u.isLocalFile()) continue;
            const QString path = u.toLocalFile();
            QFileInfo fi(path);
            if (!fi.exists() || !fi.isFile()) { errors.append(fi.fileName().isEmpty() ? path : fi.fileName()); continue; }
            bool dup = false;
            for (const PendingAttachment &pa : m_pendingAttachments)
                if (pa.path == path) { dup = true; break; }
            if (dup) continue;
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) { errors.append(fi.fileName()); continue; }
            f.close();
            PendingAttachment a;
            a.path = path;
            a.name = fi.fileName();
            a.size = fi.size();
            a.extension = fi.suffix().toLower();
            m_pendingAttachments.append(a);
            any = true;
        }
        refreshAttachmentChips();
        if (!errors.isEmpty())
            showBanner(QStringLiteral("Could not attach: ") + errors.join(QStringLiteral(", ")));
        else if (!any)
            showBanner(QStringLiteral("No new files to attach."));
        dpe->acceptProposedAction();
        return true;
    }


    // Drag-and-drop onto the chat scroll area.
        // Wheel over a code block scrolls the chat, not the (vertical-scroll-disabled)
    // code editor. Horizontal/Shift+wheel scrolls the code horizontally.
    if (watched && watched->objectName() == QStringLiteral("codeEdit")
        || (watched && watched->parent() && watched->parent()->objectName() == QStringLiteral("codeEdit"))) {
        if (event->type() == QEvent::Wheel) {
            auto *we = static_cast<QWheelEvent *>(event);
            QPlainTextEdit *editor = qobject_cast<QPlainTextEdit *>(watched);
            if (!editor && watched->parent())
                editor = qobject_cast<QPlainTextEdit *>(watched->parent());
            if (editor) {
                const bool horizontal = (we->modifiers() & Qt::ShiftModifier)
                                        || (qAbs(we->angleDelta().x()) > qAbs(we->angleDelta().y()));
                if (horizontal) {
                    QScrollBar *hbar = editor->horizontalScrollBar();
                    if (hbar && hbar->maximum() > hbar->minimum()) {
                        int step = (we->angleDelta().x() != 0) ? we->angleDelta().x() : we->angleDelta().y();
                        hbar->setValue(hbar->value() - step / 8);
                        we->accept();
                        return true;
                    }
                }
                // Vertical: let the chat scroll area handle it.
                we->ignore();
                return false;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::toggleSidebar()
{
    setSidebarVisible(!m_sidebarVisible);
}

void MainWindow::setSidebarVisible(bool visible)
{
    if (visible) {
        m_sidebarVisible = true;
        if (m_sidePanel)
            m_sidePanel->setVisible(true);
        if (m_sidebarToggleButton)
            m_sidebarToggleButton->setToolTip(QStringLiteral("Hide sidebar (Ctrl+B)"));
        if (m_sidebarRailButton)
            m_sidebarRailButton->setToolTip(QStringLiteral("Hide sidebar (Ctrl+B)"));
        QTimer::singleShot(0, this, [this]() {
            if (!m_sideSplitter || !m_sidePanel || !m_sidePanel->isVisible())
                return;
            const int w = m_sideSplitter->width();
            const int windowW = width();
            const int minSide = 236;
            const int maxSide = qMax(minSide, qMin(qRound(0.45 * windowW), w - 200));
            int target = m_sidebarLastWidth;
            if (target < minSide || target > maxSide)
                target = 236;
            target = qBound(minSide, target, maxSide);
            m_sideSplitter->setSizes({target, qMax(200, w - target)});
            clampSplitter(m_sideSplitter);
        });
    } else {
        if (m_sideSplitter && m_sidePanel) {
            const QList<int> sz = m_sideSplitter->sizes();
            if (sz.size() == 2 && sz.value(0) > 0)
                m_sidebarLastWidth = sz.value(0);
        }
        m_sidebarVisible = false;
        if (m_sidePanel)
            m_sidePanel->setVisible(false);
        if (m_sidebarToggleButton)
            m_sidebarToggleButton->setToolTip(QStringLiteral("Show sidebar (Ctrl+B)"));
        if (m_sidebarRailButton)
            m_sidebarRailButton->setToolTip(QStringLiteral("Show sidebar (Ctrl+B)"));
    }
}

int MainWindow::clampSplitterHandle(QSplitter *splitter, int index, int pos)
{
    if (s_adjusting)
        return pos;
    if (splitter == m_sideSplitter && m_sidePanel && m_sidePanel->isVisible()) {
        const int w = splitter->width();
        const int windowW = splitter->window() ? splitter->window()->width() : w;
        const int minSide = 236;
        const int maxSide = qRound(0.45 * windowW);
        const int minMain = 200;
        const int lo = minSide;
        const int hi = qMax(lo, qMin(maxSide, w - minMain));
        return qBound(lo, pos, hi);
    }
    // Vertical column handles are driven by ClampingSplitterHandle::mouseMoveEvent directly.
    Q_UNUSED(index);
    return pos;
}

void MainWindow::clampSplitter(QSplitter *splitter)
{
    if (m_clamping || s_adjusting)
        return;
    m_clamping = true;
    if (splitter == m_sideSplitter && m_sidePanel && m_sidePanel->isVisible()) {
        const int w = splitter->width();
        const int windowW = splitter->window() ? splitter->window()->width() : w;
        QList<int> sz = splitter->sizes();
        if (sz.size() == 2) {
            int side = sz[0];
            const int minSide = 236;
            const int maxSide = qRound(0.45 * windowW);
            const int minMain = 200;
            side = qBound(minSide, side, qMax(minSide, qMin(maxSide, w - minMain)));
            if (side != sz[0]) {
                s_adjusting = true;
                splitter->setSizes({side, w - side});
                s_adjusting = false;
            }
        }
    }
    // Outer splitter: touches ONLY m_centerSplitter (chat vs. lower block). Qt re-lays out the
    // inner splitter by itself; clampSplitter(m_lowerSplitter) then normalises it separately.
    if (splitter == m_centerSplitter && splitter->isVisible()) {
        const ClampingSplitterHandle::Column c = ClampingSplitterHandle::column(this);
        const QList<int> sz = splitter->sizes();
        if (c.valid && c.H > 0 && sz.size() == 2) {
            const int total = c.H - c.hw;
            const int lowerMin = c.compMin + c.hwLow + c.lowPad + (c.consVisible ? c.consMin : 0);
            const int lower = qBound(lowerMin, sz[1], qMax(lowerMin, total - c.chatMin));
            const int chat = total - lower;
            if (chat != sz[0] || lower != sz[1]) {
                s_adjusting = true;
                splitter->setSizes({chat, lower});
                s_adjusting = false;
            }
        }
    }
    // Inner splitter: touches ONLY m_lowerSplitter (composer vs. console).
    if (splitter == m_lowerSplitter && splitter->isVisible()) {
        const ClampingSplitterHandle::Column c = ClampingSplitterHandle::column(this);
        const QList<int> sz = splitter->sizes();
        const int lowerH = splitter->contentsRect().height();
        if (c.valid && lowerH > 0 && sz.size() == 2) {
            int comp = sz[0];
            int cons = c.consVisible ? sz[1] : 0;
            if (c.consVisible) {
                const int total = lowerH - c.hwLow;
                const int consMax = qMax(c.consMin, c.H / 2);
                const int chatNow = c.H - c.hw - lowerH - c.lowPad;
                const int compMax = qMax(c.compMin, chatNow);
                comp = qBound(c.compMin, comp, compMax);
                cons = qBound(c.consMin, cons, consMax);
                int diff = total - comp - cons;
                if (diff < 0) { // too tall: console gives first, then composer
                    int take = qMin(-diff, cons - c.consMin); cons -= take; diff += take;
                    take = qMin(-diff, comp - c.compMin);     comp -= take; diff += take;
                } else if (diff > 0) { // spare room: console first, then composer
                    int add = qMin(diff, consMax - cons); cons += add; diff -= add;
                    add = qMin(diff, compMax - comp);     comp += add; diff -= add;
                    cons += diff;
                }
            } else {
                comp = lowerH;
                cons = 0;
            }
            if (comp != sz[0] || cons != sz[1]) {
                s_adjusting = true;
                splitter->setSizes({comp, cons});
                s_adjusting = false;
            }
        }
    }
    m_clamping = false;
}

void MainWindow::setConsoleHeightLocked(bool locked, int height)
{
    Q_UNUSED(height);
    m_consoleHeightLocked = locked;
    if (m_consolePanel) {
        m_consolePanel->setMinimumHeight(96);
        m_consolePanel->setMaximumHeight(16777215);
    }
}

void MainWindow::clampSplitters()
{
    clampSplitter(m_sideSplitter);
    clampSplitter(m_centerSplitter);
    clampSplitter(m_lowerSplitter);
}

void MainWindow::restoreLayout()
{
    QSettings s(QStringLiteral("Camel"), QStringLiteral("Camel"));
    const QByteArray sideState = s.value(QStringLiteral("layout/sideSplitter"), QByteArray()).toByteArray();
    if (!sideState.isEmpty() && m_sideSplitter)
        m_sideSplitter->restoreState(sideState);
    const QByteArray centerState = s.value(QStringLiteral("layout/centerSplitter"), QByteArray()).toByteArray();
    if (!centerState.isEmpty() && m_centerSplitter)
        m_centerSplitter->restoreState(centerState);
    const QByteArray lowerState = s.value(QStringLiteral("layout/lowerSplitter"), QByteArray()).toByteArray();
    if (!lowerState.isEmpty() && m_lowerSplitter)
        m_lowerSplitter->restoreState(lowerState);
    m_sidebarLastWidth = s.value(QStringLiteral("layout/sidebarWidth"), 236).toInt();
    m_sidebarVisible = s.value(QStringLiteral("layout/sidebarVisible"), true).toBool();
    setSidebarVisible(m_sidebarVisible);
    clampSplitters();
}

void MainWindow::saveLayout()
{
    QSettings s(QStringLiteral("Camel"), QStringLiteral("Camel"));
    if (m_sideSplitter)
        s.setValue(QStringLiteral("layout/sideSplitter"), m_sideSplitter->saveState());
    if (m_centerSplitter)
        s.setValue(QStringLiteral("layout/centerSplitter"), m_centerSplitter->saveState());
    if (m_lowerSplitter)
        s.setValue(QStringLiteral("layout/lowerSplitter"), m_lowerSplitter->saveState());
    s.setValue(QStringLiteral("layout/sidebarVisible"), m_sidebarVisible);
    s.setValue(QStringLiteral("layout/sidebarWidth"), m_sidebarLastWidth);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (m_sidePanel)
        m_sidePanel->setMaximumWidth(qMax(236, qRound(0.45 * width())));
    clampSplitters();
    // Composer toggle labels: icon-only when narrow.
    if (m_composer) {
        const int w = m_composer->width();
        const bool narrow = w < 380;
        if (m_thinkingToggle)
            m_thinkingToggle->setText(narrow ? QString() : QStringLiteral("Thinking"));
        if (m_toolsToggle)
            m_toolsToggle->setText(narrow ? QString() : QStringLiteral("Tools"));
        if (m_writesToggle)
            m_writesToggle->setText(narrow ? QString() : QStringLiteral("Writes"));
    }
    // Hint visibility.
    if (m_composerHint) {
        const int w = m_composer ? m_composer->width() : 0;
        m_composerHint->setVisible(w >= 260);
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    saveLayout();
    stopStatusPolling();
    if (m_engine && m_engine->state() != QProcess::NotRunning) {
        QMessageBox box(this);
        box.setWindowTitle(QStringLiteral("Close Camel"));
        box.setText(QStringLiteral("ollama-tui is still running. What should Camel do?"));
        QPushButton *killBtn = box.addButton(QStringLiteral("Kill ollama-tui"), QMessageBox::DestructiveRole);
        QPushButton *keepBtn = box.addButton(QStringLiteral("Keep running"), QMessageBox::AcceptRole);
        QPushButton *cancelBtn = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
        box.setDefaultButton(cancelBtn);
        box.exec();
        QAbstractButton *clicked = box.clickedButton();
        if (clicked == cancelBtn) {
            event->ignore();
            startStatusPolling();
            return;
        }
        if (clicked == killBtn)
            m_engine->terminate();
    }
    if (m_monitorPage)
        m_monitorPage->hide(); // triggers hideEvent and stops the monitor timer
    QMainWindow::closeEvent(event);
}

// ---- UI construction ----------------------------------------------------

void MainWindow::buildUi()
{
    QWidget *central = new QWidget(this);
    central->setObjectName(QStringLiteral("root"));
    auto *root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(buildActivityBar());

    m_sidePanel = buildSidePanel();
    if (m_sidePanel)
        m_sidePanel->setMinimumWidth(236);

    QWidget *centerColumn = buildChatColumn();

    m_sideSplitter = new ClampingSplitter(Qt::Horizontal, central);
    m_sideSplitter->setMainWindow(this);
    m_sideSplitter->setObjectName(QStringLiteral("sideSplitter"));
    m_sideSplitter->setHandleWidth(6);
    m_sideSplitter->setChildrenCollapsible(false);
    m_sideSplitter->addWidget(m_sidePanel);
    m_sideSplitter->addWidget(centerColumn);
    m_sideSplitter->setStretchFactor(0, 0);
    m_sideSplitter->setStretchFactor(1, 1);
    m_sideSplitter->setSizes({236, 1144});

    root->addWidget(m_sideSplitter, 1);

    setCentralWidget(central);
}

QWidget *MainWindow::buildActivityBar()
{
    QFrame *bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("activityBar"));
    bar->setFixedWidth(48);
    auto *layout = new QVBoxLayout(bar);
    layout->setContentsMargins(4, 8, 4, 8);
    layout->setSpacing(4);

    auto makeButton = [&](const QString &iconName, const QString &tip, bool checkable) {
        QPushButton *btn = new QPushButton(bar);
        btn->setObjectName(QStringLiteral("activityButton"));
        btn->setIcon(makeActivityIcon(iconName));
        btn->setIconSize(QSize(22, 22));
        btn->setFixedSize(40, 40);
        btn->setCheckable(checkable);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tip);
        btn->setAccessibleName(tip);
        return btn;
    };

    m_sidebarRailButton = new QPushButton(bar);
    m_sidebarRailButton->setObjectName(QStringLiteral("activityButton"));
    m_sidebarRailButton->setIcon(QIcon(QStringLiteral(":/icons/actions/panel-left.svg")));
    m_sidebarRailButton->setIconSize(QSize(22, 22));
    m_sidebarRailButton->setFixedSize(40, 40);
    m_sidebarRailButton->setCursor(Qt::PointingHandCursor);
    m_sidebarRailButton->setToolTip(QStringLiteral("Hide sidebar (Ctrl+B)"));
    m_sidebarRailButton->setAccessibleName(QStringLiteral("Toggle sidebar"));
    connect(m_sidebarRailButton, &QPushButton::clicked, this, [this]() { toggleSidebar(); });

    m_actChats = makeButton(QStringLiteral("chats"), QStringLiteral("Chats"), true);
    m_actModels = makeButton(QStringLiteral("models"), QStringLiteral("Models — backend, model and capabilities"), true);
    m_actMonitor = makeButton(QStringLiteral("monitor"), QStringLiteral("Monitor — live CPU, RAM, VRAM and swap usage"), true);
    m_actSettings = makeButton(QStringLiteral("settings"), QStringLiteral("Context and settings"), true);
    m_actConsole = makeButton(QStringLiteral("console"), QStringLiteral("Console — ollama-tui commands"), true);
    m_actAbout = makeButton(QStringLiteral("about"), QStringLiteral("About Camel"), false);

    layout->addWidget(m_sidebarRailButton);
    layout->addWidget(m_actChats);
    layout->addWidget(m_actModels);
    layout->addWidget(m_actMonitor);
    layout->addWidget(m_actSettings);
    layout->addWidget(m_actConsole);
    layout->addStretch(1);
    layout->addWidget(m_actAbout);

    connect(m_actChats, &QPushButton::clicked, this, [this]() { selectSidePage(0); });
    connect(m_actModels, &QPushButton::clicked, this, [this]() { selectSidePage(1); });
    connect(m_actMonitor, &QPushButton::clicked, this, [this]() { selectSidePage(3); });
    connect(m_actSettings, &QPushButton::clicked, this, [this]() { selectSidePage(2); });
    connect(m_actConsole, &QPushButton::clicked, this, [this]() { toggleConsolePanel(); });
    connect(m_actAbout, &QPushButton::clicked, this, &MainWindow::showAbout);

    m_actChats->setChecked(true);
    m_actConsole->setChecked(true);
    return bar;
}

void MainWindow::selectSidePage(int index)
{
    if (!m_sideStack)
        return;
    m_sideStack->setCurrentIndex(index);
    m_actChats->setChecked(index == 0);
    m_actModels->setChecked(index == 1);
    m_actSettings->setChecked(index == 2);
    if (m_actMonitor)
        m_actMonitor->setChecked(index == 3);
}

void MainWindow::showMonitorPage()
{
    selectSidePage(3);
}

void MainWindow::toggleConsolePanel()
{
    if (!m_consolePanel)
        return;
    const bool show = !m_consolePanel->isVisible();
    m_consolePanel->setVisible(show);
    m_actConsole->setChecked(show);
    if (show && m_consoleInput)
        m_consoleInput->setFocus();
}

QWidget *MainWindow::buildSidePanel()
{
    QFrame *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("sidePanel"));
    panel->setMinimumWidth(236);
    panel->setMaximumWidth(10000);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Header row with a hide-sidebar button on the right.
    QFrame *header = new QFrame(panel);
    header->setObjectName(QStringLiteral("sidePanelHeader"));
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(10, 6, 8, 6);
    headerLayout->setSpacing(6);
    headerLayout->addStretch(1);
    m_sidebarToggleButton = new QPushButton(panel);
    m_sidebarToggleButton->setObjectName(QStringLiteral("sidebarToggleButton"));
    m_sidebarToggleButton->setIcon(QIcon(QStringLiteral(":/icons/actions/panel-left.svg")));
    m_sidebarToggleButton->setToolTip(QStringLiteral("Hide sidebar (Ctrl+B)"));
    m_sidebarToggleButton->setCursor(Qt::PointingHandCursor);
    m_sidebarToggleButton->setFlat(true);
    headerLayout->addWidget(m_sidebarToggleButton);
    connect(m_sidebarToggleButton, &QPushButton::clicked, this, [this]() { toggleSidebar(); });
    layout->addWidget(header);

    m_sideStack = new QStackedWidget(panel);
    m_sideStack->setObjectName(QStringLiteral("sideStack"));
    auto wrapPage = [panel](QWidget *page) {
        page->setMinimumWidth(0);
        page->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        QScrollArea *sa = new QScrollArea(panel);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setWidget(page);
        sa->setMinimumWidth(0);
        return sa;
    };
    m_sideStack->addWidget(wrapPage(buildChatsPage()));
    m_sideStack->addWidget(wrapPage(buildModelsPage()));
    m_sideStack->addWidget(wrapPage(buildSettingsPage()));
    m_monitorPage = new MonitorPage(m_ollamaServerUrl, m_sideStack);
    m_sideStack->addWidget(wrapPage(m_monitorPage));
    layout->addWidget(m_sideStack, 1);
    return panel;
}

QFrame *MainWindow::buildChatsPage()
{
    QFrame *page = new QFrame;
    page->setObjectName(QStringLiteral("sidePage"));
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    layout->addWidget(makeLabel(QStringLiteral("CHATS"), QStringLiteral("sectionTitle")));

    m_newChatButton = new QPushButton(QStringLiteral("+ New Chat"));
    m_newChatButton->setObjectName(QStringLiteral("primaryButton"));
    m_newChatButton->setCursor(Qt::PointingHandCursor);
    m_newChatButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(m_newChatButton);

    m_sessionList = new QListWidget(page);
    m_sessionList->setObjectName(QStringLiteral("sessionList"));
    m_sessionList->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_sessionList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_sessionList->setTextElideMode(Qt::ElideRight);
    m_sessionList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sessionList->setWordWrap(false);
    m_sessionList->setMouseTracking(true);
    m_sessionList->viewport()->setMouseTracking(true);
    m_sessionDelegate = new SessionListDelegate(m_sessionList);
    m_sessionList->setItemDelegate(m_sessionDelegate);
    m_sessionList->viewport()->installEventFilter(this);
    connect(m_sessionList->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) {
        if (!m_sessionList)
            return;
        const QPoint pos = m_sessionList->viewport()->mapFromGlobal(QCursor::pos());
        if (m_sessionList->viewport()->underMouse()
            && m_sessionList->viewport()->rect().contains(pos))
            updateSessionHover(pos);
        else
            clearSessionHover();
    });
    layout->addWidget(m_sessionList, 1);

    QLabel *badge = makeLabel(QStringLiteral("Camel v%1 · unofficial").arg(kVersion), QStringLiteral("muted"));
    badge->setAlignment(Qt::AlignCenter);
    layout->addWidget(badge);
    return page;
}

QFrame *MainWindow::buildModelsPage()
{
    QFrame *page = new QFrame;
    page->setObjectName(QStringLiteral("sidePage"));
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(6);

    layout->addWidget(makeLabel(QStringLiteral("MODEL MANAGER"), QStringLiteral("sectionTitle")));

    layout->addWidget(makeLabel(QStringLiteral("Backend"), QStringLiteral("fieldLabel")));
    m_backendCombo = new CamelComboBox(page);
    m_backendCombo->setObjectName(QStringLiteral("backendCombo"));
    m_backendCombo->setEditable(false);
    m_backendCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_backendCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_backendCombo->addItems({QStringLiteral("ollama"), QStringLiteral("openrouter"), QStringLiteral("openai")});
    layout->addWidget(m_backendCombo);

    layout->addWidget(makeLabel(QStringLiteral("Model"), QStringLiteral("fieldLabel")));
    m_modelCombo = new CamelComboBox(page);
    m_modelCombo->setObjectName(QStringLiteral("modelCombo"));
    m_modelCombo->setEditable(false);
    m_modelCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_modelCombo->setMinimumContentsLength(12);
    m_modelCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(m_modelCombo);

    // The native drop-down arrow uses ButtonText; keep it light on dark.
    for (QComboBox *combo : {m_backendCombo, m_modelCombo}) {
        QPalette cp2 = combo->palette();
        cp2.setColor(QPalette::ButtonText, QColor(QStringLiteral("#C8C8C8")));
        cp2.setColor(QPalette::Text, QColor(QStringLiteral("#E8E8E8")));
        cp2.setColor(QPalette::WindowText, QColor(QStringLiteral("#E8E8E8")));
        cp2.setColor(QPalette::Button, QColor(QStringLiteral("#2A2A2A")));
        cp2.setColor(QPalette::Base, QColor(QStringLiteral("#2A2A2A")));
        combo->setPalette(cp2);
    }

    m_refreshModelsButton = new QPushButton(QStringLiteral("Refresh models"));
    m_refreshModelsButton->setCursor(Qt::PointingHandCursor);
    m_refreshModelsButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(m_refreshModelsButton);

    QPushButton *exploreBtn = new QPushButton(QStringLiteral("Model Explorer / Download"));
    exploreBtn->setCursor(Qt::PointingHandCursor);
    exploreBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(exploreBtn);
    connect(exploreBtn, &QPushButton::clicked, this, [this]() {
        ModelExplorer dlg(m_ollamaServerUrl, this);
        connect(&dlg, &ModelExplorer::modelsChanged, this, [this]() { refreshModelListForBackend(true); });
        dlg.exec();
    });

    layout->addSpacing(6);
    layout->addWidget(makeLabel(QStringLiteral("API KEY"), QStringLiteral("sectionTitle")));
    m_apiKeySection = new QWidget(page);
    auto *keyLayout = new QVBoxLayout(m_apiKeySection);
    keyLayout->setContentsMargins(0, 0, 0, 0);
    keyLayout->setSpacing(4);
    m_apiKeyStatusLabel = makeLabel(QStringLiteral("API key: not configured"), QStringLiteral("muted"));
    keyLayout->addWidget(m_apiKeyStatusLabel);
    m_apiKeyEdit = new QLineEdit(m_apiKeySection);
    m_apiKeyEdit->setObjectName(QStringLiteral("apiKeyEdit"));
    m_apiKeyEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_apiKeyEdit->setEchoMode(QLineEdit::Password);
    m_apiKeyEdit->setPlaceholderText(QStringLiteral("Paste API key here"));
    keyLayout->addWidget(m_apiKeyEdit);
    m_apiKeyBaseEdit = new QLineEdit(m_apiKeySection);
    m_apiKeyBaseEdit->setObjectName(QStringLiteral("apiKeyBaseEdit"));
    m_apiKeyBaseEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_apiKeyBaseEdit->setPlaceholderText(QStringLiteral("Custom base URL (OpenAI only, optional)"));
    keyLayout->addWidget(m_apiKeyBaseEdit);
    auto *keyBtns = new QHBoxLayout;
    keyBtns->setContentsMargins(0, 0, 0, 0);
    keyBtns->setSpacing(4);
    m_saveApiKeyButton = new QPushButton(QStringLiteral("Save Key"));
    m_saveApiKeyButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_saveApiKeyButton->setObjectName(QStringLiteral("saveApiKeyButton"));
    m_saveApiKeyButton->setCursor(Qt::PointingHandCursor);
    m_clearApiKeyButton = new QPushButton(QStringLiteral("Clear Key"));
    m_clearApiKeyButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_clearApiKeyButton->setObjectName(QStringLiteral("clearApiKeyButton"));
    m_clearApiKeyButton->setCursor(Qt::PointingHandCursor);
    keyBtns->addWidget(m_saveApiKeyButton);
    keyBtns->addWidget(m_clearApiKeyButton);
    keyLayout->addLayout(keyBtns);
    layout->addWidget(m_apiKeySection);

    layout->addSpacing(6);
    layout->addWidget(makeLabel(QStringLiteral("CAPABILITIES"), QStringLiteral("sectionTitle")));
    auto *caps = new QGridLayout;
    caps->setContentsMargins(0, 0, 0, 0);
    caps->setHorizontalSpacing(4);
    caps->setVerticalSpacing(4);
    m_capCompletion = makeLabel(QStringLiteral("completion"), QStringLiteral("badgeOn"));
    m_capTools = makeLabel(QStringLiteral("tools"), QStringLiteral("badgeOff"));
    m_capThinking = makeLabel(QStringLiteral("thinking"), QStringLiteral("badgeOff"));
    m_capVision = makeLabel(QStringLiteral("vision"), QStringLiteral("badgeOff"));
    for (QLabel *b : {m_capCompletion, m_capTools, m_capThinking, m_capVision}) {
        b->setWordWrap(false);
        b->setAlignment(Qt::AlignCenter);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    caps->addWidget(m_capCompletion, 0, 0);
    caps->addWidget(m_capTools, 0, 1);
    caps->addWidget(m_capThinking, 1, 0);
    caps->addWidget(m_capVision, 1, 1);
    layout->addLayout(caps);

    layout->addSpacing(6);
    layout->addWidget(makeLabel(QStringLiteral("ACTIVE MODEL"), QStringLiteral("sectionTitle")));
    m_modelBackendLabel = makeLabel(QStringLiteral("Backend: —"));
    m_modelNameLabel = makeLabel(QStringLiteral("Model: —"));
    m_modelInfoLabel = makeLabel(QStringLiteral("No status yet."), QStringLiteral("muted"));
    layout->addWidget(m_modelBackendLabel);
    layout->addWidget(m_modelNameLabel);
    layout->addWidget(m_modelInfoLabel);
    layout->addStretch(1);
    return page;
}

QFrame *MainWindow::buildSettingsPage()
{
    QFrame *page = new QFrame;
    page->setObjectName(QStringLiteral("sidePage"));
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(6);

    layout->addWidget(makeLabel(QStringLiteral("CONTEXT & SETTINGS"), QStringLiteral("sectionTitle")));
    m_ctxSessionLabel = makeLabel(QStringLiteral("Session: —"));
    m_ctxUsageLabel = makeLabel(QStringLiteral("Context: —"), QStringLiteral("contextUsage"));
    layout->addWidget(m_ctxSessionLabel);
    layout->addWidget(m_ctxUsageLabel);

    layout->addSpacing(6);
    layout->addWidget(makeLabel(QStringLiteral("GENERATION SETTINGS"), QStringLiteral("sectionTitle")));

    layout->addWidget(makeLabel(QStringLiteral("System prompt"), QStringLiteral("fieldLabel")));
    m_systemEdit = new QPlainTextEdit(page);
    m_systemEdit->setObjectName(QStringLiteral("systemPromptEdit"));
    m_systemEdit->setPlaceholderText(QStringLiteral("System prompt (empty = engine default)"));
    m_systemEdit->setMinimumHeight(68);
    m_systemEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    applyTextPalette(m_systemEdit, QColor(QStringLiteral("#2A2A2A")));
    layout->addWidget(m_systemEdit);

    auto addSliderRow = [&](const QString &title, QSlider *&slider, QLabel *&valueLabel,
                            const QString &sliderName, int minimum, int maximum, int step) {
        auto *head = new QHBoxLayout;
        head->setContentsMargins(0, 0, 0, 0);
        head->setSpacing(6);
        head->addWidget(makeLabel(title, QStringLiteral("fieldLabel")));
        head->addStretch(1);
        valueLabel = makeLabel(QStringLiteral("0"), QStringLiteral("valueLabel"));
        valueLabel->setWordWrap(false);
        valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        valueLabel->setMinimumWidth(0);
        valueLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        head->addWidget(valueLabel);
        layout->addLayout(head);

        slider = new QSlider(Qt::Horizontal, page);
        slider->setObjectName(sliderName);
        slider->setRange(minimum, maximum);
        slider->setSingleStep(step);
        slider->setPageStep(qMax(step, (maximum - minimum) / 10));
        slider->setCursor(Qt::PointingHandCursor);
        layout->addWidget(slider);
    };

    addSliderRow(QStringLiteral("Temperature (0–2)"), m_tempSlider, m_tempValue,
                 QStringLiteral("tempSlider"), 0, 200, 5);
    addSliderRow(QStringLiteral("Top P (0–1)"), m_topPSlider, m_topPValue,
                 QStringLiteral("topPSlider"), 0, 100, 1);
    addSliderRow(QStringLiteral("Top K (1+)"), m_topKSlider, m_topKValue,
                 QStringLiteral("topKSlider"), 1, 999, 1);

    layout->addWidget(makeLabel(QStringLiteral("Context tokens (512+, blank = model default)"),
                                QStringLiteral("fieldLabel")));
    m_contextEdit = new QLineEdit(page);
    m_contextEdit->setObjectName(QStringLiteral("contextEdit"));
    m_contextEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_contextEdit->setPlaceholderText(QStringLiteral("Model default (e.g. 8192)"));
    m_contextEdit->setValidator(new QIntValidator(512, 1048576, m_contextEdit));
    layout->addWidget(m_contextEdit);

    m_saveSettingsButton = new QPushButton(QStringLiteral("Save settings"));
    m_saveSettingsButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_saveSettingsButton->setIcon(QIcon(QStringLiteral(":/icons/actions/save-settings.svg")));
    m_saveSettingsButton->setObjectName(QStringLiteral("primaryButton"));
    m_saveSettingsButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_saveSettingsButton);

    m_resetSettingsButton = new QPushButton(QStringLiteral("Reset to defaults"));
    m_resetSettingsButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_resetSettingsButton->setObjectName(QStringLiteral("secondaryButton"));
    m_resetSettingsButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_resetSettingsButton);

    m_settingsFeedback = makeLabel(QString(), QStringLiteral("muted"));
    m_settingsFeedback->setVisible(false);
    layout->addWidget(m_settingsFeedback);

    QLabel *note = makeLabel(
        QStringLiteral("Sent with POST /config. ollama-tui --api accepts model, backend, thinking, tools and "
                       "writes; if the engine ignores a setting, Camel says so here."),
        QStringLiteral("muted"));
    layout->addWidget(note);

    layout->addSpacing(6);
    layout->addWidget(makeLabel(QStringLiteral("WORKSPACE"), QStringLiteral("sectionTitle")));
    m_workingDirLabel = makeLabel(QDir::currentPath(), QStringLiteral("muted"));
    m_workingDirLabel->setWordWrap(true);
    layout->addWidget(m_workingDirLabel);
    m_chooseDirButton = new QPushButton(QStringLiteral("Choose Directory..."));
    m_chooseDirButton->setIcon(QIcon(QStringLiteral(":/icons/actions/folder.svg")));
    m_chooseDirButton->setObjectName(QStringLiteral("chooseDirButton"));
    m_chooseDirButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_chooseDirButton);
    layout->addStretch(1);
    return page;
}

QWidget *MainWindow::buildChatColumn()
{
    QWidget *column = new QWidget(this);
    column->setObjectName(QStringLiteral("centerColumn"));
    auto *layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Error banner (hidden unless the engine is unreachable).
    m_banner = new QFrame(column);
    m_banner->setObjectName(QStringLiteral("banner"));
    auto *bannerLayout = new QHBoxLayout(m_banner);
    bannerLayout->setContentsMargins(10, 6, 10, 6);
    m_bannerLabel = makeLabel(QString());
    m_bannerLabel->setObjectName(QStringLiteral("errorText"));
    QPushButton *restartBtn = new QPushButton(QStringLiteral("Restart Engine"));
    QPushButton *terminalBtn = new QPushButton(QStringLiteral("Terminal Fallback"));
    QPushButton *hideBtn = new QPushButton(QStringLiteral("Hide"));
    connect(restartBtn, &QPushButton::clicked, this, &MainWindow::restartEngine);
    connect(terminalBtn, &QPushButton::clicked, this, &MainWindow::terminalFallback);
    connect(hideBtn, &QPushButton::clicked, this, [this]() { hideBanner(); });
    bannerLayout->addWidget(m_bannerLabel, 1);
    bannerLayout->addWidget(restartBtn);
    bannerLayout->addWidget(terminalBtn);
    bannerLayout->addWidget(hideBtn);
    m_banner->setVisible(false);
    layout->addWidget(m_banner);

    // ---- Minimal breadcrumb header: backend / model + context meter ----
    QFrame *header = new QFrame(column);
    header->setObjectName(QStringLiteral("headerBar"));
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(14, 6, 10, 6);
    headerLayout->setSpacing(8);

    m_breadcrumbLabel = makeLabel(QStringLiteral("ollama / …"), QStringLiteral("breadcrumb"));
    m_breadcrumbLabel->setWordWrap(false);
    m_breadcrumbLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    headerLayout->addWidget(m_breadcrumbLabel, 1);

    m_ollamaVersionLabel = makeLabel(QStringLiteral("Unknown: Unable to determine Ollama version"),
                                    QStringLiteral("ollamaVersionLabel"));
    m_ollamaVersionLabel->setWordWrap(false);
    headerLayout->addWidget(m_ollamaVersionLabel);

    m_contextLabel = makeLabel(QStringLiteral("—"), QStringLiteral("contextLabel"));
    m_contextLabel->setWordWrap(false);
    headerLayout->addWidget(m_contextLabel);

    m_contextBar = new QProgressBar(header);
    m_contextBar->setObjectName(QStringLiteral("contextBar"));
    m_contextBar->setRange(0, 100);
    m_contextBar->setValue(0);
    m_contextBar->setFixedWidth(86);
    m_contextBar->setTextVisible(false);
    headerLayout->addWidget(m_contextBar);

    m_refreshButton = new QPushButton(QStringLiteral("⟳"), header);
    m_refreshButton->setObjectName(QStringLiteral("iconButton"));
    m_refreshButton->setFixedSize(28, 24);
    m_refreshButton->setToolTip(QStringLiteral("Refresh status and session from the engine"));
    m_refreshButton->setCursor(Qt::PointingHandCursor);
    headerLayout->addWidget(m_refreshButton);
    layout->addWidget(header);

    // ---- Chat scroll area ----
    m_scroll = new QScrollArea(column);
    m_scroll->setObjectName(QStringLiteral("chatScroll"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QPalette sp = m_scroll->palette();
    sp.setColor(QPalette::Window, QColor(QStringLiteral("#1E1E1E")));
    sp.setColor(QPalette::Base, QColor(QStringLiteral("#1E1E1E")));
    m_scroll->setPalette(sp);
    m_scroll->viewport()->setAutoFillBackground(true);

    m_chatContainer = new QWidget(m_scroll);
    m_chatContainer->setObjectName(QStringLiteral("chatCanvas"));
    m_chatContainer->setAutoFillBackground(true);
    QPalette cp = m_chatContainer->palette();
    cp.setColor(QPalette::Window, QColor(QStringLiteral("#1E1E1E")));
    cp.setColor(QPalette::Base, QColor(QStringLiteral("#1E1E1E")));
    cp.setColor(QPalette::Text, QColor(QStringLiteral("#E8E8E8")));
    m_chatContainer->setPalette(cp);
    m_chatLayout = new QVBoxLayout(m_chatContainer);
    m_chatLayout->setContentsMargins(16, 14, 16, 14);
    m_chatLayout->setSpacing(10);
    m_chatLayout->addStretch(1);
    m_scroll->setWidget(m_chatContainer);
    // Never allow sideways scrolling of the chat, even if a child briefly
    // reports a wider size hint while the layout is updating.
    if (QScrollBar *hbar = m_scroll->horizontalScrollBar()) {
        connect(hbar, &QScrollBar::rangeChanged, this, [hbar](int, int max) {
            if (max > 0)
                hbar->setValue(0);
        });
        connect(hbar, &QScrollBar::valueChanged, this, [this](int value) {
            if (value != 0 && m_scroll && m_scroll->horizontalScrollBar()
                && m_scroll->horizontalScrollBar()->maximum() > 0)
                m_scroll->horizontalScrollBar()->setValue(0);
        });
    }
    m_chatArea = new QWidget(column);
    m_chatArea->setObjectName(QStringLiteral("chatArea"));
    auto *chatAreaLayout = new QVBoxLayout(m_chatArea);
    chatAreaLayout->setContentsMargins(0, 0, 0, 0);
    chatAreaLayout->setSpacing(0);
    chatAreaLayout->addWidget(m_scroll, 1);

    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(0, 0, 8, 4);
    bottomRow->addStretch(1);
    m_bottomButton = new QPushButton(column);
    m_bottomButton->setIcon(QIcon(QStringLiteral(":/icons/actions/down.svg")));
    m_bottomButton->setToolTip(QStringLiteral("Scroll to bottom"));
    m_bottomButton->setAccessibleName(QStringLiteral("Scroll to bottom"));
    m_bottomButton->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    m_bottomButton->setObjectName(QStringLiteral("bottomButton"));
    m_bottomButton->setCursor(Qt::PointingHandCursor);
    m_bottomButton->setVisible(false);
    connect(m_bottomButton, &QPushButton::clicked, this, [this]() {
        m_stickToBottom = true;
        if (m_scroll && m_scroll->verticalScrollBar())
            m_scroll->verticalScrollBar()->setValue(m_scroll->verticalScrollBar()->maximum());
        updateScrollButtonVisibility();
    });
    bottomRow->addWidget(m_bottomButton);
    chatAreaLayout->addLayout(bottomRow);

    // ---- Approval panel (pending tool changes) ----
    m_approvalPanel = new QFrame(column);
    m_approvalPanel->setObjectName(QStringLiteral("approvalCard"));
    m_approvalLayout = new QVBoxLayout(m_approvalPanel);
    m_approvalLayout->setContentsMargins(10, 6, 10, 6);
    m_approvalLayout->setSpacing(4);
    m_approvalPanel->setVisible(false);

    // ---- Composer ----
    m_composer = new QFrame(column);
    QFrame *composer = m_composer;
    composer->setObjectName(QStringLiteral("composerBar"));
    auto *composerLayout = new QVBoxLayout(composer);
    composerLayout->setContentsMargins(10, 8, 10, 8);
    composerLayout->setSpacing(6);
    if (m_approvalPanel) {
        m_approvalPanel->setParent(composer);
        composerLayout->addWidget(m_approvalPanel);
    }

    m_viewingBar = new QFrame(composer);
    m_viewingBar->setObjectName(QStringLiteral("viewingBar"));
    auto *viewRow = new QHBoxLayout(m_viewingBar);
    viewRow->setContentsMargins(8, 4, 8, 4);
    m_viewingLabel = makeLabel(QString(), QStringLiteral("warningText"));
    m_viewingNewChatButton = new QPushButton(QStringLiteral("New Chat"), m_viewingBar);
    m_viewingNewChatButton->setObjectName(QStringLiteral("primaryButton"));
    m_viewingNewChatButton->setCursor(Qt::PointingHandCursor);
    viewRow->addWidget(m_viewingLabel, 1);
    viewRow->addWidget(m_viewingNewChatButton);
    m_viewingBar->setVisible(false);
    composerLayout->addWidget(m_viewingBar);

    // Toggles sit above the input. Thinking / Tools hide when the model
    // does not support them; Writes is always available.
    auto *toggleRow = new QHBoxLayout;
    toggleRow->setSpacing(6);
    m_thinkingToggle = makeToggle(QStringLiteral("Thinking"));
    m_thinkingToggle->setIcon(coloredIcon(QStringLiteral(":/icons/actions/thinking.svg"), QColor(QStringLiteral("#A0A0A0"))));
    m_thinkingToggle->setToolTip(QStringLiteral("Toggle model thinking (sent with POST /config)"));
    m_toolsToggle = makeToggle(QStringLiteral("Tools"));
    m_toolsToggle->setIcon(coloredIcon(QStringLiteral(":/icons/actions/tools.svg"), QColor(QStringLiteral("#A0A0A0"))));
    m_toolsToggle->setToolTip(QStringLiteral("Toggle tool calling (sent with POST /config)"));
    m_writesToggle = makeToggle(QStringLiteral("Writes"));
    m_writesToggle->setIcon(coloredIcon(QStringLiteral(":/icons/actions/writes.svg"), QColor(QStringLiteral("#A0A0A0"))));
    m_writesToggle->setToolTip(QStringLiteral("Allow file writes (sent with POST /config)"));
    connect(m_toolsToggle, &QPushButton::toggled, this, [this](bool on) {
        m_toolsToggle->setIcon(coloredIcon(QStringLiteral(":/icons/actions/tools.svg"), on ? QColor(QStringLiteral("#E8E8E8")) : QColor(QStringLiteral("#A0A0A0"))));
    });
    connect(m_writesToggle, &QPushButton::toggled, this, [this](bool on) {
        m_writesToggle->setIcon(coloredIcon(QStringLiteral(":/icons/actions/writes.svg"), on ? QColor(QStringLiteral("#E8E8E8")) : QColor(QStringLiteral("#A0A0A0"))));
    });
    connect(m_thinkingToggle, &QPushButton::toggled, this, [this](bool on) {
        m_thinkingToggle->setIcon(coloredIcon(QStringLiteral(":/icons/actions/thinking.svg"), on ? QColor(QStringLiteral("#E8E8E8")) : QColor(QStringLiteral("#A0A0A0"))));
    });
    toggleRow->addWidget(m_thinkingToggle);
    toggleRow->addWidget(m_toolsToggle);
    toggleRow->addWidget(m_writesToggle);
    toggleRow->addStretch(1);
    m_attachButton = new QPushButton();
    m_attachButton->setIcon(QIcon(QStringLiteral(":/icons/actions/attach.svg")));
    m_attachButton->setToolTip(QStringLiteral("Attach a file path to the message"));
    m_attachButton->setCursor(Qt::PointingHandCursor);
    m_attachButton->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    toggleRow->addWidget(m_attachButton);
    composerLayout->addLayout(toggleRow);

    m_editBar = new QFrame(composer);
    m_editBar->setObjectName(QStringLiteral("editBar"));
    auto *editBarLayout = new QHBoxLayout(m_editBar);
    editBarLayout->setContentsMargins(8, 4, 8, 4);
    editBarLayout->setSpacing(6);
    QLabel *editLabel = makeLabel(QStringLiteral("Editing prompt..."), QStringLiteral("warningText"));
    editLabel->setWordWrap(false);
    editBarLayout->addWidget(editLabel);
    editBarLayout->addStretch(1);
    QPushButton *    editSaveBtn = new QPushButton(m_editBar);
    editSaveBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/save.svg")));
    editSaveBtn->setText(QStringLiteral("Save"));
    editSaveBtn->setObjectName(QStringLiteral("editSaveButton"));
    editSaveBtn->setCursor(Qt::PointingHandCursor);
    QPushButton *    editCancelBtn = new QPushButton(m_editBar);
    editCancelBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/cancel.svg")));
    editCancelBtn->setText(QStringLiteral("Cancel"));
    editCancelBtn->setObjectName(QStringLiteral("editCancelButton"));
    editCancelBtn->setCursor(Qt::PointingHandCursor);
    connect(editSaveBtn, &QPushButton::clicked, this, [this]() {
        applyEdit();
    });
    connect(editCancelBtn, &QPushButton::clicked, this, [this]() {
        exitEditMode(false);
    });
    editBarLayout->addWidget(editSaveBtn);
    editBarLayout->addWidget(editCancelBtn);
    m_editBar->setVisible(false);
    composerLayout->addWidget(m_editBar);

    m_attachmentBar = new QScrollArea(composer);
    m_attachmentBar->setObjectName(QStringLiteral("attachmentBar"));
    m_attachmentBar->setFrameShape(QFrame::NoFrame);
    m_attachmentBar->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_attachmentBar->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_attachmentBar->setWidgetResizable(false);
    m_attachmentBar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_attachmentBar->setFixedHeight(34);
    m_attachmentBar->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_attachmentBar->setStyleSheet(QStringLiteral("QScrollArea { background:transparent; border:none; }"));
    m_attachmentStrip = new QWidget(m_attachmentBar);
    m_attachmentStrip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_attachmentStrip->setMinimumHeight(24);
    m_attachmentLayout = new QHBoxLayout(m_attachmentStrip);
    m_attachmentLayout->setContentsMargins(0, 0, 0, 0);
    m_attachmentLayout->setSpacing(6);
    m_attachmentBar->setWidget(m_attachmentStrip);
    m_attachmentBar->setVisible(false);
    composerLayout->addWidget(m_attachmentBar);

    m_input = new QPlainTextEdit(composer);
    m_input->setObjectName(QStringLiteral("composerInput"));
    m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
    {
        const int ls = QFontMetrics(m_input->font()).lineSpacing();
        m_input->setMinimumHeight(qMax(40, 2 * ls + 8));
    }
    m_input->setMaximumHeight(100000);
    m_input->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_input->setTabChangesFocus(true);
    m_input->setAcceptDrops(true);
    applyTextPalette(m_input, QColor(QStringLiteral("#2A2A2A")));
    composerLayout->addWidget(m_input);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);
    m_composerHint = makeLabel(QStringLiteral("Enter to send · Shift+Enter for a new line"), QStringLiteral("muted"));
    m_composerHint->setWordWrap(false);
    actionRow->addWidget(m_composerHint);
    actionRow->addStretch(1);

    m_sendButton = new QPushButton(composer);
    m_sendButton->setIcon(QIcon(QStringLiteral(":/icons/actions/send.svg")));
    m_sendButton->setText(QStringLiteral("Send"));
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    m_sendButton->setMinimumWidth(96);
    m_sendButton->setCursor(Qt::PointingHandCursor);
    actionRow->addWidget(m_sendButton);
    composerLayout->addLayout(actionRow);

    m_chatArea->setMinimumHeight(120);
    m_chatArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_lowerSplitter = new ClampingSplitter(Qt::Vertical, column);
    m_lowerSplitter->setMainWindow(this);
    m_lowerSplitter->setObjectName(QStringLiteral("lowerSplitter"));
    m_lowerSplitter->setHandleWidth(6);
    m_lowerSplitter->setChildrenCollapsible(false);
    m_lowerSplitter->addWidget(m_composer);
    m_lowerSplitter->addWidget(buildConsolePanel());
    m_lowerSplitter->setStretchFactor(0, 0);
    m_lowerSplitter->setStretchFactor(1, 0);
    m_lowerSplitter->setSizes({120, 230});

    m_centerSplitter = new ClampingSplitter(Qt::Vertical, column);
    m_centerSplitter->setMainWindow(this);
    m_centerSplitter->setObjectName(QStringLiteral("centerSplitter"));
    m_centerSplitter->setHandleWidth(6);
    m_centerSplitter->setChildrenCollapsible(false);
    m_centerSplitter->addWidget(m_chatArea);
    m_centerSplitter->addWidget(m_lowerSplitter);
    m_centerSplitter->setStretchFactor(0, 1);
    m_centerSplitter->setStretchFactor(1, 0);
    m_centerSplitter->setSizes({620, 350});

    layout->addWidget(m_centerSplitter, 1);
    return column;
}

QWidget *MainWindow::buildConsolePanel()
{
    m_consolePanel = new QFrame(this);
    m_consolePanel->setObjectName(QStringLiteral("consolePanel"));
    auto *layout = new QVBoxLayout(m_consolePanel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    QFrame *header = new QFrame(m_consolePanel);
    header->setObjectName(QStringLiteral("panelHeader"));
    auto *headLayout = new QHBoxLayout(header);
    headLayout->setContentsMargins(10, 3, 8, 3);
    headLayout->setSpacing(8);
    QLabel *consoleTitle = makeLabel(QStringLiteral("CONSOLE"), QStringLiteral("sectionTitle"));
    consoleTitle->setWordWrap(false);
    QLabel *consoleSub = makeLabel(QStringLiteral("ollama-tui commands and API events"),
                                   QStringLiteral("muted"));
    consoleSub->setWordWrap(false);
    headLayout->addWidget(consoleTitle);
    headLayout->addWidget(consoleSub);
    headLayout->addStretch(1);
    m_clearConsoleButton = new QPushButton(QStringLiteral("Clear"), header);
    m_clearConsoleButton->setObjectName(QStringLiteral("smallButton"));
    m_clearConsoleButton->setCursor(Qt::PointingHandCursor);
    headLayout->addWidget(m_clearConsoleButton);
    m_collapseConsoleButton = new QPushButton(QStringLiteral("▾"), header);
    m_collapseConsoleButton->setObjectName(QStringLiteral("smallButton"));
    m_collapseConsoleButton->setFixedWidth(24);
    m_collapseConsoleButton->setToolTip(QStringLiteral("Hide the console panel"));
    m_collapseConsoleButton->setCursor(Qt::PointingHandCursor);
    headLayout->addWidget(m_collapseConsoleButton);
    layout->addWidget(header);

    // (approval panel moved to the chat column for visibility)

    m_console = new ConsoleView(m_consolePanel);
    {
        const int ls = QFontMetrics(m_console->font()).lineSpacing();
        m_console->setMinimumHeight(qMax(40, 2 * ls + 4));
    }
    m_console->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    layout->addWidget(m_console, 1);

    QFrame *inputBar = new QFrame(m_consolePanel);
    inputBar->setObjectName(QStringLiteral("consoleInputBar"));
    auto *inLayout = new QHBoxLayout(inputBar);
    inLayout->setContentsMargins(8, 4, 8, 6);
    inLayout->setSpacing(6);
    QLabel *prompt = makeLabel(QStringLiteral(":"), QStringLiteral("consolePrompt"));
    prompt->setWordWrap(false);
    inLayout->addWidget(prompt);
    m_consoleInput = new QLineEdit(inputBar);
    m_consoleInput->setObjectName(QStringLiteral("consoleInput"));
    m_consoleInput->setPlaceholderText(QStringLiteral("command — try :help, :status, :writes on, :set temp 0.7"));
    QPalette ip = m_consoleInput->palette();
    ip.setColor(QPalette::Base, QColor(QStringLiteral("#1E1E1E")));
    ip.setColor(QPalette::Text, QColor(QStringLiteral("#E8E8E8")));
    ip.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#6A6A6A")));
    m_consoleInput->setPalette(ip);
    m_consoleInput->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    connect(m_consoleInput, &QLineEdit::returnPressed, this, &MainWindow::sendConsoleCommand);
    inLayout->addWidget(m_consoleInput, 1);
    layout->addWidget(inputBar);
    m_consolePanel->setMinimumHeight(96);
    return m_consolePanel;
}
// ---- Engine process ----------------------------------------------------

QString MainWindow::engineBinary() const
{
    const QString found = QStandardPaths::findExecutable(QStringLiteral("ollama-tui"));
    if (!found.isEmpty())
        return found;
    return QStringLiteral("ollama-tui");
}

QString MainWindow::terminalBinary() const
{
    const QStringList candidates = {QStringLiteral("xterm"), QStringLiteral("konsole"),
                                    QStringLiteral("gnome-terminal"), QStringLiteral("foot"),
                                    QStringLiteral("alacritty")};
    for (const QString &c : candidates) {
        const QString found = QStandardPaths::findExecutable(c);
        if (!found.isEmpty())
            return found;
    }
    return QString();
}

void MainWindow::startEngineProcess()
{
    if (m_engine->state() != QProcess::NotRunning)
        return;
    const QString bin = engineBinary();
    const QStringList args = {QStringLiteral("--api"),
                              QStringLiteral("--api-port"), QStringLiteral("11435")};
    logConsole(QStringLiteral("Starting engine: ") + bin + QStringLiteral(" --api --api-port 11435"),
               ConsoleView::Command);
    m_engine->start(bin, args);
    m_engineSpawnedByUs = true;
}

void MainWindow::startStatusPolling()
{
    m_waitingForEngine = true;
    m_pollAttempts = 0;
    if (!m_pollTimer->isActive())
        m_pollTimer->start();
    pollStatus();
}

void MainWindow::stopStatusPolling()
{
    m_waitingForEngine = false;
    m_pollTimer->stop();
}

void MainWindow::pollStatus()
{
    if (!m_waitingForEngine || m_waitingForNewAck)
        return;
    ++m_pollAttempts;
    m_client->fetchStatus();
    if (m_pollAttempts > 40) {
        stopStatusPolling();
        showBanner(QStringLiteral("Engine is not responding on ") + kBaseUrl +
                   QStringLiteral(". Start it with “ollama-tui --api --api-port 11435”, then press Restart Engine."));
    }
}

void MainWindow::restartEngine()
{
    hideBanner();
    if (m_engine->state() != QProcess::NotRunning) {
        m_engine->terminate();
        m_engineSpawnedByUs = false; // do not restart on our own terminate
    }
    startEngineProcess();
    startStatusPolling();
}

void MainWindow::terminalFallback()
{
    const QString term = terminalBinary();
    if (term.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("No terminal found"),
                                 QStringLiteral("No terminal program was found. "
                                                "Start “ollama-tui” in your own terminal instead."));
        return;
    }
    const QString bin = engineBinary();
    const QStringList args = term.contains(QStringLiteral("gnome-terminal"))
                                 ? QStringList{QStringLiteral("--"), bin}
                                 : QStringList{QStringLiteral("-e"), bin};
    QProcess::startDetached(term, args);
    logConsole(QStringLiteral("Launched terminal fallback with ") + bin, ConsoleView::Info);
}

// ---- Status helpers ----------------------------------------------------

bool MainWindow::statusBool(const QJsonObject &obj, const QString &key, bool fallback) const
{
    return obj.contains(key) ? obj.value(key).toBool() : fallback;
}

QString MainWindow::statusString(const QJsonObject &obj, const QStringList &keys) const
{
    for (const QString &key : keys) {
        const QString v = obj.value(key).toString();
        if (!v.isEmpty())
            return v;
    }
    return QString();
}

QStringList MainWindow::modelListFor(const QString &backend) const
{
    return m_modelsByBackend.value(backend);
}

QJsonObject MainWindow::readTuiConfig() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (dir.isEmpty())
        return QJsonObject();
    QFile f(dir + QStringLiteral("/ollama-tui/config.json"));
    if (!f.open(QIODevice::ReadOnly))
        return QJsonObject();
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isObject() ? doc.object() : QJsonObject();
}

namespace {
constexpr double kCharsPerToken = 4.0;
}

double MainWindow::localTranscriptTokens() const
{
    double chars = 0.0;
    for (const SavedMessage &m : m_chatMessages)
        chars += m.content.size() + m.thinking.size() + m.context.size();
    return chars / kCharsPerToken;
}

double MainWindow::localStreamTokens() const
{
    if (!m_currentCard || m_currentCard->finished)
        return 0.0;
    return (m_currentCard->text.size() + m_currentCard->thinkingText.size()) / kCharsPerToken;
}

double MainWindow::localDraftTokens() const
{
    if (!m_input)
        return 0.0;
    double chars = m_input->toPlainText().size();
    for (const PendingAttachment &a : m_pendingAttachments) {
        if (a.isImage) {
            // Image token counts depend on the model. One small placeholder
            // keeps staged images visible in the estimate without counting
            // the base64 payload as text.
            chars += 1024.0;
        } else if (!a.text.isEmpty()) {
            chars += a.text.size();
        } else {
            chars += qMax<qint64>(0, a.size);
        }
    }
    return chars / kCharsPerToken;
}

void MainWindow::scheduleContextUpdate()
{
    if (m_ctxDraftTimer)
        m_ctxDraftTimer->start();
    else
        refreshContextMeter(false);
}

void MainWindow::updateContextMeter(const QJsonObject &status)
{
    // Real engine values replace local estimates. A missing or zero limit means
    // "unknown / model default", never 0 / 0.
    double limit = 0.0;
    bool hasLimit = false;
    for (const QString &key : {QStringLiteral("context_limit"), QStringLiteral("context_window")}) {
        if (status.contains(key) && status.value(key).isDouble()) {
            limit = status.value(key).toDouble();
            hasLimit = true;
            if (limit > 0)
                break;
        }
    }
    m_ctxLimit = (hasLimit && limit > 0.0) ? limit : 0.0;

    if (status.contains(QStringLiteral("context_tokens"))
        && status.value(QStringLiteral("context_tokens")).isDouble()) {
        m_ctxHasReal = true;
        m_ctxRealUsed = qMax(0.0, status.value(QStringLiteral("context_tokens")).toDouble());
        m_ctxRealBaseline = localTranscriptTokens() + localStreamTokens();
    } else {
        m_ctxHasReal = false;
    }
    refreshContextMeter(false);
}

void MainWindow::refreshContextMeter(bool resetReal)
{
    if (!m_contextBar || !m_contextLabel || !m_ctxUsageLabel)
        return;
    if (resetReal) {
        m_ctxHasReal = false;
        m_ctxRealUsed = 0.0;
        m_ctxRealBaseline = 0.0;
    }

    const double localBase = localTranscriptTokens() + localStreamTokens();
    const double draft = localDraftTokens();
    double used = 0.0;
    bool estimate = false;
    if (m_ctxHasReal) {
        // Real engine count is the base. Add only what arrived since it was
        // reported (streaming tokens, draft text, staged attachments).
        const double delta = qMax(0.0, localBase - m_ctxRealBaseline) + draft;
        used = m_ctxRealUsed + delta;
        estimate = delta > 0.0001;
    } else {
        used = localBase + draft;
        estimate = used > 0.0001;
    }
    used = qMax(0.0, used);
    const int usedRounded = qRound(used);
    const QString approx = estimate ? QStringLiteral("~") : QString();

    int pct = 0;
    bool knownLimit = m_ctxLimit > 0.0;
    if (knownLimit) {
        pct = qBound(0, int(std::lround(used * 100.0 / m_ctxLimit)), 100);
        m_contextBar->setValue(pct);
        m_contextLabel->setText(QStringLiteral("%1%2 / %3 (%4%)")
                                    .arg(approx).arg(usedRounded).arg(qRound(m_ctxLimit)).arg(pct));
        m_ctxUsageLabel->setText(QStringLiteral("Context: %1%2 / %3 tokens (%4%)")
                                     .arg(approx).arg(usedRounded).arg(qRound(m_ctxLimit)).arg(pct));
    } else {
        m_contextBar->setValue(0);
        if (usedRounded > 0) {
            m_contextLabel->setText(QStringLiteral("%1%2 tokens · limit unknown")
                                        .arg(approx).arg(usedRounded));
            m_ctxUsageLabel->setText(QStringLiteral("Context: %1%2 tokens (limit unknown)")
                                         .arg(approx).arg(usedRounded));
        } else {
            m_contextLabel->setText(QStringLiteral("context size unknown"));
            m_ctxUsageLabel->setText(QStringLiteral("Context: context size unknown"));
        }
    }

    QString level = QStringLiteral("normal");
    if (knownLimit && pct >= 95)
        level = QStringLiteral("critical");
    else if (knownLimit && pct >= 80)
        level = QStringLiteral("warning");
    if (m_contextBar->property("level").toString() != level) {
        m_contextBar->setProperty("level", level);
        repolish(m_contextBar);
    }
}


void MainWindow::updateModelInfoLabels()
{
    m_modelBackendLabel->setText(QStringLiteral("Backend: ") +
                                 (m_backend.isEmpty() ? QStringLiteral("—") : m_backend));
    m_modelNameLabel->setText(QStringLiteral("Model: ") +
                              (m_model.isEmpty() ? QStringLiteral("—") : m_model));
    m_breadcrumbLabel->setText((m_backend.isEmpty() ? QStringLiteral("ollama") : m_backend)
                               + QStringLiteral("  /  ")
                               + (m_model.isEmpty() ? QStringLiteral("…") : m_model));

    QStringList lines;
    const double used = m_lastStatus.value(QStringLiteral("context_tokens")).toDouble(0);
    const double limit = m_lastStatus.value(QStringLiteral("context_limit")).toDouble(
        m_lastStatus.value(QStringLiteral("context_window")).toDouble(0));
    if (limit > 0)
        lines << QStringLiteral("Context: ~%1 / %2 tokens").arg(qRound(used)).arg(qRound(limit));
    lines << QStringLiteral("API: ") + kBaseUrl;
    const int count = m_modelsByBackend.value(m_backend).size();
    lines << QStringLiteral("Models listed: %1").arg(count);
    m_modelInfoLabel->setText(lines.join(QLatin1Char('\n')));
}

void MainWindow::updateCapabilityBadges()
{
    auto setBadge = [](QLabel *l, bool on) {
        const QString name = on ? QStringLiteral("badgeOn") : QStringLiteral("badgeOff");
        if (l->objectName() != name) {
            l->setObjectName(name);
            repolish(l);
        }
    };
    setBadge(m_capCompletion, m_supportsCompletion);
    setBadge(m_capTools, m_capsKnown ? m_supportsTools : true);
    setBadge(m_capThinking, m_capsKnown ? m_supportsThinking : true);
    setBadge(m_capVision, m_supportsVision);
}

void MainWindow::applyCapsFromModelInfo(const CloudModel &info)
{
    m_capsKnown = true;
    m_supportsCompletion = true;
    m_supportsThinking = info.thinking;
    m_supportsTools = info.tools;
    m_supportsVision = info.vision;
    if (!m_supportsTools) {
        m_tools = false;
        m_writes = false;
    } else if (!m_hasWritesPreference) {
        m_writesPreference = m_writes;
        m_hasWritesPreference = true;
    }
}

void MainWindow::applyStatus(const QJsonObject &status)
{
    m_lastStatus = status;
    const int mc = status.value(QStringLiteral("messages")).toInt(-1);
    if (mc >= 0)
        m_backendMsgCount = mc;
    const QString prevBackend = m_backend;
    const QString prevModel = m_model;

    const QString backend = statusString(status, {QStringLiteral("backend")});
    if (!backend.isEmpty())
        m_backend = backend.toLower();
    const QString model = statusString(status, {QStringLiteral("model"), QStringLiteral("model_name")});
    if (!model.isEmpty())
        m_model = model;
    const bool modelChanged = (prevModel != m_model) || (prevBackend != m_backend);
    if (modelChanged) {
        m_capsKnown = false;
        m_capsCheckedModel.clear();
    }

    m_thinking = statusBool(status, QStringLiteral("thinking"), m_thinking);
    m_tools = statusBool(status, QStringLiteral("tools"), m_tools);
    m_writes = statusBool(status, QStringLiteral("writes"), m_writes);

    // Server-provided model lists (optional extension; cached per backend).
    const QJsonObject modelsObj = status.value(QStringLiteral("models")).toObject();
    for (auto it = modelsObj.begin(); it != modelsObj.end(); ++it) {
        QStringList list;
        for (const QJsonValue &v : it.value().toArray()) {
            const QString n = v.toString();
            if (!n.isEmpty())
                list.append(n);
        }
        if (!list.isEmpty())
            m_modelsByBackend.insert(it.key().toLower(), list);
    }
    const QJsonArray avail = status.value(QStringLiteral("available_models")).toArray();
    if (!avail.isEmpty()) {
        QStringList list;
        for (const QJsonValue &v : avail) {
            const QString n = v.toString();
            if (!n.isEmpty())
                list.append(n);
        }
        if (!m_backend.isEmpty())
            m_modelsByBackend.insert(m_backend, list);
    }

    const bool generating = statusBool(status, QStringLiteral("generating"), false);
    // Our own stream is authoritative: a stale status can still say
    // "generating" right after /cancel or when another client is busy.
    if (generating && !m_generating && (m_sending || m_client->isGenerating()))
        setGeneratingUi(true);
    else if (!generating && m_generating && !m_client->isGenerating() && !m_sending)
        setGeneratingUi(false);

    // Combo boxes reflect engine state (signals blocked: no config loop).
    {
        QSignalBlocker block(m_backendCombo);
        const int bIdx = m_backendCombo->findText(m_backend);
        if (bIdx >= 0)
            m_backendCombo->setCurrentIndex(bIdx);
    }
    QStringList modelList = modelListFor(m_backend);
    if (!m_model.isEmpty() && !modelList.contains(m_model) && m_backend == QStringLiteral("ollama"))
        modelList.prepend(m_model);
    updateModelCombo(modelList, m_model);

    // Model list for Ollama comes straight from the local daemon.
    if (m_backend == QStringLiteral("ollama") && !m_tagsFetched) {
        m_tagsFetched = true;
        m_client->fetchOllamaTags();
    }

    // Capabilities (thinking / tools / vision). Status fields win; otherwise
    // ask Ollama's /api/show or use the cloud model metadata. Unknown means
    // both toggles stay visible so the user can still control the engine.
    const bool statusHadCaps = status.contains(QStringLiteral("supports_thinking"))
                               || status.contains(QStringLiteral("supports_tools"))
                               || status.contains(QStringLiteral("capabilities"));
    if (statusHadCaps)
        applyCapabilitiesFromStatus(status);
    const QString cloudKey = m_backend + QLatin1Char('|') + m_model;
    if (m_backend == QStringLiteral("ollama") && !m_model.isEmpty()) {
        if (m_capsCheckedModel != m_model) {
            m_capsCheckedModel = m_model;
            if (!m_capsKnown) {
                if (!statusHadCaps) {
                    m_supportsThinking = true;
                    m_supportsTools = true;
                }
                m_client->fetchModelCapabilities(m_model);
            }
        }
    } else if (m_backend != QStringLiteral("ollama") && !m_model.isEmpty()) {
        if (m_cloudModelIndex.contains(cloudKey)) {
            applyCapsFromModelInfo(m_cloudModelIndex.value(cloudKey));
        } else if (!statusHadCaps) {
            if (modelChanged) {
                m_capsKnown = false;
                m_supportsThinking = true;
                m_supportsTools = true;
                m_supportsVision = false;
            }
        }
    } else if (!statusHadCaps) {
        m_capsKnown = false;
        m_supportsThinking = true;
        m_supportsTools = true;
        m_supportsVision = false;
    }

    {
        QSignalBlocker b1(m_thinkingToggle);
        QSignalBlocker b2(m_toolsToggle);
        QSignalBlocker b3(m_writesToggle);
        m_thinkingToggle->setChecked(m_supportsThinking && m_thinking);
        m_toolsToggle->setChecked(m_supportsTools && m_tools);
        if (m_supportsTools) {
            if (!m_hasWritesPreference)
                m_writesPreference = m_writes;
            m_hasWritesPreference = true;
            m_writesToggle->setChecked(m_writesPreference);
        } else {
            m_writesToggle->setChecked(false);
        }
    }
    if (!m_supportsTools) {
        m_tools = false;
        m_writes = false;
    } else {
        m_writes = m_hasWritesPreference ? m_writesPreference : m_writes;
    }
    updateComposerToggles();
    updateCapabilityBadges();
    updateModelInfoLabels();
    updateApiKeyUi();

    loadSettingsFromStatus(status);
    updateContextMeter(status);

    if (!m_engineReadyLogged || prevBackend != m_backend || prevModel != m_model) {
        logConsole(QStringLiteral("Engine ready: backend=%1 model=%2 generating=%3")
                       .arg(m_backend.isEmpty() ? QStringLiteral("?") : m_backend,
                            m_model.isEmpty() ? QStringLiteral("?") : m_model,
                            generating ? QStringLiteral("yes") : QStringLiteral("no")),
                   ConsoleView::Info);
        m_engineReadyLogged = true;
    }
}

void MainWindow::onStatusReceived(const QJsonObject &status)
{
    stopStatusPolling();
    hideBanner();

    // Compatibility: a bare {"status":"ok"} is an acknowledgement, not status.
    if (status.value(QStringLiteral("status")).toString() == QStringLiteral("ok")
        && !status.contains(QStringLiteral("backend"))) {
        return;
    }

    applyStatus(status);

    if (m_consoleStatusPending) {
        m_consoleStatusPending = false;
        logConsoleStatus(status);
    }

    if (m_waitingForNewAck || !m_viewingSavedId.isEmpty())
        return;
    if (!m_sessionLoaded || (m_pendingSessionSave && !m_client->isGenerating()))
        m_client->fetchSession();
}

void MainWindow::onConfigReceived(const QJsonObject &config)
{
    m_modelFixPending = false;
    if (config.value(QStringLiteral("status")).toString() == QStringLiteral("ok")
        && !config.contains(QStringLiteral("backend"))) {
        logConsole(QStringLiteral("Config acknowledged."), ConsoleView::Info);
        if (m_settingsSavePending) {
            m_settingsSavePending = false;
            m_pendingSettings = QJsonObject();
            showSettingsFeedback(QStringLiteral("The engine acknowledged /config but returned no settings."), false);
        }
        return;
    }

    const QString prevBackend = m_backend;
    applyStatus(config);
    logConsole(QStringLiteral("[config] backend=%1 model=%2 thinking=%3 tools=%4 writes=%5")
                   .arg(m_backend, m_model,
                        m_thinking ? QStringLiteral("on") : QStringLiteral("off"),
                        m_tools ? QStringLiteral("on") : QStringLiteral("off"),
                        m_writes ? QStringLiteral("on") : QStringLiteral("off")),
               ConsoleView::Command);

    if (m_backend != prevBackend || (m_backend != QStringLiteral("ollama")
                                     && modelListFor(m_backend).isEmpty()))
        refreshModelListForBackend(false);
    ensureModelForBackend();

    if (m_settingsSavePending) {
        const bool hasSettings = config.contains(QStringLiteral("settings"))
                                 || config.contains(QStringLiteral("temperature"))
                                 || config.contains(QStringLiteral("top_p"))
                                 || config.contains(QStringLiteral("top_k"))
                                 || config.contains(QStringLiteral("system"));
        const QJsonObject settingsObj = config.value(QStringLiteral("settings")).toObject();
        QStringList problems;

        // Per-field results from newer engines.
        if (config.contains(QStringLiteral("settings_result"))) {
            const QJsonObject res = config.value(QStringLiteral("settings_result")).toObject();
            for (auto it = res.begin(); it != res.end(); ++it) {
                const QString status = it.value().isString() ? it.value().toString()
                                                           : it.value().toObject().value(QStringLiteral("status")).toString();
                if (status != QStringLiteral("applied") && status != QStringLiteral("ok")
                    && status != QStringLiteral("saved")) {
                    QString reason = it.value().toObject().value(QStringLiteral("reason")).toString();
                    if (reason.isEmpty())
                        reason = status.isEmpty() ? QStringLiteral("ignored") : status;
                    problems.append(QStringLiteral("%1: %2").arg(it.key(), reason));
                }
            }
        }
        if (config.contains(QStringLiteral("ignored_settings"))) {
            for (const QJsonValue &v : config.value(QStringLiteral("ignored_settings")).toArray())
                problems.append(v.toString());
        }
        if (config.contains(QStringLiteral("rejected_settings"))) {
            for (const QJsonValue &v : config.value(QStringLiteral("rejected_settings")).toArray())
                problems.append(v.toString());
        }

        // Fallback: compare pending fields against the response.
        if (problems.isEmpty() && hasSettings) {
            for (auto it = m_pendingSettings.begin(); it != m_pendingSettings.end(); ++it) {
                const QString key = it.key();
                QJsonValue got = settingsObj.contains(key) ? settingsObj.value(key) : config.value(key);
                const QJsonValue want = it.value();
                bool same = false;
                if (want.isString() && got.isString()) {
                    same = got.toString() == want.toString();
                } else if (want.isDouble() && got.isDouble()) {
                    same = std::fabs(got.toDouble() - want.toDouble()) < 0.0001;
                } else if (want.isDouble() && got.isNull()) {
                    same = false;
                }
                if (!same)
                    problems.append(key);
            }
        }

        m_settingsSavePending = false;
        m_pendingSettings = QJsonObject();
        if (!hasSettings) {
            showSettingsFeedback(
                QStringLiteral("Settings not saved: this engine does not support settings fields. "
                               "Update ollama-tui to a version with /config settings support."),
                false);
            logConsole(QStringLiteral("✗ Settings not confirmed: engine lacks settings support."), ConsoleView::Error);
        } else if (problems.isEmpty()) {
            showSettingsFeedback(QStringLiteral("Saved"), true);
            logConsole(QStringLiteral("✓ Settings saved and confirmed by the engine."), ConsoleView::Success);
        } else {
            showSettingsFeedback(
                QStringLiteral("Not saved: %1").arg(problems.join(QStringLiteral(", "))), false);
            logConsole(QStringLiteral("✗ Settings not applied: ") + problems.join(QStringLiteral(", ")),
                       ConsoleView::Error);
        }
    }
    if (!m_sessionLoaded)
        m_client->fetchStatus();
}

void MainWindow::applyCapabilitiesFromStatus(const QJsonObject &status)
{
    bool known = false;
    bool thinkingOk = m_supportsThinking;
    bool toolsOk = m_supportsTools;
    if (status.contains(QStringLiteral("supports_thinking"))) {
        thinkingOk = status.value(QStringLiteral("supports_thinking")).toBool();
        known = true;
    }
    if (status.contains(QStringLiteral("supports_tools"))) {
        toolsOk = status.value(QStringLiteral("supports_tools")).toBool();
        known = true;
    }
    if (status.contains(QStringLiteral("supports_vision"))) {
        m_supportsVision = status.value(QStringLiteral("supports_vision")).toBool();
        known = true;
    }
    if (status.value(QStringLiteral("capabilities")).isArray()) {
        thinkingOk = false;
        toolsOk = false;
        m_supportsVision = false;
        for (const QJsonValue &v : status.value(QStringLiteral("capabilities")).toArray()) {
            const QString c = v.toString().toLower();
            if (c.contains(QStringLiteral("think")))
                thinkingOk = true;
            if (c.contains(QStringLiteral("tool")))
                toolsOk = true;
            if (c.contains(QStringLiteral("vision")))
                m_supportsVision = true;
        }
        known = true;
    }
    if (known) {
        m_supportsThinking = thinkingOk;
        m_supportsTools = toolsOk;
        m_capsKnown = true;
    }
}

void MainWindow::onModelCapabilitiesReceived(const QString &model, const QStringList &capabilities)
{
    if (m_consoleShowModel == model) {
        m_consoleShowModel.clear();
        m_console->appendLine(QStringLiteral("✓ Model: %1").arg(model), ConsoleView::Success);
        m_console->appendLine(QStringLiteral("  Abilities: %1")
                                  .arg(capabilities.isEmpty() ? QStringLiteral("(none reported)")
                                                              : capabilities.join(QStringLiteral(", "))),
                              ConsoleView::Output);
    }
    if (model != m_model)
        return;
    m_capsKnown = true;
    m_supportsCompletion = capabilityListed(capabilities, QStringLiteral("completion")) || capabilities.isEmpty();
    m_supportsThinking = capabilityListed(capabilities, QStringLiteral("thinking"));
    m_supportsTools = capabilityListed(capabilities, QStringLiteral("tools"));
    m_supportsVision = capabilityListed(capabilities, QStringLiteral("vision"));
    logConsole(QStringLiteral("Capabilities for %1: %2")
                   .arg(model, capabilities.isEmpty() ? QStringLiteral("(none reported)")
                                                      : capabilities.join(QStringLiteral(", "))),
               ConsoleView::Info);
    if (!m_supportsThinking) {
        QSignalBlocker b(m_thinkingToggle);
        m_thinkingToggle->setChecked(false);
    }
    if (!m_supportsTools) {
        QSignalBlocker b(m_toolsToggle);
        m_toolsToggle->setChecked(false);
        QSignalBlocker bw(m_writesToggle);
        m_writesToggle->setChecked(false);
        m_tools = false;
        m_writes = false;
    } else {
        if (!m_hasWritesPreference) {
            m_writesPreference = m_writes;
            m_hasWritesPreference = true;
        }
        QSignalBlocker bw(m_writesToggle);
        m_writesToggle->setChecked(m_writesPreference);
    }
    updateComposerToggles();
    updateCapabilityBadges();
}

void MainWindow::onOllamaPsReceived(const QJsonArray &models)
{
    if (models.isEmpty()) {
        m_console->appendLine(QStringLiteral("No model is loaded in memory."), ConsoleView::Output);
        return;
    }
    m_console->appendLine(QStringLiteral("%1 model(s) loaded:").arg(models.size()), ConsoleView::Output);
    for (const QJsonValue &v : models) {
        const QJsonObject o = v.toObject();
        const QString name = o.value(QStringLiteral("name")).toString();
        const double size = o.value(QStringLiteral("size")).toDouble(0);
        const double vram = o.value(QStringLiteral("size_vram")).toDouble(0);
        QString where = QStringLiteral("CPU");
        if (size > 0 && vram > 0)
            where = QStringLiteral("%1% in GPU memory").arg(int(vram / size * 100.0));
        m_console->appendLine(QStringLiteral("  %1  %2 GB  %3")
                                  .arg(name).arg(size / 1e9, 0, 'f', 1).arg(where),
                              ConsoleView::Output);
    }
}

void MainWindow::onCloudModelsReceived(const QString &backend, const QList<CloudModel> &models)
{
    m_cloudModels.insert(backend, models);
    QStringList ids;
    for (const CloudModel &m : models) {
        if (m.id.isEmpty())
            continue;
        ids.append(m.id);
        m_cloudModelIndex.insert(backend + QLatin1Char('|') + m.id, m);
    }
    if (!ids.isEmpty() && m_modelsByBackend.value(backend) != ids)
        m_modelsByBackend.insert(backend, ids);
    logConsole(QStringLiteral("Fetched %1 model(s) for %2.").arg(ids.size()).arg(backend), ConsoleView::Muted);

    if (backend == m_backend) {
        if (!ids.isEmpty())
            updateModelCombo(ids, m_model);
        const QString key = backend + QLatin1Char('|') + m_model;
        if (m_cloudModelIndex.contains(key) && !m_generating && !m_sending) {
            applyCapsFromModelInfo(m_cloudModelIndex.value(key));
            {
                QSignalBlocker b1(m_thinkingToggle);
                QSignalBlocker b2(m_toolsToggle);
                QSignalBlocker b3(m_writesToggle);
                m_thinkingToggle->setChecked(m_supportsThinking && m_thinking);
                m_toolsToggle->setChecked(m_supportsTools && m_tools);
                if (m_supportsTools) {
                    if (!m_hasWritesPreference) { m_writesPreference = m_writes; m_hasWritesPreference = true; }
                    m_writesToggle->setChecked(m_writesPreference);
                } else {
                    m_writesToggle->setChecked(false);
                }
            }
            updateComposerToggles();
            updateCapabilityBadges();
        }
        ensureModelForBackend();
        updateModelInfoLabels();
    }
    if (m_consoleModelsPending && backend == m_backend) {
        m_consoleModelsPending = false;
        printConsoleModels();
    }
}

void MainWindow::onCloudModelsFailed(const QString &backend, const QString &message)
{
    logConsole(QStringLiteral("✗ Could not fetch the %1 model list: %2").arg(backend, message),
               ConsoleView::Error);
    if (m_consoleModelsPending && backend == m_backend) {
        m_consoleModelsPending = false;
        m_console->appendLine(QStringLiteral("✗ Could not fetch models: ") + message, ConsoleView::Error);
    }
    if (backend == m_backend && m_backend != QStringLiteral("ollama")) {
        m_console->appendLine(QStringLiteral("Showing the current model only. Use Refresh models to try again."),
                              ConsoleView::Muted);
    }
}

static bool ollamaVersionLess(const QString &a, const QString &b)
{
    const QVersionNumber va = QVersionNumber::fromString(a.trimmed().remove(QChar('v'), Qt::CaseInsensitive));
    const QVersionNumber vb = QVersionNumber::fromString(b.trimmed().remove(QChar('v'), Qt::CaseInsensitive));
    return va < vb;
}

void MainWindow::setOllamaServerUrl(const QString &url)
{
    QString s = url.trimmed();
    if (s.isEmpty())
        s = m_ollamaServerUrl;
    if (!s.contains(QStringLiteral("://")))
        s = QStringLiteral("http://") + s;
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    if (s.isEmpty())
        return;

    const QString minVersion = m_ollamaVersionInfo.minimumVersion;
    m_ollamaServerUrl = s;
    m_client->setOllamaBaseUrl(s);
    if (m_monitorPage) {
        // MonitorPage keeps its own copy; recreate is avoided here.
    }

    m_ollamaVersionInfo = OllamaVersionInfo();
    m_ollamaVersionInfo.minimumVersion = minVersion;
    updateOllamaVersionLabel();
    refreshOllamaVersion();
}

void MainWindow::setMinimumOllamaVersion(const QString &version)
{
    m_ollamaVersionInfo.minimumVersion = version.trimmed();
    if (m_ollamaVersionLabel)
        updateOllamaVersionLabel();
}

void MainWindow::refreshOllamaVersion()
{
    if (m_ollamaVersionPending)
        return;
    m_ollamaVersionPending = true;
    if (m_ollamaVersionLabel && m_ollamaVersionInfo.version.isEmpty()
        && m_ollamaVersionInfo.error.isEmpty()) {
        m_ollamaVersionLabel->setText(QStringLiteral("Unknown: Unable to determine Ollama version"));
    }
    m_client->fetchOllamaVersion();
}

void MainWindow::updateOllamaVersionStatus()
{
    if (m_ollamaVersionInfo.version.trimmed().isEmpty()) {
        if (m_ollamaVersionInfo.status == OllamaCompatibilityStatus::Disconnected
            || m_ollamaVersionInfo.status == OllamaCompatibilityStatus::Unknown) {
            return;
        }
        m_ollamaVersionInfo.status = OllamaCompatibilityStatus::Unknown;
        return;
    }

    const QString minimum = m_ollamaVersionInfo.minimumVersion.trimmed();
    if (minimum.isEmpty()) {
        m_ollamaVersionInfo.status = OllamaCompatibilityStatus::Compatible;
        return;
    }
    if (ollamaVersionLess(m_ollamaVersionInfo.version, minimum))
        m_ollamaVersionInfo.status = OllamaCompatibilityStatus::Incompatible;
    else
        m_ollamaVersionInfo.status = OllamaCompatibilityStatus::Compatible;
}

void MainWindow::updateOllamaVersionLabel()
{
    if (!m_ollamaVersionLabel)
        return;

    QString text;
    switch (m_ollamaVersionInfo.status) {
    case OllamaCompatibilityStatus::Compatible:
        text = QStringLiteral("Connected: Ollama %1").arg(m_ollamaVersionInfo.version);
        break;
    case OllamaCompatibilityStatus::Incompatible:
        text = QStringLiteral("Incompatible: Ollama version below minimum requirement");
        break;
    case OllamaCompatibilityStatus::Disconnected:
        text = QStringLiteral("Disconnected: Ollama server unavailable");
        break;
    case OllamaCompatibilityStatus::Unknown:
    default:
        text = QStringLiteral("Unknown: Unable to determine Ollama version");
        break;
    }
    m_ollamaVersionLabel->setText(text);

    QStringList lines;
    lines << QStringLiteral("Ollama server: %1").arg(m_ollamaServerUrl);
    lines << QStringLiteral("Version: %1").arg(m_ollamaVersionInfo.version.isEmpty()
                                                  ? QStringLiteral("unknown")
                                                  : m_ollamaVersionInfo.version);
    lines << QStringLiteral("Minimum supported: %1").arg(m_ollamaVersionInfo.minimumVersion.isEmpty()
                                                          ? QStringLiteral("not configured")
                                                          : m_ollamaVersionInfo.minimumVersion);
    QString statusText;
    switch (m_ollamaVersionInfo.status) {
    case OllamaCompatibilityStatus::Compatible: statusText = QStringLiteral("compatible"); break;
    case OllamaCompatibilityStatus::Incompatible: statusText = QStringLiteral("incompatible"); break;
    case OllamaCompatibilityStatus::Disconnected: statusText = QStringLiteral("disconnected"); break;
    default: statusText = QStringLiteral("unknown"); break;
    }
    lines << QStringLiteral("Status: %1").arg(statusText);
    if (m_ollamaVersionInfo.lastSuccessfulCheck.isValid())
        lines << QStringLiteral("Last successful check: %1").arg(m_ollamaVersionInfo.lastSuccessfulCheck.toString(Qt::ISODate));
    if (!m_ollamaVersionInfo.error.isEmpty())
        lines << QStringLiteral("Error: %1").arg(m_ollamaVersionInfo.error);
    m_ollamaVersionLabel->setToolTip(lines.join(QStringLiteral("\n")));
}

void MainWindow::onOllamaVersionReceived(const OllamaVersionInfo &info)
{
    m_ollamaVersionPending = false;
    if (!info.version.trimmed().isEmpty()) {
        m_ollamaVersionInfo.version = info.version.trimmed();
        m_ollamaVersionInfo.error.clear();
        m_ollamaVersionInfo.lastSuccessfulCheck = info.lastSuccessfulCheck.isValid()
                                                  ? info.lastSuccessfulCheck
                                                  : QDateTime::currentDateTime();
        m_ollamaVersionInfo.status = info.status;
        updateOllamaVersionStatus();
    } else {
        m_ollamaVersionInfo.version.clear();
        m_ollamaVersionInfo.error = info.error;
        m_ollamaVersionInfo.status = info.status;
    }
    updateOllamaVersionLabel();
}

void MainWindow::onOllamaVersionFailed(const QString &message)
{
    m_ollamaVersionPending = false;
    m_ollamaVersionInfo.version.clear();
    m_ollamaVersionInfo.error = message;
    const QString lower = message.toLower();
    if (lower.contains(QStringLiteral("invalid json")) || lower.contains(QStringLiteral("missing")))
        m_ollamaVersionInfo.status = OllamaCompatibilityStatus::Unknown;
    else
        m_ollamaVersionInfo.status = OllamaCompatibilityStatus::Disconnected;
    updateOllamaVersionLabel();
    QTimer::singleShot(5000, this, [this]() {
        if (!m_ollamaVersionPending)
            refreshOllamaVersion();
    });
}

void MainWindow::loadSettingsFromStatus(const QJsonObject &status)
{
    if (m_loadingSettings)
        return;
    const QJsonObject s = status.value(QStringLiteral("settings")).toObject();
    const bool nested = !s.isEmpty();
    auto readString = [&](const QStringList &keys) -> QString {
        for (const QString &k : keys) {
            if (s.contains(k) && s.value(k).isString())
                return s.value(k).toString();
            if (!nested && status.contains(k) && status.value(k).isString())
                return status.value(k).toString();
        }
        return QString();
    };
    auto readNumber = [&](const QStringList &keys, bool &found) -> double {
        found = false;
        for (const QString &k : keys) {
            if (s.contains(k) && s.value(k).isDouble()) {
                found = true;
                return s.value(k).toDouble();
            }
            if (!nested && k != QStringLiteral("context_tokens") && k != QStringLiteral("num_ctx")
                && status.contains(k) && status.value(k).isDouble()) {
                found = true;
                return status.value(k).toDouble();
            }
            if (!nested && k == QStringLiteral("num_ctx") && status.contains(k)
                && status.value(k).isDouble()) {
                found = true;
                return status.value(k).toDouble();
            }
        }
        return 0.0;
    };

    bool anyLoaded = false;
    m_loadingSettings = true;
    if (nested || status.contains(QStringLiteral("system")) || status.contains(QStringLiteral("system_prompt"))) {
        const QString sys = readString({QStringLiteral("system"), QStringLiteral("system_prompt")});
        if (m_systemEdit->toPlainText() != sys)
            m_systemEdit->setPlainText(sys);
        anyLoaded = true;
    }
    bool found = false;
    double v = readNumber({QStringLiteral("temperature")}, found);
    if (found) {
        m_tempSlider->setValue(qBound(0, int(std::lround(qBound(0.0, v, 2.0) * 100.0)), 200));
        m_tempTouched = true;
        anyLoaded = true;
    } else {
        m_tempTouched = false;
    }
    v = readNumber({QStringLiteral("top_p")}, found);
    if (found) {
        m_topPSlider->setValue(qBound(0, int(std::lround(qBound(0.0, v, 1.0) * 100.0)), 100));
        m_topPTouched = true;
        anyLoaded = true;
    } else {
        m_topPTouched = false;
    }
    v = readNumber({QStringLiteral("top_k")}, found);
    if (found) {
        m_topKSlider->setValue(qBound(1, int(std::lround(v)), 999));
        m_topKTouched = true;
        anyLoaded = true;
    } else {
        m_topKTouched = false;
    }
    v = readNumber({QStringLiteral("context_tokens"), QStringLiteral("context_window_setting"),
                    QStringLiteral("num_ctx")}, found);
    if (found) {
        if (v >= 512)
            m_contextEdit->setText(QString::number(qRound(v)));
        else
            m_contextEdit->clear();
        anyLoaded = true;
    }
    m_loadingSettings = false;
    updateSettingValueLabels();
    if (!anyLoaded && !m_settingsSavePending && m_settingsFeedback && !m_settingsFeedback->isVisible()) {
        m_settingsFeedback->setText(QStringLiteral("The engine reports no settings yet; showing defaults. "
                                                   "Saving will show whether it accepted them."));
        m_settingsFeedback->setObjectName(QStringLiteral("muted"));
        repolish(m_settingsFeedback);
        m_settingsFeedback->setVisible(true);
    }
}

void MainWindow::updateSettingValueLabels()
{
    if (!m_tempValue)
        return;
    m_tempValue->setText(m_tempTouched ? QString::number(m_tempSlider->value() / 100.0, 'f', 2)
                                       : QStringLiteral("engine default"));
    m_topPValue->setText(m_topPTouched ? QString::number(m_topPSlider->value() / 100.0, 'f', 2)
                                       : QStringLiteral("engine default"));
    m_topKValue->setText(m_topKTouched ? QString::number(m_topKSlider->value())
                                       : QStringLiteral("engine default"));
}

QJsonObject MainWindow::buildSettingsBody() const
{
    QJsonObject body;
    body.insert(QStringLiteral("system"), m_systemEdit->toPlainText());
    if (m_tempTouched)
        body.insert(QStringLiteral("temperature"), m_tempSlider->value() / 100.0);
    if (m_topPTouched)
        body.insert(QStringLiteral("top_p"), m_topPSlider->value() / 100.0);
    if (m_topKTouched)
        body.insert(QStringLiteral("top_k"), m_topKSlider->value());
    const QString ctx = m_contextEdit->text().trimmed();
    body.insert(QStringLiteral("context_tokens"), ctx.isEmpty() ? 0 : ctx.toInt());
    return body;
}

void MainWindow::showSettingsFeedback(const QString &text, bool ok)
{
    m_settingsFeedback->setText(text);
    m_settingsFeedback->setObjectName(ok ? QStringLiteral("success") : QStringLiteral("errorText"));
    repolish(m_settingsFeedback);
    m_settingsFeedback->setVisible(true);
}

void MainWindow::resetSettingsToDefaults()
{
    m_loadingSettings = true;
    if (m_systemEdit)
        m_systemEdit->clear();
    if (m_tempSlider)
        m_tempSlider->setValue(70);
    if (m_topPSlider)
        m_topPSlider->setValue(90);
    if (m_topKSlider)
        m_topKSlider->setValue(40);
    m_tempTouched = true;
    m_topPTouched = true;
    m_topKTouched = true;
    if (m_contextEdit)
        m_contextEdit->clear();
    m_loadingSettings = false;
    updateSettingValueLabels();
    if (m_settingsFeedback)
        showSettingsFeedback(QStringLiteral("Defaults restored. Save to apply."), true);
}

void MainWindow::startReplay(const QStringList &prompts, const std::function<void()> &then)
{
    m_replaySnapshot.messages = m_chatMessages;
    m_replaySnapshot.currentSavedId = m_currentSavedId;
    m_replaySnapshot.viewingSavedId = m_viewingSavedId;
    m_replayAbort = false;
    m_replayPrompts = prompts;
    m_replayIndex = 0;
    m_replayThen = then;
    m_pendingReplayStart = true;
    m_pendingReplaySync = true;
    m_waitingForNewAck = true;
    m_client->postNewChat();
}

void MainWindow::pushSessionToEngine(const QList<SavedMessage> &messages, const QJsonObject &settings,
                                     const std::function<void()> &then)
{
    m_sessionLoadPending = true;
    m_sessionLoadThen = then;
    m_client->postSessionLoad(savedMessagesToJson(messages), settings);
}

void MainWindow::rewindEngineToMessages(const QList<SavedMessage> &messages, const std::function<void()> &then)
{
    m_chatMessages = messages;
    refreshContextMeter(true);
    pushSessionToEngine(messages, currentSessionSettings(), then);
}

void MainWindow::saveSettingsFromUi()
{
    if (m_generating || m_sending) {
        showSettingsFeedback(QStringLiteral("Wait for the current reply to finish before saving settings."), false);
        return;
    }
    const QString ctx = m_contextEdit->text().trimmed();
    if (!ctx.isEmpty()) {
        bool okNum = false;
        const int val = ctx.toInt(&okNum);
        if (!okNum || val < 512) {
            showSettingsFeedback(QStringLiteral("Context tokens must be a whole number of 512 or more, or blank."), false);
            return;
        }
    }
    m_pendingSettings = buildSettingsBody();
    m_settingsSavePending = true;
    showSettingsFeedback(QStringLiteral("Saving settings…"), true);
    logConsole(QStringLiteral("Saving settings via POST /config ..."), ConsoleView::Command);
    m_client->postConfig(m_pendingSettings);
}

void MainWindow::updateComposerToggles()
{
    // Conditional toggles: hide what the active model cannot do.
    m_thinkingToggle->setVisible(m_supportsThinking);
    m_toolsToggle->setVisible(m_supportsTools);
    const bool toolsOn = m_toolsToggle->isChecked();
    m_writesToggle->setVisible(m_supportsTools);
    m_thinkingToggle->setToolTip(m_supportsThinking
                                     ? QStringLiteral("Toggle model thinking (POST /config)")
                                     : QStringLiteral("This model does not support thinking."));
    m_toolsToggle->setToolTip(m_supportsTools
                                  ? QStringLiteral("Toggle tool calling (POST /config)")
                                  : QStringLiteral("This model does not support tool calling."));
    if (m_supportsTools) {
        QSignalBlocker b(m_writesToggle);
        m_writesToggle->setChecked(m_hasWritesPreference ? m_writesPreference : m_writes);
    }
}
// ---- Models, backends ---------------------------------------------------

void MainWindow::updateModelCombo(const QStringList &models, const QString &current)
{
    QStringList wanted;
    for (const QString &m : models) {
        if (!m.isEmpty() && !wanted.contains(m))
            wanted.append(m);
    }
    if (!current.isEmpty() && !wanted.contains(current) && m_backend == QStringLiteral("ollama"))
        wanted.prepend(current);
    if (wanted.isEmpty())
        return;

    QStringList existing;
    for (int i = 0; i < m_modelCombo->count(); ++i)
        existing.append(m_modelCombo->itemText(i));
    if (existing == wanted) {
        const int idx = m_modelCombo->findText(current);
        if (idx >= 0 && idx != m_modelCombo->currentIndex()) {
            QSignalBlocker block(m_modelCombo);
            m_modelCombo->setCurrentIndex(idx);
        }
        return;
    }

    QSignalBlocker block(m_modelCombo);
    m_modelCombo->clear();
    m_modelCombo->addItems(wanted);
    const int idx = m_modelCombo->findText(current);
    if (idx >= 0)
        m_modelCombo->setCurrentIndex(idx);
}

void MainWindow::refreshModelListForBackend(bool forceRemote)
{
    if (m_backend == QStringLiteral("ollama")) {
        m_tagsFetched = true;
        m_client->fetchOllamaTags();
    } else {
        const QStringList list = m_modelsByBackend.value(m_backend);
        if (list.isEmpty() || forceRemote)
            m_client->fetchCloudModels(m_backend);
    }
    QStringList list = m_modelsByBackend.value(m_backend);
    if (m_backend == QStringLiteral("ollama") && !m_model.isEmpty() && !list.contains(m_model))
        list.prepend(m_model);
    if (!list.isEmpty())
        updateModelCombo(list, m_model);
}

bool MainWindow::hasApiKey(const QString &backend) const
{
    const QString b = backend.toLower();
    if (b == QStringLiteral("openrouter")) {
        if (!qEnvironmentVariable("OPENROUTER_API_KEY").isEmpty())
            return true;
        return !readTuiConfig().value(QStringLiteral("openrouter_key")).toString().isEmpty();
    }
    if (b == QStringLiteral("openai")) {
        if (!qEnvironmentVariable("OPENAI_API_KEY").isEmpty())
            return true;
        return !readTuiConfig().value(QStringLiteral("openai_key")).toString().isEmpty();
    }
    return true;
}

void MainWindow::writeApiKeyToConfig(const QString &backend, const QString &key, const QString &baseUrl)
{
    const QString b = backend.toLower();
    QJsonObject cfg = readTuiConfig();
    if (b == QStringLiteral("openrouter"))
        cfg.insert(QStringLiteral("openrouter_key"), key);
    else if (b == QStringLiteral("openai")) {
        cfg.insert(QStringLiteral("openai_key"), key);
        if (!baseUrl.trimmed().isEmpty())
            cfg.insert(QStringLiteral("openai_base_url"), baseUrl.trimmed());
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir + QStringLiteral("/ollama-tui"));
    QFile f(dir + QStringLiteral("/ollama-tui/config.json"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    f.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    f.close();
}

void MainWindow::updateApiKeyUi()
{
    if (!m_apiKeySection)
        return;
    const bool cloud = (m_backend == QStringLiteral("openrouter") || m_backend == QStringLiteral("openai"));
    m_apiKeySection->setVisible(cloud);
    if (!cloud)
        return;
    const bool configured = hasApiKey(m_backend);
    if (m_apiKeyStatusLabel) {
        m_apiKeyStatusLabel->setText(configured ? QStringLiteral("API key: configured")
                                                : QStringLiteral("API key: not configured"));
        m_apiKeyStatusLabel->setObjectName(configured ? QStringLiteral("success") : QStringLiteral("muted"));
        repolish(m_apiKeyStatusLabel);
    }
    if (m_apiKeyBaseEdit)
        m_apiKeyBaseEdit->setVisible(m_backend == QStringLiteral("openai"));
    // Do not pre-fill the key (masked) for safety; show placeholder.
    if (m_apiKeyEdit)
        m_apiKeyEdit->clear();
}

void MainWindow::onSaveApiKey()
{
    if (!m_apiKeyEdit)
        return;
    const QString key = m_apiKeyEdit->text().trimmed();
    if (key.isEmpty()) {
        showSettingsFeedback(QStringLiteral("API key is empty."), false);
        return;
    }
    const QString base = m_apiKeyBaseEdit ? m_apiKeyBaseEdit->text().trimmed() : QString();
    // Persist locally so fetchCloudModels() can read it.
    writeApiKeyToConfig(m_backend, key, base);
    // Notify the daemon via POST /config (no key echo in console).
    QJsonObject body;
    if (m_backend == QStringLiteral("openrouter"))
        body.insert(QStringLiteral("openrouter_key"), key);
    else
        body.insert(QStringLiteral("openai_key"), key);
    if (!base.isEmpty())
        body.insert(QStringLiteral("openai_base_url"), base);
    m_client->postConfig(body);
    logConsole(QStringLiteral("API key saved for ") + m_backend + QStringLiteral("."), ConsoleView::Success);
    showSettingsFeedback(QStringLiteral("API key saved."), true);
    m_apiKeyEdit->clear();
    updateApiKeyUi();
    refreshModelListForBackend(false);
}

void MainWindow::onChooseWorkingDirectory()
{
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Choose working directory"),
                                                          m_workingDirLabel ? m_workingDirLabel->text() : QDir::homePath());
    if (dir.isEmpty())
        return;
    if (m_workingDirLabel)
        m_workingDirLabel->setText(dir);
    QJsonObject body;
    body.insert(QStringLiteral("working_dir"), dir);
    m_client->postConfig(body);
    logConsole(QStringLiteral("Working directory set to ") + dir, ConsoleView::Info);
}

void MainWindow::enterEditMode(const QString &text, QFrame *bubble)
{
    if (replayActive())
        return;
    m_editMode = true;
    m_editingBubble = bubble;
    if (m_input) {
        m_input->clear();
        m_input->setPlainText(text);
    }
    if (m_input)
        m_input->setPlaceholderText(QStringLiteral("Editing prompt..."));
    if (m_editBar)
        m_editBar->setVisible(true);
    if (m_input)
        m_input->setFocus();
}

void MainWindow::applyEdit()
{
    if (replayActive() || !m_editMode)
        return;
    int editedIndex = -1;
    for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
        if (m_bubbles.at(i).frame == m_editingBubble) {
            editedIndex = i;
            break;
        }
    }
    if (editedIndex >= 0 && editedIndex + 1 < static_cast<int>(m_bubbles.size())) {
        const auto reply = QMessageBox::question(this, QStringLiteral("Edit prompt"),
                                                QStringLiteral("This will discard later messages. Continue?"),
                                                QMessageBox::Yes | QMessageBox::No);
        if (reply != QMessageBox::Yes) {
            exitEditMode(false);
            m_editingBubble.clear();
            return;
        }
    }
    pushUndoSnapshot();
    const QString prompt = m_input ? m_input->toPlainText().trimmed() : QString();
    if (prompt.isEmpty()) {
        exitEditMode(false);
        m_editingBubble.clear();
        return;
    }
    // Update the original user bubble in place.
    if (m_editingBubble) {
        for (QLabel *lbl : m_editingBubble->findChildren<QLabel *>(QStringLiteral("bubbleBody")))
            lbl->setText(prompt);
    }
    // Discard every message after the edited one.
    QSet<QFrame *> removedFrames;
    if (m_editingBubble) {
        int idx = -1;
        for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
            if (m_bubbles.at(i).frame == m_editingBubble) {
                idx = i;
                break;
            }
        }
        if (idx >= 0) {
                    for (int i = static_cast<int>(m_bubbles.size()) - 1; i > idx; --i) {
                QWidget *row = m_bubbles.at(i).frame ? m_bubbles.at(i).frame->parentWidget() : nullptr;
                if (row) {
                    row->setEnabled(false);
                    row->deleteLater();
                }
                if (m_bubbles.at(i).frame)
                    removedFrames.insert(m_bubbles.at(i).frame);
                m_bubbles.removeAt(i);
            }
            for (int i = static_cast<int>(m_cards.size()) - 1; i >= 0; --i) {
                if (removedFrames.contains(m_cards.at(i)->bubble))
                    m_cards.erase(m_cards.begin() + i);
            }
        }
    }
    if (m_currentCard && m_editingBubble && removedFrames.contains(m_currentCard->bubble))
        m_currentCard = nullptr;

    int keep = -1;
    if (m_editingBubble) {
        for (const BubbleRef &ref : m_bubbles) {
            if (ref.frame == m_editingBubble) {
                keep = ref.backendIndex;
                break;
            }
        }
    }
    m_lastUserPrompt = prompt;
    exitEditMode(true);

    // Rebuild the daemon context from the messages before the edited one,
    // then resend the edited prompt without adding a duplicate user bubble.
    int editIdx = -1;
    for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
        if (m_bubbles.at(i).frame == m_editingBubble) {
            editIdx = i;
            break;
        }
    }
    int editedBackendIndex = editIdx >= 0 ? m_bubbles.at(editIdx).backendIndex : -1;
    if (editedBackendIndex < 0)
        editedBackendIndex = editIdx;
    int prefixCount = editedBackendIndex >= 0 ? editedBackendIndex : 0;
    if (prefixCount > m_chatMessages.size())
        prefixCount = m_chatMessages.size();
    const QList<SavedMessage> prefix = m_chatMessages.mid(0, prefixCount);
    QJsonArray editedAttachments;
    if (prefixCount >= 0 && prefixCount < m_chatMessages.size())
        editedAttachments = m_chatMessages.at(prefixCount).attachments;
    if (editedAttachments.isEmpty()) {
        for (int i = prefixCount; i >= 0 && i < m_chatMessages.size(); --i) {
            if (i < 0)
                break;
            if (m_chatMessages.at(i).role == QStringLiteral("You")
                && !m_chatMessages.at(i).attachments.isEmpty()) {
                editedAttachments = m_chatMessages.at(i).attachments;
                break;
            }
        }
    }
    m_editingBubble.clear();

    // Rewind the engine to the messages before the edited one, then send the
    // edited prompt. One endpoint serves both resume and rewind.
    rewindEngineToMessages(prefix, [this, prompt, prefix, editedAttachments]() {
        saveCurrentSessionFromList(prefix);
        m_suppressUserBubble = true;
        if (m_input)
            m_input->setPlainText(prompt);
        stageAttachments(editedAttachments);
        sendCurrentMessage();
        m_client->fetchStatus();
    });
}

void MainWindow::exitEditMode(bool apply)
{
    if (!m_editMode)
        return;
    m_editMode = false;
    if (m_editBar)
        m_editBar->setVisible(false);
    if (m_input)
        m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
    if (!apply && m_input)
        m_input->clear();
}

void MainWindow::onClearApiKey()
{
    writeApiKeyToConfig(m_backend, QString(), QString());
    QJsonObject body;
    if (m_backend == QStringLiteral("openrouter"))
        body.insert(QStringLiteral("openrouter_key"), QString());
    else
        body.insert(QStringLiteral("openai_key"), QString());
    m_client->postConfig(body);
    logConsole(QStringLiteral("API key cleared for ") + m_backend + QStringLiteral("."), ConsoleView::Info);
    showSettingsFeedback(QStringLiteral("API key cleared."), true);
    updateApiKeyUi();
}

void MainWindow::ensureModelForBackend()
{
    if (m_generating || m_sending || m_modelFixPending)
        return;
    if (m_backend.isEmpty() || m_backend == QStringLiteral("ollama"))
        return;
    const QStringList list = m_modelsByBackend.value(m_backend);
    if (list.isEmpty())
        return;
    if (!m_model.isEmpty() && list.contains(m_model))
        return;
    m_modelFixPending = true;
    m_model = list.first();
    m_capsKnown = false;
    m_capsCheckedModel.clear();
    updateModelCombo(list, m_model);
    logConsole(QStringLiteral("Model set for %1: %2").arg(m_backend, m_model), ConsoleView::Info);
    QJsonObject body;
    body.insert(QStringLiteral("model"), m_model);
    m_client->postConfig(body);
}

void MainWindow::onOllamaTagsReceived(const QStringList &models)
{
    m_modelsByBackend.insert(QStringLiteral("ollama"), models);
    if (m_backend == QStringLiteral("ollama")) {
        if (!models.isEmpty() && (!models.contains(m_model) || m_model.isEmpty()
                                  || m_model == QStringLiteral("(none)"))) {
            // The active name is not a local model (for example it came from
            // a cloud backend): switch to the first local model.
            m_model = models.first();
            updateModelCombo(models, m_model);
            if (!m_generating && !m_sending && !m_modelFixPending) {
                m_modelFixPending = true;
                m_capsKnown = false;
                m_capsCheckedModel.clear();
                logConsole(QStringLiteral("Switching to local model ") + m_model, ConsoleView::Info);
                QJsonObject body;
                body.insert(QStringLiteral("model"), m_model);
                m_client->postConfig(body);
            }
        } else {
            QStringList list = models;
            if (!m_model.isEmpty() && !list.contains(m_model) && m_model != QStringLiteral("(none)"))
                list.prepend(m_model);
            if (!list.isEmpty())
                updateModelCombo(list, m_model);
        }
        logConsole(models.isEmpty() ? QStringLiteral("Ollama reported no local models.")
                                    : QStringLiteral("Ollama models: ") + models.join(QStringLiteral(", ")),
                   ConsoleView::Muted);
    }
    if (m_consoleModelsPending && m_backend == QStringLiteral("ollama")) {
        m_consoleModelsPending = false;
        printConsoleModels();
    }
}

// ---- Saved sessions ----------------------------------------------------

void MainWindow::loadSavedSessions()
{
    m_savedSessions.clear();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        return;
    QFile file(dir + QStringLiteral("/sessions.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    const QJsonArray arr = doc.array();
    bool migrated = false;
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        SavedSession s;
        s.id = o.value(QStringLiteral("id")).toString();
        s.name = o.value(QStringLiteral("name")).toString();
        s.createdAt = o.value(QStringLiteral("createdAt")).toString();
        s.updatedAt = o.value(QStringLiteral("updatedAt")).toString();
        s.schemaVersion = o.value(QStringLiteral("schemaVersion")).toInt(1);
        if (s.id.isEmpty())
            continue;
        if (s.name.isEmpty())
            s.name = QStringLiteral("Chat");
        if (s.createdAt.isEmpty())
            s.createdAt = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
        if (s.updatedAt.isEmpty())
            s.updatedAt = s.createdAt;
        if (s.schemaVersion < 2) {
            s.schemaVersion = 2;
            migrated = true;
        }
        for (const QJsonValue &mv : o.value(QStringLiteral("messages")).toArray()) {
            const QJsonObject mo = mv.toObject();
            SavedMessage m;
            m.role = mo.value(QStringLiteral("role")).toString();
            m.content = mo.value(QStringLiteral("content")).toString();
            m.thinking = mo.value(QStringLiteral("thinking")).toString();
            m.toolCalls = mo.value(QStringLiteral("tool_calls")).toArray();
            m.toolName = mo.value(QStringLiteral("tool_name")).toString();
            m.toolCallId = mo.value(QStringLiteral("tool_call_id")).toString();
            m.context = mo.value(QStringLiteral("context")).toString();
            const QJsonArray imgs = mo.value(QStringLiteral("images")).toArray();
            for (const QJsonValue &iv : imgs)
                m.images.append(iv.toString());
            m.attachments = mo.value(QStringLiteral("attachments")).toArray();
            // Normalise legacy attachment snapshots so chips/snapshots survive.
            {
                QJsonArray norm;
                for (const QJsonValue &av : m.attachments) {
                    QJsonObject ao = av.toObject();
                    if (!ao.contains(QStringLiteral("content"))) {
                        if (ao.value(QStringLiteral("isImage")).toBool(false)) {
                            if (ao.contains(QStringLiteral("base64")))
                                ao.insert(QStringLiteral("content"), ao.value(QStringLiteral("base64")).toString());
                        } else {
                            if (ao.contains(QStringLiteral("text")))
                                ao.insert(QStringLiteral("content"), ao.value(QStringLiteral("text")).toString());
                        }
                    }
                    if (!ao.contains(QStringLiteral("text")) && !ao.value(QStringLiteral("isImage")).toBool(false)
                        && ao.contains(QStringLiteral("content")))
                        ao.insert(QStringLiteral("text"), ao.value(QStringLiteral("content")).toString());
                    if (!ao.contains(QStringLiteral("base64")) && ao.value(QStringLiteral("isImage")).toBool(false)
                        && ao.contains(QStringLiteral("content")))
                        ao.insert(QStringLiteral("base64"), ao.value(QStringLiteral("content")).toString());
                    if (!ao.contains(QStringLiteral("extension")))
                        ao.insert(QStringLiteral("extension"), QFileInfo(ao.value(QStringLiteral("name")).toString()).suffix().toLower());
                    if (!ao.contains(QStringLiteral("language")))
                        ao.insert(QStringLiteral("language"), ao.value(QStringLiteral("extension")).toString());
                    ao.insert(QStringLiteral("readOnly"), true);
                    ao.insert(QStringLiteral("snapshot"), true);
                    norm.append(ao);
                }
                m.attachments = norm;
            }
            m.usage = mo.value(QStringLiteral("usage")).toString();
            m.elapsed = mo.value(QStringLiteral("elapsed")).toString();
            if (m.role == QStringLiteral("user") || m.role == QStringLiteral("You"))
                m.role = QStringLiteral("You");
            else if (m.role == QStringLiteral("assistant") || m.role == QStringLiteral("AI"))
                m.role = QStringLiteral("AI");
            else if (m.role == QStringLiteral("tool") || m.role == QStringLiteral("Tool"))
                m.role = QStringLiteral("Tool");
            else if (m.role.isEmpty() || m.role == QStringLiteral("system") || m.role == QStringLiteral("System"))
                m.role = QStringLiteral("System");
            if (m.content.isEmpty() && m.thinking.isEmpty() && m.toolCalls.isEmpty()
                && m.attachments.isEmpty() && m.images.isEmpty() && m.context.isEmpty())
                continue;
            s.messages.append(m);
        }
        const QJsonObject settings = o.value(QStringLiteral("settings")).toObject();
        if (!settings.isEmpty()) {
            s.systemPrompt = settings.value(QStringLiteral("system")).toString();
            s.model = settings.value(QStringLiteral("model")).toString();
            s.backend = settings.value(QStringLiteral("backend")).toString();
            s.temperature = settings.value(QStringLiteral("temperature")).toDouble(0.7);
            s.topP = settings.value(QStringLiteral("top_p")).toDouble(0.9);
            s.topK = settings.value(QStringLiteral("top_k")).toInt(40);
            s.contextTokens = settings.value(QStringLiteral("context_tokens")).toInt(0);
            s.thinking = settings.value(QStringLiteral("thinking")).toBool(false);
            s.tools = settings.value(QStringLiteral("tools")).toBool(false);
            s.writes = settings.value(QStringLiteral("writes")).toBool(false);
        }
        const QJsonObject stats = o.value(QStringLiteral("stats")).toObject();
        if (!stats.isEmpty()) {
            s.totalPromptTokens = stats.value(QStringLiteral("prompt_tokens")).toVariant().toLongLong();
            s.totalCompletionTokens = stats.value(QStringLiteral("completion_tokens")).toVariant().toLongLong();
            s.totalReplies = stats.value(QStringLiteral("replies")).toInt(0);
        }
        m_savedSessions.append(s);
    }
    sortSavedSessions();
    if (migrated)
        persistSavedSessions();
}

void MainWindow::sortSavedSessions()
{
    std::stable_sort(m_savedSessions.begin(), m_savedSessions.end(),
                     [](const SavedSession &a, const SavedSession &b) {
                         const QDateTime da = QDateTime::fromString(a.updatedAt, Qt::ISODate);
                         const QDateTime db = QDateTime::fromString(b.updatedAt, Qt::ISODate);
                         if (da.isValid() && db.isValid() && da != db)
                             return da > db;
                         if (da.isValid() != db.isValid())
                             return da.isValid();
                         return false; // keep the existing order for equal times
                     });
}

void MainWindow::persistSavedSessions() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    QJsonArray arr;
    for (const SavedSession &s : m_savedSessions) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), s.id);
        o.insert(QStringLiteral("name"), s.name);
        o.insert(QStringLiteral("createdAt"), s.createdAt);
        o.insert(QStringLiteral("updatedAt"), s.updatedAt);
        o.insert(QStringLiteral("schemaVersion"), s.schemaVersion);
        o.insert(QStringLiteral("messages"), savedMessagesToJson(s.messages));
        QJsonObject settings;
        settings.insert(QStringLiteral("system"), s.systemPrompt);
        settings.insert(QStringLiteral("model"), s.model);
        settings.insert(QStringLiteral("backend"), s.backend);
        settings.insert(QStringLiteral("temperature"), s.temperature);
        settings.insert(QStringLiteral("top_p"), s.topP);
        settings.insert(QStringLiteral("top_k"), s.topK);
        settings.insert(QStringLiteral("context_tokens"), s.contextTokens);
        settings.insert(QStringLiteral("thinking"), s.thinking);
        settings.insert(QStringLiteral("tools"), s.tools);
        settings.insert(QStringLiteral("writes"), s.writes);
        o.insert(QStringLiteral("settings"), settings);
        QJsonObject stats;
        stats.insert(QStringLiteral("prompt_tokens"), s.totalPromptTokens);
        stats.insert(QStringLiteral("completion_tokens"), s.totalCompletionTokens);
        stats.insert(QStringLiteral("replies"), s.totalReplies);
        o.insert(QStringLiteral("stats"), stats);
        arr.append(o);
    }
    // Write to a temporary file and rename it, so a crash cannot leave half a file.
    QSaveFile file(dir + QStringLiteral("/sessions.json"));
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    file.commit();
}

QString MainWindow::autoSessionName(const QList<SavedMessage> &messages) const
{
    QString first;
    for (const SavedMessage &m : messages) {
        if (m.role == QStringLiteral("You") && !m.content.trimmed().isEmpty()) {
            first = m.content.trimmed();
            break;
        }
    }
    first = first.simplified();
    if (first.size() > 46)
        first = first.left(45) + QStringLiteral("…");
    if (first.isEmpty())
        first = QStringLiteral("Chat");
    return first + QStringLiteral(" — ") + QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
}

bool MainWindow::saveCurrentSessionFromMessages(const QJsonArray &messages)
{
    QList<SavedMessage> list = sessionMessages(messages);
    // Keep attachment chips (and any local image data) that the engine does
    // not store as metadata.
    for (int i = 0; i < list.size() && i < m_chatMessages.size(); ++i) {
        if (list[i].attachments.isEmpty())
            list[i].attachments = m_chatMessages[i].attachments;
        if (list[i].images.isEmpty())
            list[i].images = m_chatMessages[i].images;
    }
    return saveCurrentSessionFromList(list);
}

bool MainWindow::saveCurrentSessionFromList(const QList<SavedMessage> &list)
{
    bool hasUser = false;
    bool hasAi = false;
    for (const SavedMessage &m : list) {
        if (m.role == QStringLiteral("You")
            && (!m.content.trimmed().isEmpty() || !m.attachments.isEmpty()
                || !m.images.isEmpty() || !m.context.trimmed().isEmpty()))
            hasUser = true;
        if (m.role == QStringLiteral("AI") && (!m.content.trimmed().isEmpty() || !m.thinking.trimmed().isEmpty()
                                                || !m.toolCalls.isEmpty()))
            hasAi = true;
    }
    if (!hasUser || !hasAi)
        return false;

    const QJsonObject settings = currentSessionSettings();
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    auto fill = [&](SavedSession &s) {
        s.messages = list;
        s.updatedAt = now;
        s.schemaVersion = 2;
        s.systemPrompt = settings.value(QStringLiteral("system")).toString();
        s.model = settings.value(QStringLiteral("model")).toString();
        s.backend = settings.value(QStringLiteral("backend")).toString();
        s.temperature = settings.value(QStringLiteral("temperature")).toDouble(0.7);
        s.topP = settings.value(QStringLiteral("top_p")).toDouble(0.9);
        s.topK = settings.value(QStringLiteral("top_k")).toInt(40);
        s.contextTokens = settings.value(QStringLiteral("context_tokens")).toInt(0);
        s.thinking = settings.value(QStringLiteral("thinking")).toBool(false);
        s.tools = settings.value(QStringLiteral("tools")).toBool(false);
        s.writes = settings.value(QStringLiteral("writes")).toBool(false);
        s.totalPromptTokens = m_totalPrompt;
        s.totalCompletionTokens = m_totalCompletion;
        s.totalReplies = m_totalReplies;
    };

    if (m_currentSavedId.isEmpty()) {
        SavedSession s;
        s.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        s.name = autoSessionName(list);
        s.createdAt = now;
        fill(s);
        m_savedSessions.append(s);
        m_currentSavedId = s.id;
        logConsole(QStringLiteral("Session saved: ") + s.name, ConsoleView::Info);
    } else {
        bool found = false;
        for (SavedSession &s : m_savedSessions) {
            if (s.id == m_currentSavedId) {
                fill(s);
                found = true;
                break;
            }
        }
        if (!found) {
            SavedSession s;
            s.id = m_currentSavedId;
            s.name = autoSessionName(list);
            s.createdAt = now;
            fill(s);
            m_savedSessions.append(s);
        }
        logConsole(QStringLiteral("Session updated: %1 messages").arg(list.size()), ConsoleView::Info);
    }
    sortSavedSessions();
    while (m_savedSessions.size() > 100)
        m_savedSessions.removeLast();
    persistSavedSessions();
    updateSessionList();
    m_ctxSessionLabel->setText(QStringLiteral("Session: current (%1 messages)").arg(list.size()));
    return true;
}

QJsonObject MainWindow::currentSessionSettings() const
{
    QJsonObject s;
    s.insert(QStringLiteral("system"), m_systemEdit ? m_systemEdit->toPlainText() : QString());
    s.insert(QStringLiteral("temperature"), m_tempSlider ? m_tempSlider->value() / 100.0 : 0.7);
    s.insert(QStringLiteral("top_p"), m_topPSlider ? m_topPSlider->value() / 100.0 : 0.9);
    s.insert(QStringLiteral("top_k"), m_topKSlider ? m_topKSlider->value() : 40);
    const QString ctx = m_contextEdit ? m_contextEdit->text().trimmed() : QString();
    s.insert(QStringLiteral("context_tokens"), ctx.isEmpty() ? 0 : ctx.toInt());
    s.insert(QStringLiteral("thinking"), m_thinking);
    s.insert(QStringLiteral("tools"), m_tools);
    s.insert(QStringLiteral("writes"), m_writes);
    s.insert(QStringLiteral("model"), m_model);
    s.insert(QStringLiteral("backend"), m_backend);
    return s;
}

void MainWindow::applySessionSettings(const SavedSession &session)
{
    const QString prevBackend = m_backend;
    const QString prevModel = m_model;

    QString backend = session.backend.trimmed().toLower();
    if (backend != QStringLiteral("ollama") && backend != QStringLiteral("openrouter")
        && backend != QStringLiteral("openai"))
        backend = m_backend;

    QString model = session.model.trimmed();
    if (!model.isEmpty()) {
        const QStringList list = m_modelsByBackend.value(backend);
        if (!list.isEmpty() && !list.contains(model)) {
            const QString fallback = m_model.isEmpty() ? list.first() : m_model;
            showBanner(QStringLiteral("Saved model “%1” is not available. Using “%2” instead.")
                           .arg(model, fallback));
            logConsole(QStringLiteral("Saved model not available: %1; using %2").arg(model, fallback),
                       ConsoleView::Warning);
            model = fallback;
        }
    }
    if (model.isEmpty())
        model = m_model;

    m_backend = backend;
    m_model = model;
    m_thinking = session.thinking;
    m_tools = session.tools;
    m_writes = session.writes;
    m_writesPreference = session.writes;
    m_hasWritesPreference = true;
    if (m_backend != prevBackend || m_model != prevModel) {
        m_capsKnown = false;
        m_capsCheckedModel.clear();
        m_supportsThinking = true;
        m_supportsTools = true;
    }

    {
        QSignalBlocker block(m_backendCombo);
        const int idx = m_backendCombo->findText(m_backend);
        if (idx >= 0)
            m_backendCombo->setCurrentIndex(idx);
    }
    {
        QSignalBlocker block(m_modelCombo);
        int idx = m_modelCombo->findText(m_model);
        if (idx < 0 && !m_model.isEmpty()) {
            m_modelCombo->addItem(m_model);
            idx = m_modelCombo->findText(m_model);
        }
        if (idx >= 0)
            m_modelCombo->setCurrentIndex(idx);
    }
    {
        QSignalBlocker b1(m_thinkingToggle);
        QSignalBlocker b2(m_toolsToggle);
        QSignalBlocker b3(m_writesToggle);
        m_thinkingToggle->setChecked(m_thinking);
        m_toolsToggle->setChecked(m_tools);
        m_writesToggle->setChecked(m_writes);
    }

    m_loadingSettings = true;
    if (m_systemEdit)
        m_systemEdit->setPlainText(session.systemPrompt);
    if (m_tempSlider)
        m_tempSlider->setValue(qBound(0, int(std::lround(session.temperature * 100.0)), 200));
    if (m_topPSlider)
        m_topPSlider->setValue(qBound(0, int(std::lround(session.topP * 100.0)), 100));
    if (m_topKSlider)
        m_topKSlider->setValue(qBound(1, session.topK, 999));
    m_tempTouched = true;
    m_topPTouched = true;
    m_topKTouched = true;
    if (m_contextEdit) {
        if (session.contextTokens >= 512)
            m_contextEdit->setText(QString::number(session.contextTokens));
        else
            m_contextEdit->clear();
    }
    m_loadingSettings = false;
    updateSettingValueLabels();
    updateComposerToggles();
    updateCapabilityBadges();
    updateModelInfoLabels();
    updateApiKeyUi();
    updateComposerState();
    if (m_backend != prevBackend)
        refreshModelListForBackend(false);
}

void MainWindow::updateSessionList()
{
    if (!m_sessionList)
        return;
    clearSessionHover();
    QSignalBlocker block(m_sessionList);
    m_sessionList->clear();

    QString selectId;
    bool selectUnsaved = false;

    if (m_currentSavedId.isEmpty()) {
        QListWidgetItem *it = new QListWidgetItem(QStringLiteral("New chat (unsaved)"));
        it->setData(Qt::UserRole, QStringLiteral("unsaved"));
        it->setToolTip(QStringLiteral("This chat is saved only after the first AI reply completes."));
        QFont f = it->font();
        f.setItalic(true);
        it->setFont(f);
        m_sessionList->addItem(it);
        if (m_viewingSavedId.isEmpty())
            selectUnsaved = true;
    }
    for (const SavedSession &s : m_savedSessions) {
        QListWidgetItem *it = new QListWidgetItem(s.name);
        it->setData(Qt::UserRole, QStringLiteral("saved"));
        it->setData(Qt::UserRole + 1, s.id);
        it->setToolTip(s.name + QStringLiteral("\n") + s.createdAt);
        m_sessionList->addItem(it);
        if (!m_viewingSavedId.isEmpty() && s.id == m_viewingSavedId)
            selectId = s.id;
        else if (m_viewingSavedId.isEmpty() && s.id == m_currentSavedId)
            selectId = s.id;
    }

    if (!selectId.isEmpty()) {
        for (int i = 0; i < m_sessionList->count(); ++i) {
            QListWidgetItem *it = m_sessionList->item(i);
            if (it->data(Qt::UserRole).toString() == QStringLiteral("saved")
                && it->data(Qt::UserRole + 1).toString() == selectId) {
                m_sessionList->setCurrentItem(it);
                break;
            }
        }
    } else if (selectUnsaved) {
        m_sessionList->setCurrentRow(0);
    }
}

void MainWindow::loadSavedSession(const QString &id)
{
    const SavedSession *found = nullptr;
    for (const SavedSession &s : m_savedSessions) {
        if (s.id == id) {
            found = &s;
            break;
        }
    }
    if (!found)
        return;
    const SavedSession session = *found; // copy: chat rebuilds do not touch the list

    // A reply may still be streaming. Stop it first, then open the chat when
    // the stream has really ended.
    if (m_generating || m_sending || m_client->isGenerating()) {
        m_pendingResumeId = id;
        cancelCurrent();
        showBanner(QStringLiteral("Stopping the current reply before opening the chat…"));
        return;
    }
    m_pendingResumeId.clear();

    m_viewingSavedId.clear();
    m_currentSavedId = id;
    m_sessionLoaded = true;
    m_pendingSessionSave = false;
    m_restoringUnsaved = false;
    m_stickToBottom = true;
    clearChatArea();
    m_chatMessages = session.messages;
    populateChatFromMessages(session.messages);
    m_viewingBar->setVisible(false);
    m_input->clear();
    m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
    m_ctxSessionLabel->setText(QStringLiteral("Session: %1 (%2 messages)")
                                   .arg(session.name).arg(session.messages.size()));

    applySessionSettings(session);
    if (session.contextTokens >= 512)
        m_ctxLimit = session.contextTokens;
    refreshContextMeter(true);

    // A resumed chat is the most recently used one.
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    for (SavedSession &s : m_savedSessions) {
        if (s.id == id) {
            s.updatedAt = now;
            break;
        }
    }
    sortSavedSessions();
    persistSavedSessions();
    updateSessionList();

    // Warn when the saved history is bigger than the context window.
    int chars = 0;
    for (const SavedMessage &m : session.messages)
        chars += m.content.size() + m.thinking.size() + m.context.size();
    const int used = chars / 4;
    int limit = session.contextTokens >= 512 ? session.contextTokens : 0;
    if (limit <= 0) {
        limit = m_lastStatus.value(QStringLiteral("context_limit")).toInt(
            m_lastStatus.value(QStringLiteral("context_window")).toInt(0));
    }
    if (limit > 0 && used > limit) {
        const QString warning = QStringLiteral("This chat is larger than the context window (%1 / %2 tokens). "
                                               "The model may forget older messages.")
                                    .arg(used).arg(limit);
        showBanner(warning);
        logConsole(QStringLiteral("Warning: ") + warning, ConsoleView::Warning);
    }

    pushSessionToEngine(session.messages, currentSessionSettings(), [this]() {
        scrollChatToBottom();
    });
    logConsole(QStringLiteral("Resumed saved session: ") + session.name, ConsoleView::Info);
}

void MainWindow::onSessionItemClicked(QListWidgetItem *item)
{
    if (!item)
        return;
    const QString type = item->data(Qt::UserRole).toString();
    const QString id = item->data(Qt::UserRole + 1).toString();

    if (type == QStringLiteral("saved")) {
        if (id == m_currentSavedId && m_viewingSavedId.isEmpty())
            return;
        if (id == m_viewingSavedId)
            return;
        loadSavedSession(id);
    } else if (type == QStringLiteral("unsaved")) {
        if (m_viewingSavedId.isEmpty())
            return;
        m_viewingSavedId.clear();
        m_restoringUnsaved = m_currentSavedId.isEmpty();
        clearChatArea();
        m_sessionLoaded = false;
        m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
        refreshContextMeter(false);
        updateComposerState();
        updateSessionList();
        m_client->fetchStatus();
        logConsole(QStringLiteral("Returned to the current chat."), ConsoleView::Info);
    }
}

void MainWindow::updateSessionHover(const QPoint &viewportPos)
{
    if (!m_sessionList || !m_sessionDelegate)
        return;
    QListWidgetItem *item = m_sessionList->itemAt(viewportPos);
    int row = -1;
    int button = SessionListDelegate::NoButton;
    if (item) {
        row = m_sessionList->row(item);
        if (item->data(Qt::UserRole).toString() == QStringLiteral("saved"))
            button = SessionListDelegate::buttonAt(m_sessionList->visualItemRect(item),
                                                   viewportPos);
    }
    m_sessionDelegate->setHover(row, button);
    if (button >= 0)
        m_sessionList->viewport()->setCursor(Qt::PointingHandCursor);
    else
        m_sessionList->viewport()->unsetCursor();
    if (button < 0)
        QToolTip::hideText();
    m_sessionList->viewport()->update();
}

void MainWindow::clearSessionHover()
{
    if (m_sessionDelegate)
        m_sessionDelegate->setHover(-1, SessionListDelegate::NoButton);
    if (m_sessionList) {
        m_sessionList->viewport()->unsetCursor();
        m_sessionList->viewport()->update();
    }
    QToolTip::hideText();
}

void MainWindow::performSessionAction(const QString &id, int button)
{
    logConsole(QStringLiteral("Session action: id=%1 button=%2").arg(id).arg(button), ConsoleView::Info);
    if (button == SessionListDelegate::DuplicateButton)
        duplicateSavedSession(id);
    else if (button == SessionListDelegate::DeleteButton)
        deleteSavedSession(id);
}

void MainWindow::duplicateSavedSession(const QString &id)
{
    int index = -1;
    for (int i = 0; i < m_savedSessions.size(); ++i) {
        if (m_savedSessions.at(i).id == id) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        logConsole(QStringLiteral("Duplicate failed: id not found (%1)").arg(id), ConsoleView::Warning);
        QMessageBox::warning(this, QStringLiteral("Duplicate chat"),
            QStringLiteral("This chat is no longer in the saved list."));
        updateSessionList();
        return;
    }
    const SavedSession &orig = m_savedSessions.at(index);
    SavedSession copy = orig;
    copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    copy.name = orig.name + QStringLiteral(" (copy)");
    copy.createdAt = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    // Keep the copy next to the original in the newest-first list.
    copy.updatedAt = orig.updatedAt.isEmpty() ? orig.createdAt : orig.updatedAt;
    m_savedSessions.insert(index + 1, copy);
    sortSavedSessions();
    persistSavedSessions();
    updateSessionList();
    logConsole(QStringLiteral("Session duplicated: ") + copy.name + QStringLiteral(" (id=%1)").arg(copy.id), ConsoleView::Info);
}

void MainWindow::deleteSavedSession(const QString &id)
{
    int index = -1;
    for (int i = 0; i < m_savedSessions.size(); ++i) {
        if (m_savedSessions.at(i).id == id) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        logConsole(QStringLiteral("Delete failed: id not found (%1)").arg(id), ConsoleView::Warning);
        QMessageBox::warning(this, QStringLiteral("Delete chat"),
            QStringLiteral("This chat is no longer in the saved list."));
        updateSessionList();
        return;
    }
    const QString name = m_savedSessions.at(index).name;

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("Delete chat"));
    box.setText(QStringLiteral("Delete chat \"%1\"?").arg(name));
    box.setInformativeText(QStringLiteral("This removes the saved chat. It cannot be undone."));
    QPushButton *deleteBtn = box.addButton(QStringLiteral("Delete"), QMessageBox::DestructiveRole);
    QPushButton *cancelBtn = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(cancelBtn);
    box.setEscapeButton(cancelBtn);
    box.exec();
    if (box.clickedButton() != deleteBtn)
        return;

    if (id == m_currentSavedId || id == m_viewingSavedId) {
        if (m_generating || m_sending || m_client->isGenerating()) {
            QMessageBox::warning(this, QStringLiteral("Delete chat"),
                QStringLiteral("Stop the current reply or switch to a New Chat first."));
            return;
        }
        startNewChat();
    }

    int removeIndex = -1;
    for (int i = 0; i < m_savedSessions.size(); ++i) {
        if (m_savedSessions.at(i).id == id) {
            removeIndex = i;
            break;
        }
    }
    if (removeIndex < 0) {
        logConsole(QStringLiteral("Delete failed after confirm: id not found (%1)").arg(id), ConsoleView::Warning);
        QMessageBox::warning(this, QStringLiteral("Delete chat"),
            QStringLiteral("This chat is no longer in the saved list."));
        updateSessionList();
        return;
    }
    const bool wasCurrent = (m_currentSavedId == id);
    const bool wasViewing = (m_viewingSavedId == id);
    m_savedSessions.removeAt(removeIndex);
    if (wasCurrent)
        m_currentSavedId.clear();
    if (wasViewing) {
        m_viewingSavedId.clear();
        m_chatMessages.clear();
        clearChatArea();
        m_sessionLoaded = false;
        m_pendingSessionSave = false;
        m_viewingBar->setVisible(false);
        m_input->clear();
        m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
        m_chatMessages.clear();
        m_ctxSessionLabel->setText(QStringLiteral("Session: new chat"));
        refreshContextMeter(true);
        updateComposerState();
    }
    persistSavedSessions();
    updateSessionList();
    logConsole(QStringLiteral("Session deleted: ") + name + QStringLiteral(" (id=%1)").arg(id), ConsoleView::Info);
}

// ---- Session handling --------------------------------------------------

void MainWindow::rebuildChatFromSession(const QJsonArray &messages)
{
    m_stickToBottom = true;
    clearChatArea();
    m_chatMessages = sessionMessages(messages);
    populateChatFromMessages(m_chatMessages);
    m_ctxSessionLabel->setText(QStringLiteral("Session: current (%1 messages)").arg(messages.size()));
    refreshContextMeter(false);
    scrollChatToBottom();
}

void MainWindow::onSessionReceived(const QJsonObject &session)
{
    const QJsonArray messages = session.value(QStringLiteral("messages")).toArray();
    const QJsonArray pending = session.value(QStringLiteral("pending_changes")).toArray();

    if (m_consoleDumpPending) {
        m_consoleDumpPending = false;
        m_console->appendLine(QStringLiteral("Chat: %1 message(s)").arg(messages.size()), ConsoleView::Output);
        for (const QJsonValue &v : messages) {
            const QJsonObject o = v.toObject();
            QString content = o.value(QStringLiteral("content")).toString().simplified();
            if (content.size() > 140)
                content = content.left(139) + QStringLiteral("…");
            m_console->appendLine(QStringLiteral("  [%1] %2").arg(o.value(QStringLiteral("role")).toString(), content),
                                  ConsoleView::Output);
        }
    }

    if (!pending.isEmpty()) {
        if (!m_generating && m_viewingSavedId.isEmpty()) {
            QList<PendingFile> files;
            for (const QJsonValue &v : pending) {
                const QJsonObject f = v.toObject();
                PendingFile pf;
                pf.path = f.value(QStringLiteral("path")).toString();
                pf.action = f.value(QStringLiteral("action")).toString();
                pf.valid = f.value(QStringLiteral("valid")).toBool(false);
                files.append(pf);
            }
            showPendingPanel(files);
        }
    }

    if (m_pendingReplaySync && m_viewingSavedId.isEmpty()) {
        m_chatMessages = sessionMessages(messages);
        refreshContextMeter(false);
    }

    if (m_waitingForNewAck)
        return;
    if (!m_viewingSavedId.isEmpty())
        return;

    if (m_pendingSessionSave) {
        // /session confirmation after the done event: save the transcript,
        // but keep the live cards (and their stats) untouched.
        m_chatMessages = sessionMessages(messages);
        refreshContextMeter(false);
        if (saveCurrentSessionFromMessages(messages))
            m_pendingSessionSave = false;
        return;
    }

    if (!m_generating && !m_sessionLoaded) {
        rebuildChatFromSession(messages);
        m_sessionLoaded = true;
        if (!messages.isEmpty() && !m_restoringUnsaved) {
            // An existing engine session from an earlier run: keep it in
            // the saved list instead of showing a new unsaved chat.
            saveCurrentSessionFromMessages(messages);
        } else {
            updateSessionList();
        }
        m_restoringUnsaved = false;
        scrollChatToBottom();
    }
}

void MainWindow::onSessionLoadReceived(const QJsonObject &status)
{
    m_sessionLoadPending = false;
    applyStatus(status);
    updateContextMeter(status);
    const QString warning = status.value(QStringLiteral("warning")).toString();
    if (!warning.isEmpty()) {
        showBanner(warning);
        logConsole(QStringLiteral("Warning: ") + warning, ConsoleView::Warning);
    }
    auto cb = m_sessionLoadThen;
    m_sessionLoadThen = nullptr;
    if (cb)
        cb();
    m_client->fetchStatus();
}

void MainWindow::onNewAckReceived()
{
    if (m_pendingReplayStart) {
        m_pendingReplayStart = false;
        m_waitingForNewAck = false;
        m_replayMode = true;
        if (!m_replayPrompts.isEmpty())
            m_ctxSessionLabel->setText(QStringLiteral("Replaying 1 of %1...").arg(m_replayPrompts.size()));
        if (m_replayIndex < m_replayPrompts.size())
            m_client->sendChat(m_replayPrompts.at(m_replayIndex));
        else {
            m_replayMode = false;
            m_pendingReplaySync = false;
            if (m_replayAbort) {
                restoreChatSnapshot(m_replaySnapshot);
                m_replayAbort = false;
                m_replayThen = nullptr;
                m_replayPrompts.clear();
                m_replayIndex = 0;
                m_client->fetchStatus();
                return;
            }
            auto cb = m_replayThen;
            m_replayThen = nullptr;
            m_replayPrompts.clear();
            m_client->fetchSession();
            if (cb)
                cb();
        }
        m_client->fetchStatus();
        return;
    }
    if (!m_waitingForNewAck)
        return;
    m_waitingForNewAck = false;
    logConsole(QStringLiteral("New chat started."), ConsoleView::Info);
    m_client->fetchStatus();
}

void MainWindow::onCancelAckReceived()
{
    logConsole(QStringLiteral("Cancel acknowledged by the engine."), ConsoleView::Info);
}

void MainWindow::onApproveAckReceived()
{
    logConsole(QStringLiteral("Approval acknowledged by the engine."), ConsoleView::Info);
}

void MainWindow::onRequestFailed(const QString &context, const QString &message)
{
    logConsole(QStringLiteral("Request failed (%1): %2").arg(context, message), ConsoleView::Error);

    if (context == QStringLiteral("/status")) {
        if (!m_engineSpawnedByUs && m_engine->state() == QProcess::NotRunning && m_pollAttempts <= 1)
            startEngineProcess();
        if (m_waitingForEngine)
            return; // polling continues; banner appears after timeout
        if (!m_generating)
            showBanner(QStringLiteral("Engine unreachable: ") + message);
        return;
    }
    if (context == QStringLiteral("ollama-tags")) {
        m_tagsFetched = false;
        logConsole(QStringLiteral("Could not list Ollama models from ") + kOllamaHost + QStringLiteral(": ") + message,
                   ConsoleView::Muted);
        if (m_consoleModelsPending && m_backend == QStringLiteral("ollama")) {
            m_consoleModelsPending = false;
            if (!m_modelsByBackend.value(QStringLiteral("ollama")).isEmpty())
                printConsoleModels();
            else
                m_console->appendLine(QStringLiteral("✗ Could not reach Ollama at ") + kOllamaHost
                                          + QStringLiteral(": ") + message,
                                      ConsoleView::Error);
        }
        return;
    }
    if (context == QStringLiteral("ollama-show")) {
        if (!m_consoleShowModel.isEmpty()) {
            m_consoleShowModel.clear();
            m_console->appendLine(QStringLiteral("✗ Could not read model info: ") + message, ConsoleView::Error);
        }
        return;
    }
    if (context == QStringLiteral("ollama-ps")) {
        m_console->appendLine(QStringLiteral("✗ Could not list loaded models: ") + message, ConsoleView::Error);
        return;
    }
    if (context == QStringLiteral("/config")) {
        if (m_settingsSavePending) {
            m_settingsSavePending = false;
            m_pendingSettings = QJsonObject();
            showSettingsFeedback(QStringLiteral("Settings were not saved: ") + message, false);
        }
        if (!m_generating)
            showBanner(QStringLiteral("Engine error on /config: ") + message);
        return;
    }
    if (context == QStringLiteral("/new")) {
        m_waitingForNewAck = false;
        if (m_pendingReplayStart) {
            // Replay could not start: drop its state and show the old chat again.
            m_pendingReplayStart = false;
            m_pendingReplaySync = false;
            m_replayMode = false;
            m_replayAbort = false;
            m_replayPrompts.clear();
            m_replayIndex = 0;
            m_replayThen = nullptr;
            restoreChatSnapshot(m_replaySnapshot);
        }
        m_client->fetchStatus();
    }
    if (context == QStringLiteral("/session")) {
        m_pendingSessionSave = false;
        m_consoleDumpPending = false;
    }
    if (context == QStringLiteral("/session/load")) {
        m_sessionLoadPending = false;
        m_sessionLoadThen = nullptr;
        showBanner(QStringLiteral("Could not load the chat into the engine: ") + message);
        return;
    }
    if (!m_generating)
        showBanner(QStringLiteral("Engine error on ") + context + QStringLiteral(": ") + message);
}

// ---- Config / header dropdowns ----------------------------------------

void MainWindow::onBackendChanged(int index)
{
    if (m_generating || m_sending) {
        QSignalBlocker block(m_backendCombo);
        const int cur = m_backendCombo->findText(m_backend);
        if (cur >= 0)
            m_backendCombo->setCurrentIndex(cur);
        return;
    }
    const QString b = m_backendCombo->itemText(index).trimmed().toLower();
    if (b.isEmpty() || b == m_backend)
        return;
    m_backend = b;
    m_capsKnown = false;
    m_capsCheckedModel.clear();
    m_tagsFetched = false;

    QJsonObject body;
    body.insert(QStringLiteral("backend"), b);
    const QStringList list = m_modelsByBackend.value(b);
    if (b != QStringLiteral("ollama") && !list.isEmpty() && (m_model.isEmpty() || !list.contains(m_model))) {
        m_model = list.first();
        body.insert(QStringLiteral("model"), m_model);
    }
    logConsole(QStringLiteral("Switching backend to ") + b + QStringLiteral(" ..."), ConsoleView::Command);
    m_client->postConfig(body);
    refreshModelListForBackend(false);
    updateModelInfoLabels();
    updateApiKeyUi();
}

void MainWindow::onModelChanged(int index)
{
    if (m_generating || m_sending) {
        QSignalBlocker block(m_modelCombo);
        const int cur = m_modelCombo->findText(m_model);
        if (cur >= 0)
            m_modelCombo->setCurrentIndex(cur);
        return;
    }
    const QString model = m_modelCombo->itemText(index).trimmed();
    if (model.isEmpty() || model == m_model)
        return;
    m_model = model;
    m_capsKnown = false;
    m_capsCheckedModel.clear();
    logConsole(QStringLiteral("Switching model to ") + model + QStringLiteral(" ..."), ConsoleView::Command);
    QJsonObject body;
    body.insert(QStringLiteral("model"), model);
    m_client->postConfig(body);
    updateModelInfoLabels();
}

void MainWindow::applyConfigFromUi()
{
    if (m_generating || m_sending)
        return; // do not disturb a running stream
    updateComposerToggles();
    m_thinking = m_thinkingToggle->isChecked();
    m_tools = m_toolsToggle->isChecked() && m_supportsTools;
    if (m_supportsTools && m_tools)
        m_writesPreference = m_writesToggle->isChecked();
    m_hasWritesPreference = m_hasWritesPreference || m_supportsTools;
    const bool effectiveWrites = m_supportsTools && m_tools && m_writesToggle->isVisible() && m_writesToggle->isChecked();
    m_writes = effectiveWrites;

    QJsonObject body;
    body.insert(QStringLiteral("thinking"), m_thinking);
    body.insert(QStringLiteral("tools"), m_tools);
    body.insert(QStringLiteral("writes"), m_writes);
    m_client->postConfig(body);
}

void MainWindow::refreshStatus()
{
    m_client->fetchStatus();
    if (!m_generating && !m_sending && m_viewingSavedId.isEmpty()) {
        m_sessionLoaded = false; // rebuild the live chat from /session
        m_client->fetchSession();
    }
}

// ---- Composer state / chat rendering ----------------------------------

void MainWindow::updateComposerState()
{
    const bool viewing = !m_viewingSavedId.isEmpty();
    const bool busy = m_generating || m_sending;

    m_input->setEnabled(!viewing);
    m_attachButton->setEnabled(!viewing);
    m_thinkingToggle->setEnabled(!viewing && !busy && m_supportsThinking);
    m_toolsToggle->setEnabled(!viewing && !busy && m_supportsTools);
    m_writesToggle->setEnabled(!viewing && !busy && m_supportsTools && m_toolsToggle->isChecked());
    m_viewingBar->setVisible(false);
    m_newChatButton->setEnabled(!busy);
    m_viewingNewChatButton->setEnabled(!busy);
    m_saveSettingsButton->setEnabled(!busy);
    m_refreshModelsButton->setEnabled(!busy);
    m_backendCombo->setEnabled(!busy);
    m_modelCombo->setEnabled(!busy);

    if (m_generating) {
        m_sendButton->setIcon(QIcon(QStringLiteral(":/icons/actions/stop.svg")));
        m_sendButton->setText(QStringLiteral("Stop"));
        m_sendButton->setObjectName(QStringLiteral("dangerButton"));
        m_sendButton->setEnabled(true);
        m_sendButton->setToolTip(QStringLiteral("Stop the current reply (POST /cancel)"));
    } else {
        m_sendButton->setIcon(QIcon(QStringLiteral(":/icons/actions/send.svg")));
        m_sendButton->setText(QStringLiteral("Send"));
        m_sendButton->setObjectName(QStringLiteral("primaryButton"));
        m_sendButton->setEnabled(!viewing && !m_sending);
        m_sendButton->setToolTip(QStringLiteral("Send the message (Enter)"));
    }
    repolish(m_sendButton);
}

void MainWindow::setGeneratingUi(bool generating)
{
    m_generating = generating;
    if (generating)
        m_sending = false;
    for (QPushButton *b : findChildren<QPushButton *>()) {
        if (b->objectName() == QStringLiteral("msgCopyButton")
            || b->objectName() == QStringLiteral("msgEditButton")
            || b->objectName() == QStringLiteral("msgRegenButton")
            || b->objectName() == QStringLiteral("msgBranchButton"))
            b->setEnabled(!generating);
    }
    updateComposerState();
}

void MainWindow::scrollChatToBottom()
{
    if (!m_stickToBottom)
        return;
    if (!m_scroll || !m_scroll->verticalScrollBar())
        return;
    QScrollBar *bar = m_scroll->verticalScrollBar();
    QTimer::singleShot(0, this, [this]() {
        if (!m_stickToBottom)
            return;
        if (m_scroll && m_scroll->verticalScrollBar())
            m_scroll->verticalScrollBar()->setValue(m_scroll->verticalScrollBar()->maximum());
    });
}

void MainWindow::updateScrollButtonVisibility()
{
    if (!m_scroll || !m_bottomButton)
        return;
    QScrollBar *bar = m_scroll->verticalScrollBar();
    const bool atBottom = (bar->value() >= bar->maximum() - 40);
    if (atBottom)
        m_stickToBottom = true;
    m_bottomButton->setVisible(!m_stickToBottom);
}

void MainWindow::updateBubbleWidths()
{
    if (!m_scroll || !m_scroll->viewport())
        return;
    // The chat canvas has left/right layout margins. Subtract them so the
    // widest row fits the viewport and the canvas never grows sideways.
    const QMargins cm = m_chatLayout ? m_chatLayout->contentsMargins() : QMargins(16, 14, 16, 14);
    const int avail = qMax(120, m_scroll->viewport()->width() - cm.left() - cm.right());
    for (const BubbleRef &ref : m_bubbles) {
        if (!ref.frame)
            continue;
        if (ref.user) {
            const int minW = qMax(100, int(avail * 0.50));
            const int maxW = qMax(minW, int(avail * 0.70));
            if (ref.frame->minimumWidth() != minW)
                ref.frame->setMinimumWidth(minW);
            if (ref.frame->maximumWidth() != maxW)
                ref.frame->setMaximumWidth(maxW);
            const int labelW = qMax(80, maxW - 32);
            for (QLabel *l : ref.frame->findChildren<QLabel *>(QStringLiteral("bubbleBody"))) {
                if (l->maximumWidth() != labelW)
                    l->setMaximumWidth(labelW);
            }
        } else {
            const int w = avail;
            if (ref.frame->maximumWidth() != w)
                ref.frame->setMaximumWidth(w);
            const int labelW = qMax(80, w - 24); // bubble has 12px left/right margins
            for (QLabel *l : ref.frame->findChildren<QLabel *>(QStringLiteral("bubbleBody"))) {
                if (l->width() != labelW)
                    l->setFixedWidth(labelW);
                l->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
                int h = l->heightForWidth(labelW);
                if (h <= 0)
                    h = l->sizeHint().height();
                h = qMax(1, h);
                if (l->minimumHeight() != h)
                    l->setMinimumHeight(h);
            }
            const int codeW = qMax(60, labelW - 16); // code card has 8px left/right margins
            const int viewportH = m_scroll->viewport()->height();
            const int codeCap = viewportH > 0
                                    ? qBound(120, int(viewportH * 0.4), kCodeMaxHeight)
                                    : kCodeMaxHeight;
            for (QPlainTextEdit *e : ref.frame->findChildren<QPlainTextEdit *>(QStringLiteral("codeEdit"))) {
                e->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                e->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                bool capped = false;
                const int h = codeEditorHeight(e, codeW, codeCap, &capped);
                e->setVerticalScrollBarPolicy(capped ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
                if (e->minimumHeight() != h || e->maximumHeight() != h)
                    e->setFixedHeight(h);
            }
        }
    }
    if (QScrollBar *hbar = m_scroll->horizontalScrollBar()) {
        if (hbar->value() != 0)
            hbar->setValue(0);
    }
}

void MainWindow::addUserMessage(const QString &text, const QString &label,
                               const QJsonArray &attachments)
{
    QWidget *row = new QWidget(m_chatContainer);
    row->setObjectName(QStringLiteral("bubbleRow"));
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(0);

    QFrame *bubble = new QFrame(row);
    bubble->setObjectName(QStringLiteral("userBubble"));
    auto *bubbleLayout = new QVBoxLayout(bubble);
    bubbleLayout->setContentsMargins(12, 8, 12, 10);
    bubbleLayout->setSpacing(3);

    QLabel *who = makeLabel(label, QStringLiteral("bubbleRoleUser"));
    applyLabelPalette(who, QColor(QStringLiteral("#252526")));
    QLabel *body = makeLabel(text, QStringLiteral("bubbleBody"));
    body->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    applyLabelPalette(body, QColor(QStringLiteral("#252526")));
    bubbleLayout->addWidget(who);
    bubbleLayout->addWidget(body);

    if (!attachments.isEmpty()) {
        auto *chipRow = new QHBoxLayout;
        chipRow->setContentsMargins(0, 4, 0, 0);
        chipRow->setSpacing(6);
        for (const QJsonValue &v : attachments) {
            const QJsonObject a = v.toObject();
            const QString name = a.value(QStringLiteral("name")).toString();
            const qint64 size = a.value(QStringLiteral("size")).toVariant().toLongLong();
            const QString path = a.value(QStringLiteral("path")).toString();
            QString text = a.value(QStringLiteral("text")).toString();
            QString b64 = a.value(QStringLiteral("base64")).toString();
            const QString content = a.value(QStringLiteral("content")).toString();
            const bool isImage = a.value(QStringLiteral("isImage")).toBool(false);
            if (text.isEmpty() && !isImage && !content.isEmpty())
                text = content;
            if (b64.isEmpty() && isImage && !content.isEmpty())
                b64 = content;
            QPushButton *chip = new QPushButton(bubble);
            const QString sizeText = size > 0 ? QStringLiteral(" (%1)").arg(size < 1024 ? QString::number(size) + QStringLiteral(" B")
                                                                                       : QString::number(size / 1024) + QStringLiteral(" KB"))
                                             : QString();
            chip->setText(name + sizeText);
            chip->setCursor(Qt::PointingHandCursor);
            chip->setStyleSheet(QStringLiteral("border:1px solid #555;background:#2A2A2A;color:#E8E8E8;padding:2px 6px;border-radius:8px;font-size:11px;"));
            connect(chip, &QPushButton::clicked, this, [this, name, path, text, b64, isImage]() {
                // Prefer the saved read-only snapshot over the (possibly changed
                // or deleted) original file on disk.
                if (!text.isEmpty()) {
                    AlpacaViewer viewer(text, name, this);
                    viewer.exec();
                    return;
                }
                if (!b64.isEmpty()) {
                    QByteArray raw = QByteArray::fromBase64(b64.toLatin1());
                    QTemporaryFile tmp;
                    tmp.setAutoRemove(false);
                    const QString suffix = isImage ? QStringLiteral(".png") : QStringLiteral(".bin");
                    tmp.setFileTemplate(QDir::tempPath() + QStringLiteral("/camel-snapshot-XXXXXX") + suffix);
                    if (tmp.open()) {
                        tmp.write(raw);
                        tmp.close();
                        QDesktopServices::openUrl(QUrl::fromLocalFile(tmp.fileName()));
                    }
                    return;
                }
                if (!path.isEmpty() && QFile::exists(path))
                    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
            });
            chipRow->addWidget(chip);
        }
        chipRow->addStretch(1);
        bubbleLayout->addLayout(chipRow);
    }

    // Per-message actions.
    auto *actions = new QHBoxLayout;
    actions->setContentsMargins(0, 4, 0, 0);
    actions->setSpacing(4);
    actions->addStretch(1);
    QPushButton *copyBtn = new QPushButton(bubble);
    copyBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/copy.svg")));
    copyBtn->setObjectName(QStringLiteral("msgCopyButton"));
    copyBtn->setToolTip(QStringLiteral("Copy"));
    copyBtn->setAccessibleName(QStringLiteral("Copy"));
    copyBtn->setCursor(Qt::PointingHandCursor);
    copyBtn->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    connect(copyBtn, &QPushButton::clicked, this, [text]() {
        QApplication::clipboard()->setText(text);
    });
    QPushButton *editBtn = new QPushButton(bubble);
    editBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/edit.svg")));
    editBtn->setObjectName(QStringLiteral("msgEditButton"));
    editBtn->setToolTip(QStringLiteral("Edit prompt"));
    editBtn->setAccessibleName(QStringLiteral("Edit prompt"));
    editBtn->setCursor(Qt::PointingHandCursor);
    editBtn->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    connect(editBtn, &QPushButton::clicked, this, [this, bubble]() {
        QString currentText;
        if (bubble) {
            for (QLabel *lbl : bubble->findChildren<QLabel *>(QStringLiteral("bubbleBody")))
                currentText = lbl->text();
        }
        enterEditMode(currentText, bubble);
    });
    QPushButton *regenBtn = new QPushButton(bubble);
    regenBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/regenerate.svg")));
    regenBtn->setObjectName(QStringLiteral("msgRegenButton"));
    regenBtn->setToolTip(QStringLiteral("Regenerate"));
    regenBtn->setAccessibleName(QStringLiteral("Regenerate"));
    regenBtn->setCursor(Qt::PointingHandCursor);
    regenBtn->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    QPointer<QFrame> capturedBubble(bubble);
    connect(regenBtn, &QPushButton::clicked, this, [this, text, capturedBubble]() {
        if (m_client->isGenerating())
            m_client->cancelGeneration();
        int capturedIndex = -1;
        if (capturedBubble) {
            for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
                if (m_bubbles.at(i).frame == capturedBubble) {
                    capturedIndex = i;
                    break;
                }
            }
        }
        if (capturedIndex >= 0 && capturedIndex + 1 < static_cast<int>(m_bubbles.size())) {
            const auto reply = QMessageBox::question(this, QStringLiteral("Regenerate"),
                                                    QStringLiteral("This will discard later messages. Continue?"),
                                                    QMessageBox::Yes | QMessageBox::No);
            if (reply != QMessageBox::Yes)
                return;
        }
        pushUndoSnapshot();
        if (capturedBubble) {
            int idx = -1;
            for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
                if (m_bubbles.at(i).frame == capturedBubble) {
                    idx = i;
                    break;
                }
            }
            if (idx >= 0) {
                for (int i = static_cast<int>(m_bubbles.size()) - 1; i > idx; --i) {
                    QWidget *row = m_bubbles.at(i).frame ? m_bubbles.at(i).frame->parentWidget() : nullptr;
                    if (row) {
                        row->setEnabled(false);
                        row->deleteLater();
                    }
                    for (int c = static_cast<int>(m_cards.size()) - 1; c >= 0; --c) {
                        if (m_cards.at(c)->bubble == m_bubbles.at(i).frame)
                            m_cards.erase(m_cards.begin() + c);
                    }
                    m_bubbles.removeAt(i);
                }
            }
        }
        if (m_currentCard && capturedBubble) {
            bool followed = false;
            for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
                if (m_bubbles.at(i).frame == m_currentCard->bubble) {
                    followed = true;
                    break;
                }
            }
            if (!followed)
                m_currentCard = nullptr;
        }
        int regenIdx = -1;
        if (capturedBubble) {
            for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
                if (m_bubbles.at(i).frame == capturedBubble) {
                    regenIdx = i;
                    break;
                }
            }
        }
        int regenBackendIndex = regenIdx >= 0 ? m_bubbles.at(regenIdx).backendIndex : -1;
        if (regenBackendIndex < 0)
            regenBackendIndex = regenIdx;
        int prefixCount = regenBackendIndex >= 0 ? regenBackendIndex : 0;
        if (prefixCount > m_chatMessages.size())
            prefixCount = m_chatMessages.size();
        QJsonArray regenAttachments;
        if (regenBackendIndex >= 0 && regenBackendIndex < m_chatMessages.size())
            regenAttachments = m_chatMessages.at(regenBackendIndex).attachments;
        const QList<SavedMessage> prefix = m_chatMessages.mid(0, prefixCount);
        rewindEngineToMessages(prefix, [this, text, prefix, regenAttachments]() {
            saveCurrentSessionFromList(prefix);
            m_suppressUserBubble = true;
            if (m_input)
                m_input->setPlainText(text);
            stageAttachments(regenAttachments);
            sendCurrentMessage();
            m_client->fetchStatus();
        });
    });
    actions->addWidget(copyBtn);
    actions->addWidget(editBtn);
    actions->addWidget(regenBtn);
    QPushButton *branchBtn = new QPushButton(bubble);
    branchBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/branch.svg")));
    branchBtn->setObjectName(QStringLiteral("msgBranchButton"));
    branchBtn->setToolTip(QStringLiteral("Branch from here"));
    branchBtn->setAccessibleName(QStringLiteral("Branch from here"));
    branchBtn->setCursor(Qt::PointingHandCursor);
    branchBtn->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    connect(branchBtn, &QPushButton::clicked, this, [this, bubble]() {
        int idx = -1;
        for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
            if (m_bubbles.at(i).frame == bubble) {
                idx = i;
                break;
            }
        }
        int backendIdx = idx >= 0 ? m_bubbles.at(idx).backendIndex : -1;
        if (backendIdx < 0)
            backendIdx = idx;
        branchFromIndex(backendIdx);
    });
    actions->addWidget(branchBtn);
    bubbleLayout->addLayout(actions);

    rowLayout->addStretch(1);
    rowLayout->addWidget(bubble);
    m_chatLayout->insertWidget(m_chatLayout->count() - 1, row);
    m_bubbles.append({-1, bubble, body, true});
    updateBubbleWidths();
    scrollChatToBottom();
}

void MainWindow::addSystemNote(const QString &text)
{
    QLabel *note = makeLabel(text, QStringLiteral("systemNote"));
    note->setAlignment(Qt::AlignCenter);
    m_chatLayout->insertWidget(m_chatLayout->count() - 1, note);
    scrollChatToBottom();
}

AiCard *MainWindow::beginAiCard(bool finished)
{
    auto owned = std::make_unique<AiCard>();
    AiCard *card = owned.get();
    m_cards.push_back(std::move(owned));
    card->finished = finished;
    card->modelName = m_model.isEmpty() ? QStringLiteral("…") : m_model;

    QWidget *row = new QWidget(m_chatContainer);
    row->setObjectName(QStringLiteral("bubbleRow"));
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(0);

    card->bubble = new QFrame(row);
    card->bubble->setObjectName(QStringLiteral("aiBubble"));
    card->bubble->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    card->layout = new QVBoxLayout(card->bubble);
    card->layout->setContentsMargins(12, 10, 12, 10);
    card->layout->setSpacing(6);

    card->header = makeLabel(QStringLiteral("AI · ") + card->modelName, QStringLiteral("bubbleRoleAi"));
    card->layout->addWidget(card->header);

    card->bodyLayout = new QVBoxLayout;
    card->bodyLayout->setContentsMargins(0, 0, 0, 0);
    card->bodyLayout->setSpacing(6);
    card->layout->addLayout(card->bodyLayout);

    if (!finished) {
        card->loadingLabel = makeLabel(QStringLiteral("Thinking... 0.0s"), QStringLiteral("muted"));
        applyLabelPalette(card->loadingLabel, QColor(QStringLiteral("#1E1E1E")));
        card->layout->addWidget(card->loadingLabel);
        card->loadingActive = true;
        card->loadingElapsed.start();
        card->loadingTimer = new QTimer(this);
        connect(card->loadingTimer, &QTimer::timeout, this, [card]() {
            if (!card->loadingActive || !card->loadingLabel)
                return;
            const double s = card->loadingElapsed.elapsed() / 1000.0;
            card->loadingLabel->setText(QStringLiteral("Thinking... %1s").arg(QString::number(s, 'f', 1)));
        });
        card->loadingTimer->start(100);
    } else {
        card->loadingActive = false;
    }

    card->actions = new QWidget(card->bubble);
    auto *aiActions = new QHBoxLayout(card->actions);
    aiActions->setContentsMargins(0, 4, 0, 0);
    aiActions->setSpacing(4);
    aiActions->addStretch(1);
    QPushButton *aiCopy = new QPushButton(card->bubble);
    aiCopy->setIcon(QIcon(QStringLiteral(":/icons/actions/copy.svg")));
    aiCopy->setObjectName(QStringLiteral("msgCopyButton"));
    aiCopy->setToolTip(QStringLiteral("Copy"));
    aiCopy->setAccessibleName(QStringLiteral("Copy"));
    aiCopy->setCursor(Qt::PointingHandCursor);
    aiCopy->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    connect(aiCopy, &QPushButton::clicked, this, [card]() {
        QApplication::clipboard()->setText(card->text);
    });
    QPushButton *aiRegen = new QPushButton(card->bubble);
    aiRegen->setIcon(QIcon(QStringLiteral(":/icons/actions/regenerate.svg")));
    aiRegen->setObjectName(QStringLiteral("msgRegenButton"));
    aiRegen->setToolTip(QStringLiteral("Regenerate"));
    aiRegen->setAccessibleName(QStringLiteral("Regenerate"));
    aiRegen->setCursor(Qt::PointingHandCursor);
    aiRegen->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    connect(aiRegen, &QPushButton::clicked, this, [this, card]() {
        if (m_client->isGenerating())
            m_client->cancelGeneration();
        const QString regenPrompt = (card && !card->userPrompt.isEmpty()) ? card->userPrompt : m_lastUserPrompt;
        int userIndex = card ? card->userBackendIndex : -1;
        if (card) {
            int cardIndex = -1;
            for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
                if (m_bubbles.at(i).frame == card->bubble) {
                    cardIndex = i;
                    break;
                }
            }
            if (cardIndex >= 0 && cardIndex + 1 < static_cast<int>(m_bubbles.size())) {
                const auto reply = QMessageBox::question(this, QStringLiteral("Regenerate"),
                                                        QStringLiteral("This will discard later messages. Continue?"),
                                                        QMessageBox::Yes | QMessageBox::No);
                if (reply != QMessageBox::Yes)
                    return;
            }
        }
        if (regenPrompt.isEmpty())
            return;
        // Only remove the old reply (and later messages) after the user confirms.
        pushUndoSnapshot();
        if (m_currentCard == card)
            m_currentCard = nullptr;
        int cardIndex = -1;
        for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
            if (m_bubbles.at(i).frame == card->bubble) {
                cardIndex = i;
                break;
            }
        }
        if (cardIndex >= 0) {
            for (int i = static_cast<int>(m_bubbles.size()) - 1; i >= cardIndex; --i) {
                QWidget *row = m_bubbles.at(i).frame ? m_bubbles.at(i).frame->parentWidget() : nullptr;
                if (row) {
                    row->setEnabled(false);
                    row->deleteLater();
                }
                for (int c = static_cast<int>(m_cards.size()) - 1; c >= 0; --c) {
                    if (m_cards.at(c)->bubble == m_bubbles.at(i).frame)
                        m_cards.erase(m_cards.begin() + c);
                }
                m_bubbles.removeAt(i);
            }
        }
        int prefixCount = (userIndex >= 0 ? userIndex : 0);
        if (prefixCount > m_chatMessages.size())
            prefixCount = m_chatMessages.size();
        QJsonArray regenAttachments;
        const int aIdx = (userIndex >= 0 && userIndex < m_chatMessages.size()) ? userIndex : -1;
        if (aIdx >= 0)
            regenAttachments = m_chatMessages.at(aIdx).attachments;
        else {
            // Fallback: find the nearest preceding user message that carried
            // attachments so regenerate still resends the file snapshot.
            for (int i = m_chatMessages.size() - 1; i >= 0; --i) {
                if (m_chatMessages.at(i).role == QStringLiteral("You")
                    && !m_chatMessages.at(i).attachments.isEmpty()) {
                    regenAttachments = m_chatMessages.at(i).attachments;
                    break;
                }
            }
        }
        const QList<SavedMessage> prefix = m_chatMessages.mid(0, prefixCount);
        rewindEngineToMessages(prefix, [this, regenPrompt, prefix, regenAttachments]() {
            saveCurrentSessionFromList(prefix);
            m_suppressUserBubble = true;
            if (m_input)
                m_input->setPlainText(regenPrompt);
            stageAttachments(regenAttachments);
            sendCurrentMessage();
            m_client->fetchStatus();
        });
    });
    aiActions->addWidget(aiCopy);
    aiActions->addWidget(aiRegen);
    QPushButton *aiBranch = new QPushButton(card->bubble);
    aiBranch->setIcon(QIcon(QStringLiteral(":/icons/actions/branch.svg")));
    aiBranch->setObjectName(QStringLiteral("msgBranchButton"));
    aiBranch->setToolTip(QStringLiteral("Branch from here"));
    aiBranch->setAccessibleName(QStringLiteral("Branch from here"));
    aiBranch->setCursor(Qt::PointingHandCursor);
    aiBranch->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
    connect(aiBranch, &QPushButton::clicked, this, [this, card]() {
        int idx = -1;
        for (int i = 0; i < static_cast<int>(m_bubbles.size()); ++i) {
            if (m_bubbles.at(i).frame == card->bubble) {
                idx = i;
                break;
            }
        }
        int backendIdx = idx >= 0 ? m_bubbles.at(idx).backendIndex : -1;
        if (backendIdx < 0 && card)
            backendIdx = card->backendIndex;
        if (backendIdx < 0)
            backendIdx = idx;
        branchFromIndex(backendIdx);
    });
    aiActions->addWidget(aiBranch);
    card->layout->addWidget(card->actions);
    if (!finished)
        card->actions->setVisible(false);

    // The AI bubble stretches to its maximum width (about 88% of the chat).
    rowLayout->addWidget(card->bubble, 1);
    m_chatLayout->insertWidget(m_chatLayout->count() - 1, row);
    m_currentCard = card;
    m_bubbles.append({-1, card->bubble, nullptr, false});
    updateBubbleWidths();
    scrollChatToBottom();
    return card;
}

void MainWindow::rebuildAiBody(AiCard *card)
{
    if (!card)
        return;
    const QList<MdBlock> blocks = parseMarkdownBlocks(card->text);

    // Drop trailing widgets that no longer match the parsed block list.
    for (int i = 0; i < card->bodyWidgets.size(); ++i) {
        const int kind = card->bodyKinds.value(i, -1);
        int expectedKind = 0;
        if (i < blocks.size()) {
            if (blocks.at(i).code)
                expectedKind = 1;
        }
        const bool ok = i < blocks.size() && kind == expectedKind;
        if (!ok) {
            for (int j = i; j < card->bodyWidgets.size(); ++j) {
                card->bodyLayout->removeWidget(card->bodyWidgets.at(j));
                card->bodyWidgets.at(j)->deleteLater();
            }
            while (card->bodyWidgets.size() > i) {
                card->bodyWidgets.removeLast();
                card->bodyKinds.removeLast();
            }
            break;
        }
    }

    for (int i = 0; i < blocks.size(); ++i) {
        const MdBlock &b = blocks.at(i);
        if (i < card->bodyWidgets.size()) {
            // Update in place: no widget churn per token, no flicker.
            if (b.code) {
                QFrame *codeCard = qobject_cast<QFrame *>(card->bodyWidgets.at(i));
                QPlainTextEdit *editor = codeCard
                                             ? codeCard->findChild<QPlainTextEdit *>(QStringLiteral("codeEdit"))
                                             : nullptr;
                if (editor && editor->toPlainText() != b.text) {
                    QTextCursor cur = editor->textCursor();
                    int selStart = cur.selectionStart();
                    int selEnd = cur.selectionEnd();
                    bool hadSel = cur.hasSelection();
                    editor->setPlainText(b.text);
                    QTextCursor nc = editor->textCursor();
                    const int n = b.text.size();
                    if (hadSel) {
                        nc.setPosition(qMin(selStart, n), QTextCursor::MoveAnchor);
                        nc.setPosition(qMin(selEnd, n), QTextCursor::KeepAnchor);
                        editor->setTextCursor(nc);
                    }
                }
                QLabel *langLabel = codeCard ? codeCard->findChild<QLabel *>(QStringLiteral("codeLang")) : nullptr;
                if (langLabel) {
                    const QString lang = b.lang.isEmpty() ? QStringLiteral("code") : b.lang;
                    if (langLabel->text() != lang)
                        langLabel->setText(lang);
                }
            } else {
                QLabel *label = qobject_cast<QLabel *>(card->bodyWidgets.at(i));
                if (label) {
                    const QString html = markdownToHtml(b.text);
                    if (label->text() != html)
                        label->setText(html);
                }
            }
            continue;
        }

        if (b.code) {
            QFrame *codeCard = new QFrame(card->bubble);
            codeCard->setObjectName(QStringLiteral("codeCard"));
            auto *codeLayout = new QVBoxLayout(codeCard);
            codeLayout->setContentsMargins(8, 5, 8, 8);
            codeLayout->setSpacing(4);

            auto *codeHeader = new QHBoxLayout;
            codeHeader->setSpacing(6);
            QLabel *langLabel = makeLabel(b.lang.isEmpty() ? QStringLiteral("code") : b.lang,
                                          QStringLiteral("codeLang"));
            langLabel->setWordWrap(false);
            codeHeader->addWidget(langLabel);
            codeHeader->addStretch(1);
            QPushButton *copyBtn = new QPushButton(codeCard);
            copyBtn->setIcon(QIcon(QStringLiteral(":/icons/actions/copy.svg")));
            copyBtn->setToolTip(QStringLiteral("Copy"));
            copyBtn->setStyleSheet(QStringLiteral("border:none;background:transparent;padding:2px;"));
            copyBtn->setObjectName(QStringLiteral("copyButton"));
            copyBtn->setCursor(Qt::PointingHandCursor);
            copyBtn->setMaximumWidth(64);
            codeHeader->addWidget(copyBtn);
            codeLayout->addLayout(codeHeader);

            QPlainTextEdit *editor = new QPlainTextEdit(codeCard);
            editor->setObjectName(QStringLiteral("codeEdit"));
            editor->setReadOnly(true);
            editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
            editor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            editor->installEventFilter(this);
            if (editor->viewport()) editor->viewport()->installEventFilter(this);
            editor->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            editor->setFrameShape(QFrame::NoFrame);
            applyTextPalette(editor, QColor(QStringLiteral("#1E1E1E")));
            new CamelSyntaxHighlighter(editor->document(), b.lang);
            editor->setPlainText(b.text);
            editor->setFixedHeight(codeEditorHeight(editor, 480, kCodeMaxHeight));
            codeLayout->addWidget(editor);

            QPointer<QPlainTextEdit> captured(editor);
            connect(copyBtn, &QPushButton::clicked, this, [captured]() {
                if (captured)
                    QApplication::clipboard()->setText(captured->toPlainText());
            });

            card->bodyLayout->addWidget(codeCard);
            card->bodyWidgets.append(codeCard);
            card->bodyKinds.append(1);
        } else {
            QLabel *label = new QLabel(card->bubble);
            label->setObjectName(QStringLiteral("bubbleBody"));
            label->setTextFormat(Qt::RichText);
            label->setWordWrap(true);
            label->setTextInteractionFlags(Qt::TextBrowserInteraction);
            label->setOpenExternalLinks(true);
            label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
            label->setAutoFillBackground(false);
            QPalette lp = label->palette();
            lp.setColor(QPalette::WindowText, QColor(QStringLiteral("#E8E8E8")));
            lp.setColor(QPalette::Text, QColor(QStringLiteral("#E8E8E8")));
            label->setPalette(lp);
            label->setText(markdownToHtml(b.text));
            card->bodyLayout->addWidget(label);
            card->bodyWidgets.append(label);
            card->bodyKinds.append(0);
        }
    }
    updateBubbleWidths();
    scrollChatToBottom();
}

void MainWindow::finishCurrentCard()
{
    if (m_currentCard) {
        if (m_currentCard->loadingActive) {
            m_currentCard->loadingActive = false;
            if (m_currentCard->loadingTimer)
                m_currentCard->loadingTimer->stop();
            if (m_currentCard->loadingLabel)
                m_currentCard->loadingLabel->setVisible(false);
        }
        m_currentCard->finished = true;
        if (m_currentCard->actions)
            m_currentCard->actions->setVisible(true);
        m_currentCard = nullptr;
    }
}

void MainWindow::deleteCard(AiCard *card)
{
    if (!card)
        return;
    if (card->loadingActive) {
        card->loadingActive = false;
        if (card->loadingTimer) {
            card->loadingTimer->stop();
            card->loadingTimer->deleteLater();
            card->loadingTimer = nullptr;
        }
        if (card->loadingLabel)
            card->loadingLabel->setVisible(false);
    }
    if (m_currentCard == card)
        m_currentCard = nullptr;
    // Drop the stale bubble reference so width updates never touch a deleted widget.
    for (int i = static_cast<int>(m_bubbles.size()) - 1; i >= 0; --i) {
        if (m_bubbles.at(i).frame == card->bubble)
            m_bubbles.removeAt(i);
    }
    for (int i = 0; i < static_cast<int>(m_cards.size()); ++i) {
        if (m_cards.at(i).get() == card) {
            m_cards.erase(m_cards.begin() + i);
            break;
        }
    }
}

void MainWindow::clearChatArea()
{
    // Leaving a chat always leaves prompt edit mode too.
    if (m_editMode) {
        exitEditMode(false);
        m_editingBubble.clear();
    }
    // Keep the trailing stretch item; delete every widget before it.
    while (m_chatLayout->count() > 1) {
        QLayoutItem *item = m_chatLayout->takeAt(0);
        if (QWidget *w = item->widget())
            delete w;
        delete item;
    }
    m_currentCard = nullptr;
    m_cards.clear();
    m_bubbles.clear();
}

void MainWindow::populateChatFromMessages(const QList<SavedMessage> &messages)
{
    int idx = 0;
    int lastUserIndex = -1;
    QString lastUserPrompt;
    for (const SavedMessage &m : messages) {
        if (m.role == QStringLiteral("You")) {
            addUserMessage(m.content, QStringLiteral("You"), m.attachments);
            if (!m_bubbles.isEmpty())
                m_bubbles.last().backendIndex = idx;
            lastUserIndex = idx;
            lastUserPrompt = m.content;
            ++idx;
        } else if (m.role == QStringLiteral("AI")) {
            if (m.content.isEmpty() && m.thinking.isEmpty()) {
                if (!m.toolCalls.isEmpty()) {
                    QStringList names;
                    for (const QJsonValue &tv : m.toolCalls) {
                        const QJsonObject fn = tv.toObject().value(QStringLiteral("function")).toObject();
                        QString name = fn.value(QStringLiteral("name")).toString();
                        if (name.isEmpty())
                            name = QStringLiteral("tool");
                        names.append(name);
                    }
                    addSystemNote(QStringLiteral("Tool call: ") + names.join(QStringLiteral(", ")));
                }
                ++idx;
                continue;
            }
            AiCard *card = beginAiCard(true);
            card->backendIndex = idx;
            card->userBackendIndex = lastUserIndex;
            card->userPrompt = lastUserPrompt;
            if (!m_bubbles.isEmpty())
                m_bubbles.last().backendIndex = idx;
            card->text = m.content;
            card->thinkingText = m.thinking;
            if (!m.thinking.isEmpty()) {
                card->thinking = makeLabel(QStringLiteral("Thinking\n") + m.thinking.trimmed(),
                                           QStringLiteral("thinkingLabel"));
                applyLabelPalette(card->thinking, QColor(QStringLiteral("#222222")));
                card->layout->insertWidget(1, card->thinking);
            }
            rebuildAiBody(card);
            if (m_currentCard == card)
                m_currentCard = nullptr;
            ++idx;
        } else if (m.role == QStringLiteral("Tool")) {
            const QString label = m.toolName.isEmpty() ? QStringLiteral("Tool result")
                                                       : QStringLiteral("Tool result (") + m.toolName + QStringLiteral(")");
            addSystemNote(label + QStringLiteral("\n") + m.content);
            ++idx;
        } else {
            addSystemNote(m.content);
            ++idx;
        }
    }
}

// ---- Chat flow ---------------------------------------------------------

void MainWindow::sendCurrentMessage()
{
    m_stickToBottom = true;
    if (replayActive() || m_generating || m_sending || m_client->isGenerating() || !m_viewingSavedId.isEmpty())
        return;
    const QString prompt = m_input->toPlainText().trimmed();
    if (prompt.isEmpty() && m_pendingAttachments.isEmpty())
        return;

    // If attachments are staged, read them off the UI thread first.
    if (!m_pendingAttachments.isEmpty() && !m_readingAttachments) {
        m_readingAttachments = true;
        updateComposerState();
        const QList<PendingAttachment> snapshot = m_pendingAttachments;
        QFutureWatcher<QList<PendingAttachment>> *watcher =
            new QFutureWatcher<QList<PendingAttachment>>(this);
        connect(watcher, &QFutureWatcher<QList<PendingAttachment>>::finished, this,
                [this, watcher, prompt]() {
                    const QList<PendingAttachment> result = watcher->result();
                    watcher->deleteLater();
                    m_readingAttachments = false;

                    QStringList errors;
                    for (const PendingAttachment &a : result)
                        if (!a.error.isEmpty())
                            errors.append(a.name + QStringLiteral(": ") + a.error);
                    if (!errors.isEmpty()) {
                        showBanner(errors.join(QStringLiteral("; ")));
                        m_pendingAttachments = result;
                        refreshAttachmentChips();
                        updateComposerState();
                        m_suppressUserBubble = false;
                        return;
                    }

                    QString context;
                    QStringList images;
                    QJsonArray attachMeta;
                    for (const PendingAttachment &a : result) {
                        QJsonObject o;
                        o.insert(QStringLiteral("name"), a.name);
                        o.insert(QStringLiteral("size"), a.size);
                        o.insert(QStringLiteral("isImage"), a.isImage);
                        o.insert(QStringLiteral("path"), a.path);
                        const QString ext = QFileInfo(a.name).suffix().toLower();
                        o.insert(QStringLiteral("extension"), ext);
                        o.insert(QStringLiteral("language"), attachmentLanguage(a.name));
                        // Persist a read-only snapshot of the file content.
                        if (!a.text.isEmpty())
                            o.insert(QStringLiteral("text"), a.text);
                        if (!a.base64.isEmpty())
                            o.insert(QStringLiteral("base64"), a.base64);
                        if (a.isImage) {
                            if (!a.base64.isEmpty())
                                o.insert(QStringLiteral("content"), a.base64);
                        } else {
                            if (!a.text.isEmpty())
                                o.insert(QStringLiteral("content"), a.text);
                        }
                        o.insert(QStringLiteral("readOnly"), true);
                        o.insert(QStringLiteral("temp"), a.path.startsWith(QDir::tempPath()));
                        o.insert(QStringLiteral("snapshot"), true);
                        attachMeta.append(o);
                        if (a.isImage) {
                            if (!m_supportsVision) {
                                showBanner(QStringLiteral("This model does not support images. Remove the image attachment."));
                                m_pendingAttachments = result;
                                refreshAttachmentChips();
                                updateComposerState();
                                m_suppressUserBubble = false;
                                return;
                            }
                            images.append(a.base64);
                        } else {
                            if (context.isEmpty())
                                context = QStringLiteral("Context from attached files:\n");
                            context += QStringLiteral("--- %1 ---\n%2\n\n").arg(a.name, a.text);
                        }
                    }

                    // Size / context warning.
                    qint64 totalBytes = 0;
                    for (const PendingAttachment &a : result)
                        totalBytes += a.size;
                    const int window = m_contextBar ? m_contextBar->maximum() : 0;
                    Q_UNUSED(window);
                    if (totalBytes > 200 * 1024) {
                        const auto reply = QMessageBox::question(
                            this, QStringLiteral("Large attachment"),
                            QStringLiteral("Attachments total %1 KB. Send anyway?").arg(totalBytes / 1024),
                            QMessageBox::Yes | QMessageBox::No);
                        if (reply != QMessageBox::Yes) {
                            m_pendingAttachments = result;
                            refreshAttachmentChips();
                            updateComposerState();
                            m_suppressUserBubble = false;
                            return;
                        }
                    }

                    m_lastReadAttachments = result;
                    m_pendingAttachments.clear();
                    refreshAttachmentChips();
                    sendCurrentMessageWithData(prompt, context, images, attachMeta);
                });
        watcher->setFuture(QtConcurrent::run([snapshot]() {
            QList<PendingAttachment> out = snapshot;
            for (PendingAttachment &a : out) {
                QFileInfo fi(a.path);
                if (fi.exists())
                    a.size = fi.size();
                static const QStringList imageExts = {QStringLiteral("png"), QStringLiteral("jpg"),
                                                     QStringLiteral("jpeg"), QStringLiteral("gif"),
                                                     QStringLiteral("bmp"), QStringLiteral("webp")};
                // Prefer an already-captured snapshot over re-reading from disk.
                if (!a.base64.isEmpty())
                    a.isImage = true;
                else if (!a.text.isEmpty())
                    a.isImage = false;
                else {
                    const QString ext = fi.suffix().toLower();
                    a.isImage = imageExts.contains(ext);
                }
                if (a.isImage) {
                    if (a.base64.isEmpty()) {
                        QFile f(a.path);
                        if (f.open(QIODevice::ReadOnly)) {
                            a.base64 = QString::fromLatin1(f.readAll().toBase64());
                            a.error.clear();
                        } else {
                            a.error = QStringLiteral("Cannot read file");
                        }
                    } else {
                        a.error.clear();
                    }
                } else {
                    if (!a.text.isEmpty()) {
                        a.error.clear();
                        continue;
                    }
                    QFile f(a.path);
                    if (!f.open(QIODevice::ReadOnly)) {
                        a.error = QStringLiteral("Cannot read file");
                        continue;
                    }
                    QByteArray raw = f.readAll();
                    if (raw.size() > 200 * 1024) {
                        a.error = QStringLiteral("File too large (>200 KB)");
                        continue;
                    }
                    if (raw.contains('\0')) {
                        a.error = QStringLiteral("Binary file not supported");
                        continue;
                    }
                    QStringDecoder decoder(QStringDecoder::Utf8);
                    const QString text = decoder(raw);
                    if (decoder.hasError()) {
                        a.error = QStringLiteral("Not a text file (invalid UTF-8)");
                        continue;
                    }
                    a.text = text;
                }
            }
            return out;
        }));
        return;
    }

    sendCurrentMessageWithData(prompt, QString(), QStringList(), QJsonArray());
}

void MainWindow::sendCurrentMessageWithData(const QString &prompt, const QString &context,
                                           const QStringList &images, const QJsonArray &attachments)
{
    m_stickToBottom = true;
    if (replayActive() || m_generating || m_sending || m_client->isGenerating() || !m_viewingSavedId.isEmpty())
        return;

    m_pendingPrompt = prompt;
    m_lastUserPrompt = prompt;
    m_gotDone = false;

    // Optimistic UI: show the user bubble and an AI placeholder immediately.
    const int baseIndex = m_backendMsgCount;
    if (!m_suppressUserBubble)
        addUserMessage(prompt, QStringLiteral("You · ") + QTime::currentTime().toString(QStringLiteral("HH:mm")),
                       attachments);
    if (!m_suppressUserBubble && !m_bubbles.isEmpty())
        m_bubbles.last().backendIndex = baseIndex;
    beginAiCard();
    if (!m_bubbles.isEmpty())
        m_bubbles.last().backendIndex = baseIndex + 1;
    if (m_currentCard) {
        m_currentCard->userBackendIndex = baseIndex;
        m_currentCard->userPrompt = prompt;
    }
    // Track attachments on the in-memory transcript for save/resume.
    SavedMessage sm;
    sm.role = QStringLiteral("You");
    sm.content = prompt;
    sm.context = context;
    sm.images = images;
    sm.attachments = attachments;
    m_chatMessages.append(sm);
    m_input->clear();
    refreshContextMeter(false);

    m_client->sendChat(prompt, context, images, attachments);
    m_suppressUserBubble = false;
    if (!m_client->isGenerating()) {
        m_pendingPrompt.clear();
        showBanner(QStringLiteral("Could not start the request. Is the engine running?"));
        m_pendingAttachments = m_lastReadAttachments;
        refreshAttachmentChips();
        return;
    }
    m_sending = true;
    updateComposerState();
    logConsole(QStringLiteral("Sending %1 chars ...").arg(prompt.size()), ConsoleView::Info);
}

void MainWindow::onChatStarted()
{
    if (m_replayMode)
        return;
    if (m_pendingPrompt.isEmpty())
        return;
    const QString prompt = m_pendingPrompt;
    m_pendingPrompt.clear();
    m_sessionLoaded = true;
    if (!m_currentCard) {
        if (!m_suppressUserBubble)
            addUserMessage(prompt, QStringLiteral("You · ") + QTime::currentTime().toString(QStringLiteral("HH:mm")));
        beginAiCard();
    }
    if (m_input->toPlainText().trimmed() == prompt)
        m_input->clear();
    m_gotDone = false;
    setGeneratingUi(true);
    logConsole(QStringLiteral("Chat started."), ConsoleView::Info);
}

void MainWindow::cancelCurrent()
{
    if (replayActive()) {
        m_replayAbort = true;
        m_pendingReplaySync = false;
        logConsole(QStringLiteral("Replay cancelled."), ConsoleView::Warning);
    }
    m_client->cancelGeneration();
    logConsole(QStringLiteral("Cancel requested."), ConsoleView::Info);
}

bool MainWindow::replayActive() const
{
    return m_replayMode || m_pendingReplayStart;
}

void MainWindow::pushUndoSnapshot()
{
    if (m_restoringUndo)
        return;
    ChatSnapshot snap;
    snap.messages = m_chatMessages;
    snap.currentSavedId = m_currentSavedId;
    snap.viewingSavedId = m_viewingSavedId;
    m_undoStack.append(snap);
    if (m_undoStack.size() > 20)
        m_undoStack.removeFirst();
}

void MainWindow::restoreChatSnapshot(const ChatSnapshot &snap)
{
    clearChatArea();
    m_currentCard = nullptr;
    m_chatMessages = snap.messages;
    m_currentSavedId = snap.currentSavedId;
    m_viewingSavedId = snap.viewingSavedId;
    populateChatFromMessages(snap.messages);
    updateSessionList();
    m_ctxSessionLabel->setText(QStringLiteral("Session: restored"));
    refreshContextMeter(true);
}

void MainWindow::undoLastChange()
{
    if (m_undoStack.isEmpty() || replayActive() || m_generating || m_sending)
        return;
    ChatSnapshot snap = m_undoStack.last();
    m_undoStack.removeLast();
    m_restoringUndo = true;
    restoreChatSnapshot(snap);
    m_restoringUndo = false;
    // Rebuild the engine history from the restored transcript.
    if (!snap.messages.isEmpty())
        rewindEngineToMessages(snap.messages, [this]() { m_client->fetchStatus(); });
    else {
        m_client->postNewChat();
        m_client->fetchStatus();
    }
}

void MainWindow::branchFromIndex(int index)
{
    m_stickToBottom = true;
    if (replayActive() || m_generating || m_sending)
        return;
    if (index >= 0 && index + 1 < static_cast<int>(m_chatMessages.size())) {
        const auto reply = QMessageBox::question(this, QStringLiteral("Branch"),
                                                QStringLiteral("Branch from here and discard the tail in the new chat?"),
                                                QMessageBox::Yes | QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return;
    }
    pushUndoSnapshot();
    if (index < 0) {
        startNewChat();
        return;
    }
    int prefixCount = index + 1;
    if (prefixCount > m_chatMessages.size())
        prefixCount = m_chatMessages.size();
    if (prefixCount <= 0) {
        startNewChat();
        return;
    }
    const QList<SavedMessage> prefix = m_chatMessages.mid(0, prefixCount);

    clearChatArea();
    m_currentCard = nullptr;
    m_sessionLoaded = true;
    m_pendingSessionSave = false;
    m_pendingPrompt.clear();
    m_gotDone = false;
    m_viewingSavedId.clear();
    m_currentSavedId.clear();
    m_restoringUnsaved = false;
    clearPendingPanel();
    m_input->clear();
    m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
    m_viewingBar->setVisible(false);
    m_ctxSessionLabel->setText(QStringLiteral("Session: branch"));
    m_chatMessages = prefix;

    rewindEngineToMessages(prefix, [this, prefix]() {
        populateChatFromMessages(prefix);
        m_chatMessages = prefix;
        m_ctxSessionLabel->setText(QStringLiteral("Session: branch (%1 messages)").arg(prefix.size()));
        scrollChatToBottom();
        m_client->fetchStatus();
    });
}

void MainWindow::startNewChat()
{
    m_stickToBottom = true;
    if (replayActive() || m_generating || m_sending)
        return;
    clearChatArea();
    m_currentCard = nullptr;
    m_sessionLoaded = false;
    m_pendingSessionSave = false;
    m_pendingPrompt.clear();
    m_gotDone = false;
    m_viewingSavedId.clear();
    m_currentSavedId.clear();
    m_restoringUnsaved = false;
    m_chatMessages.clear();
    clearPendingPanel();
    m_input->clear();
    m_input->setPlaceholderText(QStringLiteral("Send a message to the model…  (Enter sends, Shift+Enter adds a line)"));
    m_viewingBar->setVisible(false);
    m_ctxSessionLabel->setText(QStringLiteral("Session: new chat"));
    refreshContextMeter(true);
    updateComposerState();
    updateSessionList();

    m_waitingForNewAck = true;
    m_client->postNewChat();
    logConsole(QStringLiteral("New chat requested."), ConsoleView::Info);
}

void MainWindow::attachFile()
{
    QMenu menu(this);
    QAction *newFile = menu.addAction(QStringLiteral("Make a new file"));
    QAction *importFile = menu.addAction(QStringLiteral("Import from your device"));
    QAction *chosen = menu.exec(QCursor::pos());
    if (chosen == newFile) {
        AlpacaEditor editor(this);
        editor.setContent(QString(), QStringLiteral("untitled.txt"), -1);
        connect(&editor, &AlpacaEditor::contentSaved, this, [this, &editor](const QString &name, const QString &content, int attachmentIndex) {
            PendingAttachment a;
            a.path.clear();
            a.name = name;
            a.size = content.toUtf8().size();
            a.isImage = false;
            a.text = content;
            a.base64.clear();
            a.extension = QFileInfo(name).suffix().toLower();
            int idx = attachmentIndex;
            if (idx >= 0 && idx < m_pendingAttachments.size()) {
                m_pendingAttachments[idx] = a;
            } else {
                m_pendingAttachments.append(a);
                idx = m_pendingAttachments.size() - 1;
                editor.setAttachmentIndex(idx);
            }
            refreshAttachmentChips();
        });
        editor.exec();
        return;
    }
    if (chosen != importFile)
        return;
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, QStringLiteral("Attach files"), QString(),
        QStringLiteral("All files (*);;Text files (*.txt *.md *.json *.csv *.log);;Images (*.png *.jpg *.jpeg *.gif *.bmp *.webp)"));
    if (paths.isEmpty())
        return;
    for (const QString &path : paths) {
        QFileInfo fi(path);
        PendingAttachment a;
        a.path = path;
        a.name = fi.fileName();
        a.size = fi.size();
        a.extension = fi.suffix().toLower();
        m_pendingAttachments.append(a);
    }
    refreshAttachmentChips();
    m_input->setFocus();
}

void MainWindow::removeAttachment(int index)
{
    if (index < 0 || index >= m_pendingAttachments.size())
        return;
    m_pendingAttachments.removeAt(index);
    refreshAttachmentChips();
}

void MainWindow::deleteSavedSessionById(const QString &id)
{
    deleteSavedSession(id);
}

void MainWindow::stageAttachmentFiles(const QStringList &paths)
{
    m_pendingAttachments.clear();
    for (const QString &p : paths) {
        PendingAttachment a;
        a.path = p;
        a.name = QFileInfo(p).fileName();
        a.size = QFileInfo(p).size();
        a.extension = QFileInfo(p).suffix().toLower();
        m_pendingAttachments.append(a);
    }
    refreshAttachmentChips();
}

void MainWindow::stageAttachments(const QJsonArray &attachments)
{
    m_pendingAttachments.clear();
    for (const QJsonValue &v : attachments) {
        const QJsonObject o = v.toObject();
        PendingAttachment a;
        a.path = o.value(QStringLiteral("path")).toString();
        a.name = o.value(QStringLiteral("name")).toString();
        a.size = o.value(QStringLiteral("size")).toVariant().toLongLong();
        a.isImage = o.value(QStringLiteral("isImage")).toBool(false);
        // Restore the saved read-only snapshot so regenerate/edit can resend
        // it without touching the original file on disk.
        a.text = o.value(QStringLiteral("text")).toString();
        a.base64 = o.value(QStringLiteral("base64")).toString();
        const QString content = o.value(QStringLiteral("content")).toString();
        if (a.isImage) {
            if (a.base64.isEmpty() && !content.isEmpty())
                a.base64 = content;
        } else {
            if (a.text.isEmpty() && !content.isEmpty())
                a.text = content;
        }
        if (a.extension.isEmpty())
            a.extension = o.value(QStringLiteral("extension")).toString();
        if (a.extension.isEmpty())
            a.extension = QFileInfo(a.name).suffix().toLower();
        if (!a.isImage && a.base64.isEmpty() && !a.text.isEmpty())
            a.isImage = false;
        if (a.isImage && a.base64.isEmpty() && !a.path.isEmpty()) {
            // fall back to extension-based detection only; content may be re-read
        }
        const QString ext = a.extension.isEmpty() ? QFileInfo(a.path).suffix().toLower() : a.extension;
        static const QStringList imageExts = {QStringLiteral("png"), QStringLiteral("jpg"),
                                             QStringLiteral("jpeg"), QStringLiteral("gif"),
                                             QStringLiteral("bmp"), QStringLiteral("webp")};
        if (ext.isEmpty() == false && imageExts.contains(ext) && !a.isImage)
            a.isImage = true;
        m_pendingAttachments.append(a);
    }
    refreshAttachmentChips();
}

void MainWindow::refreshAttachmentChips()
{
    if (!m_attachmentBar || !m_attachmentStrip || !m_attachmentLayout)
        return;
    // Clear existing chips.
    while (m_attachmentLayout->count() > 0) {
        QLayoutItem *child = m_attachmentLayout->takeAt(0);
        if (child->widget())
            child->widget()->deleteLater();
        delete child;
    }
    for (int i = 0; i < m_pendingAttachments.size(); ++i) {
        const PendingAttachment &a = m_pendingAttachments.at(i);
        QFrame *chip = new QFrame(m_attachmentStrip);
        chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        chip->setStyleSheet(QStringLiteral("QFrame { border:1px solid #555; background:#2A2A2A; color:#E8E8E8; border-radius:4px; }"));
        auto *cl = new QHBoxLayout(chip);
        cl->setContentsMargins(6, 2, 4, 2);
        cl->setSpacing(4);
        const QString sizeText = a.size > 0
            ? (a.size < 1024 ? QStringLiteral(" (%1 B)").arg(a.size)
                              : QStringLiteral(" (%1 KB)").arg(a.size / 1024))
            : QString();
        QLabel *lbl = new QLabel(a.name + sizeText, chip);
        lbl->setStyleSheet(QStringLiteral("color:#E8E8E8; font-size:11px;"));
        lbl->setCursor(Qt::PointingHandCursor);
        const QString path = a.path;
        cl->addWidget(lbl);
        // circular close button
        QPushButton *x = new QPushButton(QStringLiteral("×"), chip);
        x->setFixedSize(16, 16);
        x->setCursor(Qt::PointingHandCursor);
        x->setStyleSheet(QStringLiteral(
            "QPushButton { border:none; border-radius:8px; background:transparent; color:#A0A0A0; font-size:11px; padding:0; }"
            "QPushButton:hover { background:#444; color:#E8E8E8; }"));
        const int idx = i;
        connect(x, &QPushButton::clicked, this, [this, idx]() { removeAttachment(idx); });
        cl->addWidget(x);
        m_attachmentLayout->addWidget(chip);
    }
    if (m_attachmentLayout)
        m_attachmentLayout->activate();
    if (m_attachmentStrip) {
        const QSize hint = m_attachmentLayout ? m_attachmentLayout->sizeHint() : QSize();
        if (hint.isValid() && !hint.isEmpty())
            m_attachmentStrip->setFixedSize(hint);
        else
            m_attachmentStrip->setFixedSize(0, m_attachmentStrip->minimumHeight());
    }
    if (m_attachmentBar) {
        m_attachmentBar->updateGeometry();
        m_attachmentBar->setVisible(!m_pendingAttachments.isEmpty());
    }
    scheduleContextUpdate();
}

void MainWindow::onTokenReceived(const QString &text)
{
    if (m_replayMode)
        return;
    if (!m_currentCard)
        beginAiCard();
    if (m_currentCard && m_currentCard->loadingActive) {
        m_currentCard->loadingActive = false;
        if (m_currentCard->loadingTimer)
            m_currentCard->loadingTimer->stop();
        if (m_currentCard->loadingLabel)
            m_currentCard->loadingLabel->setVisible(false);
    }
    m_streamPendingText += text;
    if (!m_streamFlushTimer->isActive())
        m_streamFlushTimer->start();
}

void MainWindow::onThinkingReceived(const QString &text)
{
    if (m_replayMode)
        return;
    if (m_viewingSavedId.isEmpty() && m_pendingPrompt.isEmpty() && !m_currentCard && !m_generating) {
        // Late/early thinking before chatStarted: wait for the stream start.
        return;
    }
    if (!m_currentCard)
        beginAiCard();
    if (m_currentCard->loadingActive) {
        m_currentCard->loadingActive = false;
        if (m_currentCard->loadingTimer)
            m_currentCard->loadingTimer->stop();
        if (m_currentCard->loadingLabel)
            m_currentCard->loadingLabel->setVisible(false);
    }
    m_currentCard->thinkingText += text;
    if (!m_currentCard->thinking) {
        m_currentCard->thinking = makeLabel(QString(), QStringLiteral("thinkingLabel"));
        applyLabelPalette(m_currentCard->thinking, QColor(QStringLiteral("#222222")));
        m_currentCard->layout->insertWidget(1, m_currentCard->thinking);
    }
    m_currentCard->thinking->setText(QStringLiteral("Thinking\n") + m_currentCard->thinkingText.trimmed());
    m_currentCard->thinking->setVisible(true);
    logConsole(QStringLiteral("[thinking] ") + text.trimmed(), ConsoleView::Thinking);
    scrollChatToBottom();
    refreshContextMeter(false);
}

void MainWindow::onStatsReceived(const ChatStats &stats)
{
    const QString line = QStringLiteral("%1 in · %2 out · %3 tok/s · %4 ms")
                             .arg(stats.in).arg(stats.out)
                             .arg(QString::number(stats.tokS, 'f', 1))
                             .arg(stats.elapsedMs);
    m_totalPrompt += stats.in;
    m_totalCompletion += stats.out;
    ++m_totalReplies;
    m_lastStatsLine = line;
    logConsole(QStringLiteral("[stats] ") + line, ConsoleView::Stats);
    if (m_currentCard) {
        if (!m_currentCard->stats) {
            m_currentCard->stats = makeLabel(QString(), QStringLiteral("statsLabel"));
            m_currentCard->layout->addWidget(m_currentCard->stats);
        }
        m_currentCard->statsText = line;
        m_currentCard->stats->setText(line);
        m_currentCard->stats->setVisible(true);
    }
    // Engine-reported token counts are real: they replace the stream estimate.
    if (stats.in + stats.out > 0) {
        m_ctxHasReal = true;
        m_ctxRealUsed = stats.in + stats.out;
        m_ctxRealBaseline = localTranscriptTokens() + localStreamTokens();
        refreshContextMeter(false);
    }
    m_client->fetchStatus();
}

void MainWindow::onChatError(const QString &message)
{
    if (m_streamFlushTimer && m_streamFlushTimer->isActive())
        m_streamFlushTimer->stop();
    if (!m_streamPendingText.isEmpty() && m_currentCard) {
        m_currentCard->text += m_streamPendingText;
        m_streamPendingText.clear();
        rebuildAiBody(m_currentCard);
    }
    if (replayActive())
        m_replayAbort = true;
    logConsole(QStringLiteral("[error] ") + message, ConsoleView::Error);
    if (!m_pendingPrompt.isEmpty()) {
        // The stream never opened (for example HTTP 409 or connection refused).
        showBanner(QStringLiteral("Chat failed: ") + message);
        return;
    }
    if (m_currentCard) {
        m_currentCard->errorText += (m_currentCard->errorText.isEmpty() ? QString() : QStringLiteral("\n")) + message;
        if (!m_currentCard->errorLabel) {
            m_currentCard->errorLabel = makeLabel(QString(), QStringLiteral("errorText"));
            applyLabelPalette(m_currentCard->errorLabel, QColor(QStringLiteral("#222222")));
            m_currentCard->layout->addWidget(m_currentCard->errorLabel);
        }
        m_currentCard->errorLabel->setText(m_currentCard->errorText);
        m_currentCard->errorLabel->setVisible(true);
        if (!m_currentCard->thinking && m_currentCard->bodyWidgets.isEmpty()
            && !m_currentCard->text.trimmed().isEmpty()) {
            rebuildAiBody(m_currentCard);
        }
    } else {
        showBanner(QStringLiteral("Engine error: ") + message);
    }
    scrollChatToBottom();
}

void MainWindow::onChatDone()
{
    if (m_streamFlushTimer && m_streamFlushTimer->isActive())
        m_streamFlushTimer->stop();
    if (!m_streamPendingText.isEmpty() && m_currentCard) {
        m_currentCard->text += m_streamPendingText;
        m_streamPendingText.clear();
        rebuildAiBody(m_currentCard);
    }
    logConsole(QStringLiteral("[done]"), ConsoleView::Success);
    m_gotDone = true;
    if (m_currentCard)
        m_currentCard->finished = true;
    refreshContextMeter(false);
    if (m_viewingSavedId.isEmpty()) {
        if (m_replayMode) {
            // Keep in-memory transcript in sync without saving partial replay state.
            m_client->fetchSession();
        } else {
            // Ask the engine for its saved transcript to confirm and persist.
            m_pendingSessionSave = true;
            m_client->fetchSession();
        }
    }
    m_client->fetchStatus();
}

void MainWindow::onGenerationFinished()
{
    if (m_replayMode) {
        m_replayIndex++;
        if (m_replayIndex < m_replayPrompts.size()) {
            m_ctxSessionLabel->setText(QStringLiteral("Replaying %1 of %2...").arg(m_replayIndex + 1).arg(m_replayPrompts.size()));
            m_client->sendChat(m_replayPrompts.at(m_replayIndex));
        } else {
            m_replayMode = false;
            m_pendingReplaySync = false;
            if (m_replayAbort) {
                restoreChatSnapshot(m_replaySnapshot);
                m_replayAbort = false;
                m_replayThen = nullptr;
                m_replayPrompts.clear();
                m_replayIndex = 0;
                m_client->fetchStatus();
                return;
            }
            auto cb = m_replayThen;
            m_replayThen = nullptr;
            m_replayPrompts.clear();
            m_replayIndex = 0;
            m_client->fetchSession();
            if (cb)
                cb();
        }
        m_client->fetchStatus();
        return;
    }
    const bool neverStarted = !m_pendingPrompt.isEmpty();
    if (neverStarted)
        m_pendingPrompt.clear();
    m_sending = false;
    if (!m_gotDone)
        m_pendingSessionSave = false;
    setGeneratingUi(false);
    finishCurrentCard();
    if (!neverStarted)
        scrollChatToBottom();
    m_client->fetchStatus();
    if (!m_pendingResumeId.isEmpty()) {
        const QString id = m_pendingResumeId;
        m_pendingResumeId.clear();
        QTimer::singleShot(0, this, [this, id]() { loadSavedSession(id); });
    }
}
// ---- Console -----------------------------------------------------------

void MainWindow::logConsole(const QString &line, int kind)
{
    if (!m_console)
        return;
    m_console->appendLine(line, static_cast<ConsoleView::Kind>(kind));
}

void MainWindow::logConsoleStatus(const QJsonObject &status)
{
    const double used = status.value(QStringLiteral("context_tokens")).toDouble(0);
    const double limit = status.value(QStringLiteral("context_limit")).toDouble(
        status.value(QStringLiteral("context_window")).toDouble(0));
    const int pct = limit > 0 ? int(std::lround(used * 100.0 / limit)) : 0;
    m_console->appendLine(QStringLiteral("Backend:    ") + m_backend, ConsoleView::Output);
    m_console->appendLine(QStringLiteral("Server:     ") + kBaseUrl, ConsoleView::Output);
    m_console->appendLine(QStringLiteral("Model:      ") + m_model, ConsoleView::Output);
    m_console->appendLine(QStringLiteral("Abilities:  vision=%1  thinking=%2  tools=%3")
                              .arg(m_supportsVision ? QStringLiteral("yes") : QStringLiteral("no"),
                                   m_supportsThinking ? QStringLiteral("yes") : QStringLiteral("no"),
                                   m_supportsTools ? QStringLiteral("yes") : QStringLiteral("no")),
                          ConsoleView::Output);
    m_console->appendLine(QStringLiteral("Context:    ~%1 / %2 tokens (%3%)")
                              .arg(qRound(used)).arg(qRound(limit)).arg(pct),
                          ConsoleView::Output);
    m_console->appendLine(QStringLiteral("Chat:       %1 messages")
                              .arg(m_lastStatus.value(QStringLiteral("messages")).toInt(0)),
                          ConsoleView::Output);
    m_console->appendLine(QStringLiteral("Generating: %1")
                              .arg(status.value(QStringLiteral("generating")).toBool(false)
                                       ? QStringLiteral("yes")
                                       : QStringLiteral("no")),
                          ConsoleView::Output);
}

void MainWindow::printConsoleHelp()
{
    const QStringList lines = {
        QStringLiteral("Console commands:"),
        QStringLiteral("  :help, :h            this help"),
        QStringLiteral("  :clear, :cls         clear the console"),
        QStringLiteral("  :status              backend, model, abilities, context, messages"),
        QStringLiteral("  :tokens, :usage      context and token totals for this run"),
        QStringLiteral("  :stop                stop the reply that is generating now"),
        QStringLiteral("  :switch, :model <n>  switch the model"),
        QStringLiteral("  :models, :ls         list the models of this backend"),
        QStringLiteral("  :show, :info [model] capabilities of a model (Ollama /api/show)"),
        QStringLiteral("  :ps                  models loaded in Ollama memory"),
        QStringLiteral("  :writes on|off       allow the file write tools"),
        QStringLiteral("  :thinking on|off     thinking mode (needs a thinking model)"),
        QStringLiteral("  :tools on|off        tool calling (needs a tools model)"),
        QStringLiteral("  :system [text|clear] show or set the system prompt"),
        QStringLiteral("  :set [key value]     temp, top_p, top_k, ctx (with no value: show all)"),
        QStringLiteral("  :cost, :price, :budget  tokens, prices and budget from config.json"),
        QStringLiteral("  :ctx, :dump          show the chat messages (GET /session)"),
        QStringLiteral("  :backend <name>      ollama | openrouter | openai"),
        QStringLiteral("  :new                 start a new chat (POST /new)"),
        QStringLiteral("  :compact, :trash, :export  not available through --api"),
        QStringLiteral(""),
        QStringLiteral("Commands go to POST /command first. This engine has no /command route, so Camel runs"),
        QStringLiteral("them through the endpoints and daemon that ollama-tui --api does expose."),
    };
    for (const QString &l : lines)
        m_console->appendLine(l, l.startsWith(QStringLiteral("Console commands")) ? ConsoleView::Output
                                                                                  : ConsoleView::Muted);
}

void MainWindow::printConsoleModels()
{
    const QStringList list = m_modelsByBackend.value(m_backend);
    if (list.isEmpty()) {
        m_console->appendLine(QStringLiteral("No models listed for %1.").arg(m_backend), ConsoleView::Muted);
        return;
    }
    m_console->appendLine(QStringLiteral("%1 model(s) for %2:").arg(list.size()).arg(m_backend),
                          ConsoleView::Output);
    for (const QString &name : list) {
        const QString prefix = (name == m_model) ? QStringLiteral("  * ") : QStringLiteral("    ");
        m_console->appendLine(prefix + name, ConsoleView::Output);
    }
}

QString MainWindow::formattedCost(double usd) const
{
    return money(usd);
}

void MainWindow::sendConsoleCommand()
{
    const QString raw = m_consoleInput->text().trimmed();
    if (raw.isEmpty())
        return;
    m_consoleInput->clear();
    if (m_consoleHistory.isEmpty() || m_consoleHistory.last() != raw)
        m_consoleHistory.append(raw);
    if (m_consoleHistory.size() > 200)
        m_consoleHistory.removeFirst();
    m_consoleHistoryPos = m_consoleHistory.size();

    m_console->appendLine(QStringLiteral("> ") + raw, ConsoleView::Prompt);

    const QString first = raw.section(QLatin1Char(' '), 0, 0).toLower();
    if (first == QStringLiteral(":clear") || first == QStringLiteral(":cls")) {
        m_console->clear();
        return;
    }
    if (first == QStringLiteral(":help") || first == QStringLiteral(":h") || first == QStringLiteral(":?")
        || first == QStringLiteral(":")) {
        printConsoleHelp();
        return;
    }
    if (first == QStringLiteral(":close") || first == QStringLiteral(":quit") || first == QStringLiteral(":exit")) {
        if (m_consolePanel->isVisible())
            toggleConsolePanel();
        return;
    }
    // Always probe /command first: a newer engine answers it directly.
    m_client->postCommand(raw);
}

void MainWindow::onCommandFinished(const QString &command, bool ok, int httpStatus, const QString &message)
{
    if (ok) {
        const QStringList lines = message.split(QLatin1Char('\n'));
        for (const QString &l : lines)
            m_console->appendLine(l, ConsoleView::Output);
        m_client->fetchStatus();
        return;
    }
    if (httpStatus == 404) {
        m_console->appendLine(QStringLiteral("No /command route on this engine; using the API bridge."),
                              ConsoleView::Muted);
        handleLocalCommand(command);
        return;
    }
    m_console->appendLine(QStringLiteral("✗ Command failed: ") + message, ConsoleView::Error);
}

void MainWindow::handleLocalCommand(const QString &line)
{
    const QString trimmed = line.trimmed();
    const QString first = trimmed.section(QLatin1Char(' '), 0, 0);
    const QString cmd = first.mid(1).toLower(); // drop the leading ':'
    const QString arg = trimmed.mid(first.size()).trimmed();
    const bool busy = m_generating || m_sending || m_client->isGenerating();

    auto postConfigAndLog = [this](const QJsonObject &body, const QString &what) {
        m_client->postConfig(body);
        m_console->appendLine(QStringLiteral("Sending %1 via POST /config …").arg(what), ConsoleView::Command);
    };

    if (cmd == QStringLiteral("status")) {
        m_consoleStatusPending = true;
        m_client->fetchStatus();
        m_console->appendLine(QStringLiteral("GET /status …"), ConsoleView::Muted);
        return;
    }
    if (cmd == QStringLiteral("tokens") || cmd == QStringLiteral("usage")) {
        const double used = m_lastStatus.value(QStringLiteral("context_tokens")).toDouble(0);
        const double limit = m_lastStatus.value(QStringLiteral("context_limit")).toDouble(
            m_lastStatus.value(QStringLiteral("context_window")).toDouble(0));
        const int pct = limit > 0 ? int(std::lround(used * 100.0 / limit)) : 0;
        m_console->appendLine(QStringLiteral("Context: ~%1 / %2 tokens (%3%)")
                                  .arg(qRound(used)).arg(qRound(limit)).arg(pct),
                              ConsoleView::Output);
        m_console->appendLine(QStringLiteral("Tokens in this run: %1 in, %2 out (%3 calls)")
                                  .arg(m_totalPrompt).arg(m_totalCompletion).arg(m_totalReplies),
                              ConsoleView::Stats);
        if (!m_lastStatsLine.isEmpty())
            m_console->appendLine(QStringLiteral("Last reply: ") + m_lastStatsLine, ConsoleView::Stats);
        return;
    }
    if (cmd == QStringLiteral("stop")) {
        if (busy) {
            cancelCurrent();
            m_console->appendLine(QStringLiteral("✓ Stopped the reply."), ConsoleView::Success);
        } else {
            m_console->appendLine(QStringLiteral("Nothing is being generated right now."), ConsoleView::Muted);
        }
        return;
    }
    if (cmd == QStringLiteral("switch") || cmd == QStringLiteral("model")) {
        if (arg.isEmpty()) {
            m_console->appendLine(QStringLiteral("Current model: ") + m_model, ConsoleView::Output);
            m_console->appendLine(QStringLiteral("Use :switch <name> or pick one in Model Manager."), ConsoleView::Muted);
            return;
        }
        if (busy) {
            m_console->appendLine(QStringLiteral("✗ Cannot change model while generating."), ConsoleView::Error);
            return;
        }
        if (arg == m_model) {
            m_console->appendLine(QStringLiteral("Already using ") + arg + QStringLiteral("."), ConsoleView::Muted);
            return;
        }
        m_model = arg;
        m_capsKnown = false;
        m_capsCheckedModel.clear();
        {
            QSignalBlocker b(m_modelCombo);
            if (m_modelCombo->findText(arg) < 0)
                m_modelCombo->addItem(arg);
            m_modelCombo->setCurrentIndex(m_modelCombo->findText(arg));
        }
        QJsonObject body;
        body.insert(QStringLiteral("model"), arg);
        postConfigAndLog(body, QStringLiteral("model ") + arg);
        updateModelInfoLabels();
        return;
    }
    if (cmd == QStringLiteral("models") || cmd == QStringLiteral("ls")) {
        if (m_modelsByBackend.value(m_backend).isEmpty()) {
            m_consoleModelsPending = true;
            m_console->appendLine(QStringLiteral("Fetching models for %1 …").arg(m_backend), ConsoleView::Muted);
            refreshModelListForBackend(false);
        } else {
            printConsoleModels();
        }
        return;
    }
    if (cmd == QStringLiteral("show") || cmd == QStringLiteral("info")) {
        const QString model = arg.isEmpty() ? m_model : arg;
        if (model.isEmpty()) {
            m_console->appendLine(QStringLiteral("usage: :show [model]"), ConsoleView::Muted);
            return;
        }
        if (m_backend == QStringLiteral("ollama")) {
            m_consoleShowModel = model;
            m_console->appendLine(QStringLiteral("Asking Ollama /api/show for %1 …").arg(model), ConsoleView::Muted);
            m_client->fetchModelCapabilities(model);
        } else {
            const QString key = m_backend + QLatin1Char('|') + model;
            if (m_cloudModelIndex.contains(key)) {
                const CloudModel info = m_cloudModelIndex.value(key);
                m_console->appendLine(QStringLiteral("Model:    ") + info.id, ConsoleView::Output);
                m_console->appendLine(QStringLiteral("Backend:  ") + m_backend, ConsoleView::Output);
                m_console->appendLine(QStringLiteral("Abilities: tools=%1  thinking=%2  vision=%3")
                                          .arg(info.tools ? QStringLiteral("yes") : QStringLiteral("no"),
                                               info.thinking ? QStringLiteral("yes") : QStringLiteral("no"),
                                               info.vision ? QStringLiteral("yes") : QStringLiteral("no")),
                                      ConsoleView::Output);
                if (info.context > 0)
                    m_console->appendLine(QStringLiteral("Context:  %1 tokens").arg(info.context), ConsoleView::Output);
            } else {
                m_console->appendLine(QStringLiteral("No metadata cached for %1. Run :models or Refresh models first.")
                                          .arg(model),
                                      ConsoleView::Muted);
            }
        }
        return;
    }
    if (cmd == QStringLiteral("ps")) {
        if (m_backend != QStringLiteral("ollama")) {
            m_console->appendLine(QStringLiteral("✗ :ps only works with local Ollama."), ConsoleView::Error);
            return;
        }
        m_console->appendLine(QStringLiteral("GET %1/api/ps …").arg(kOllamaHost), ConsoleView::Muted);
        m_client->fetchOllamaPs();
        return;
    }
    if (cmd == QStringLiteral("writes") || cmd == QStringLiteral("write")
        || cmd == QStringLiteral("thinking") || cmd == QStringLiteral("tools")) {
        const QString key = (cmd == QStringLiteral("write")) ? QStringLiteral("writes") : cmd;
        if (arg.isEmpty()) {
            bool on = false;
            if (key == QStringLiteral("writes"))
                on = m_writes;
            else if (key == QStringLiteral("thinking"))
                on = m_thinking;
            else
                on = m_tools;
            m_console->appendLine(QStringLiteral("%1: %2 (use :%1 on|off)")
                                      .arg(key, on ? QStringLiteral("on") : QStringLiteral("off")),
                                  ConsoleView::Output);
            return;
        }
        bool on = false;
        if (!parseOnOff(arg, on)) {
            m_console->appendLine(QStringLiteral("Usage: :%1 on|off").arg(key), ConsoleView::Muted);
            return;
        }
        if (key == QStringLiteral("thinking") && !m_supportsThinking) {
            m_console->appendLine(QStringLiteral("✗ The active model does not support thinking."), ConsoleView::Error);
            return;
        }
        if (key == QStringLiteral("tools") && !m_supportsTools) {
            m_console->appendLine(QStringLiteral("✗ The active model does not support tools."), ConsoleView::Error);
            return;
        }
        if (busy) {
            m_console->appendLine(QStringLiteral("✗ Cannot change config while generating."), ConsoleView::Error);
            return;
        }
        QJsonObject body;
        body.insert(key, on);
        if (key == QStringLiteral("writes")) {
            m_writes = on;
            QSignalBlocker b(m_writesToggle);
            m_writesToggle->setChecked(on);
        } else if (key == QStringLiteral("thinking")) {
            m_thinking = on;
            QSignalBlocker b(m_thinkingToggle);
            m_thinkingToggle->setChecked(on);
        } else {
            m_tools = on;
            QSignalBlocker b(m_toolsToggle);
            m_toolsToggle->setChecked(on);
        }
        postConfigAndLog(body, QStringLiteral("%1 %2").arg(key, on ? QStringLiteral("on") : QStringLiteral("off")));
        return;
    }
    if (cmd == QStringLiteral("system") || cmd == QStringLiteral("sys")) {
        if (arg.isEmpty()) {
            if (m_systemEdit->toPlainText().trimmed().isEmpty()) {
                m_console->appendLine(QStringLiteral("No system prompt is set. :system <text> sets one."),
                                      ConsoleView::Muted);
            } else {
                m_console->appendLine(QStringLiteral("System prompt:"), ConsoleView::Output);
                for (const QString &l : m_systemEdit->toPlainText().split(QLatin1Char('\n')))
                    m_console->appendLine(QStringLiteral("  ") + l, ConsoleView::Output);
            }
            return;
        }
        if (busy) {
            m_console->appendLine(QStringLiteral("✗ Cannot change settings while generating."), ConsoleView::Error);
            return;
        }
        const QString text = (arg.compare(QStringLiteral("clear"), Qt::CaseInsensitive) == 0) ? QString() : arg;
        m_systemEdit->setPlainText(text);
        m_pendingSettings = buildSettingsBody();
        m_settingsSavePending = true;
        showSettingsFeedback(QStringLiteral("Saving settings…"), true);
        postConfigAndLog(m_pendingSettings, text.isEmpty() ? QStringLiteral(":system clear")
                                                           : QStringLiteral(":system"));
        return;
    }
    if (cmd == QStringLiteral("set")) {
        const QStringList fields = arg.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (fields.isEmpty()) {
            m_console->appendLine(QStringLiteral("Temperature:    ") + m_tempValue->text(), ConsoleView::Output);
            m_console->appendLine(QStringLiteral("Top P:          ") + m_topPValue->text(), ConsoleView::Output);
            m_console->appendLine(QStringLiteral("Top K:          ") + m_topKValue->text(), ConsoleView::Output);
            m_console->appendLine(QStringLiteral("Context tokens: ")
                                      + (m_contextEdit->text().trimmed().isEmpty() ? QStringLiteral("(model default)")
                                                                                    : m_contextEdit->text().trimmed()),
                                  ConsoleView::Output);
            const QString sys = m_systemEdit->toPlainText().simplified();
            m_console->appendLine(QStringLiteral("System prompt:  ") + (sys.isEmpty() ? QStringLiteral("(none)")
                                                                                       : sys.left(80)),
                                  ConsoleView::Output);
            m_console->appendLine(QStringLiteral("(:set <temp|top_p|top_k|ctx> <value|default> changes one)"),
                                  ConsoleView::Muted);
            return;
        }
        if (fields.size() < 2) {
            m_console->appendLine(QStringLiteral("usage: :set <temp|top_p|top_k|ctx> <value|default>"),
                                  ConsoleView::Muted);
            return;
        }
        if (busy) {
            m_console->appendLine(QStringLiteral("✗ Cannot change settings while generating."), ConsoleView::Error);
            return;
        }
        const QString key = fields.at(0).toLower();
        const QString val = fields.at(1).toLower();
        const bool reset = val == QStringLiteral("default") || val == QStringLiteral("none")
                           || val == QStringLiteral("off") || val == QStringLiteral("-");
        if (key == QStringLiteral("temp") || key == QStringLiteral("temperature")) {
            if (reset) {
                m_tempSlider->setValue(70);
                m_tempTouched = false;
            } else {
                bool okNum = false;
                const double v = val.toDouble(&okNum);
                if (!okNum || v < 0.0 || v > 2.0) {
                    m_console->appendLine(QStringLiteral("✗ temperature must be a number from 0 to 2"),
                                          ConsoleView::Error);
                    return;
                }
                m_tempSlider->setValue(qRound(v * 100.0));
                m_tempTouched = true;
            }
        } else if (key == QStringLiteral("top_p") || key == QStringLiteral("topp")
                   || key == QStringLiteral("top-p")) {
            if (reset) {
                m_topPSlider->setValue(90);
                m_topPTouched = false;
            } else {
                bool okNum = false;
                const double v = val.toDouble(&okNum);
                if (!okNum || v < 0.0 || v > 1.0) {
                    m_console->appendLine(QStringLiteral("✗ top P must be a number from 0 to 1"), ConsoleView::Error);
                    return;
                }
                m_topPSlider->setValue(qRound(v * 100.0));
                m_topPTouched = true;
            }
        } else if (key == QStringLiteral("top_k") || key == QStringLiteral("topk")
                   || key == QStringLiteral("top-k")) {
            if (reset) {
                m_topKSlider->setValue(40);
                m_topKTouched = false;
            } else {
                bool okNum = false;
                const int v = val.toInt(&okNum);
                if (!okNum || v < 1) {
                    m_console->appendLine(QStringLiteral("✗ top K must be a whole number, 1 or more"),
                                          ConsoleView::Error);
                    return;
                }
                m_topKSlider->setValue(qBound(1, v, 999));
                m_topKTouched = true;
            }
        } else if (key == QStringLiteral("ctx") || key == QStringLiteral("context")
                   || key == QStringLiteral("num_ctx")) {
            if (reset) {
                m_contextEdit->clear();
            } else {
                bool okNum = false;
                const int v = val.toInt(&okNum);
                if (!okNum || v < 512) {
                    m_console->appendLine(QStringLiteral("✗ context tokens must be a whole number, 512 or more"),
                                          ConsoleView::Error);
                    return;
                }
                m_contextEdit->setText(QString::number(v));
            }
        } else {
            m_console->appendLine(QStringLiteral("✗ Unknown setting “%1”. Use temp, top_p, top_k or ctx.").arg(key),
                                  ConsoleView::Error);
            return;
        }
        m_pendingSettings = buildSettingsBody();
        m_settingsSavePending = true;
        showSettingsFeedback(QStringLiteral("Saving settings…"), true);
        postConfigAndLog(m_pendingSettings, QStringLiteral(":set %1 %2").arg(key, val));
        return;
    }
    if (cmd == QStringLiteral("cost") || cmd == QStringLiteral("spend") || cmd == QStringLiteral("money")) {
        const QJsonObject cfg = readTuiConfig();
        const double priceIn = cfg.value(QStringLiteral("price_in_per_m")).toDouble(0);
        const double priceOut = cfg.value(QStringLiteral("price_out_per_m")).toDouble(0);
        const double budget = cfg.value(QStringLiteral("budget_usd")).toDouble(0);
        m_console->appendLine(QStringLiteral("Tokens in this run: %1 in, %2 out (%3 calls)")
                                  .arg(m_totalPrompt).arg(m_totalCompletion).arg(m_totalReplies),
                              ConsoleView::Stats);
        if (priceIn <= 0 && priceOut <= 0) {
            m_console->appendLine(QStringLiteral("No prices set, so no cost is shown. Set them in the TUI with "
                                                 ":price <in> <out> (dollars per million tokens)."),
                                  ConsoleView::Muted);
            return;
        }
        const double cost = m_totalPrompt / 1e6 * priceIn + m_totalCompletion / 1e6 * priceOut;
        m_console->appendLine(QStringLiteral("Prices: %1 per million in, %2 per million out (from config.json)")
                                  .arg(money(priceIn), money(priceOut)),
                              ConsoleView::Output);
        m_console->appendLine(QStringLiteral("Cost of this run (an estimate from your prices): ") + money(cost),
                              ConsoleView::Output);
        if (budget > 0) {
            m_console->appendLine(QStringLiteral("Budget for this run: ") + money(budget), ConsoleView::Output);
            if (cost > budget)
                m_console->appendLine(QStringLiteral("! The estimate is over the budget."), ConsoleView::Warning);
        } else {
            m_console->appendLine(QStringLiteral("No budget set. :budget 2 sets one in the TUI."), ConsoleView::Muted);
        }
        return;
    }
    if (cmd == QStringLiteral("price") || cmd == QStringLiteral("prices")) {
        if (!arg.isEmpty()) {
            m_console->appendLine(QStringLiteral("✗ The API cannot save prices. Set them in the TUI with "
                                                 ":price <in> <out>, or edit ollama-tui/config.json."),
                                  ConsoleView::Warning);
            return;
        }
        const QJsonObject cfg = readTuiConfig();
        const double priceIn = cfg.value(QStringLiteral("price_in_per_m")).toDouble(0);
        const double priceOut = cfg.value(QStringLiteral("price_out_per_m")).toDouble(0);
        if (priceIn <= 0 && priceOut <= 0) {
            m_console->appendLine(QStringLiteral("No prices set. Use :price <in> <out>, in dollars per million tokens."),
                                  ConsoleView::Muted);
            return;
        }
        m_console->appendLine(QStringLiteral("In: %1 per million, out: %2 per million.").arg(money(priceIn), money(priceOut)),
                              ConsoleView::Output);
        return;
    }
    if (cmd == QStringLiteral("budget") || cmd == QStringLiteral("limit")) {
        if (!arg.isEmpty()) {
            m_console->appendLine(QStringLiteral("✗ The API cannot save the budget. Set it in the TUI with "
                                                 ":budget <dollars>, or edit ollama-tui/config.json."),
                                  ConsoleView::Warning);
            return;
        }
        const QJsonObject cfg = readTuiConfig();
        const double budget = cfg.value(QStringLiteral("budget_usd")).toDouble(0);
        if (budget <= 0) {
            m_console->appendLine(QStringLiteral("No budget set. Use :budget 2 in the TUI for a warning at $2."),
                                  ConsoleView::Muted);
            return;
        }
        m_console->appendLine(QStringLiteral("Budget for this run: ") + money(budget), ConsoleView::Output);
        return;
    }
    if (cmd == QStringLiteral("compact") || cmd == QStringLiteral("summarise")
        || cmd == QStringLiteral("summarize")) {
        m_console->appendLine(QStringLiteral("✗ :compact is not available through ollama-tui --api: the engine has "
                                             "no compact endpoint. Use :new to clear the chat, or compact in the TUI."),
                              ConsoleView::Warning);
        return;
    }
    if (cmd == QStringLiteral("trash") || cmd == QStringLiteral("deleted")) {
        m_console->appendLine(QStringLiteral("✗ :trash is not available through ollama-tui --api: the API has no "
                                             "deleted-files endpoint."),
                              ConsoleView::Warning);
        return;
    }
    if (cmd == QStringLiteral("ctx") || cmd == QStringLiteral("context") || cmd == QStringLiteral("dump")) {
        m_consoleDumpPending = true;
        m_client->fetchSession();
        m_console->appendLine(QStringLiteral("GET /session …"), ConsoleView::Muted);
        return;
    }
    if (cmd == QStringLiteral("new")) {
        startNewChat();
        return;
    }
    if (cmd == QStringLiteral("backend")) {
        const QString b = arg.toLower();
        if (b != QStringLiteral("ollama") && b != QStringLiteral("openrouter") && b != QStringLiteral("openai")) {
            m_console->appendLine(QStringLiteral("usage: :backend ollama|openrouter|openai"), ConsoleView::Muted);
            return;
        }
        if (busy) {
            m_console->appendLine(QStringLiteral("✗ Cannot change backend while generating."), ConsoleView::Error);
            return;
        }
        if (b == m_backend) {
            m_console->appendLine(QStringLiteral("Already using ") + b + QStringLiteral("."), ConsoleView::Muted);
            return;
        }
        m_backend = b;
        m_capsKnown = false;
        m_capsCheckedModel.clear();
        m_tagsFetched = false;
        {
            QSignalBlocker block(m_backendCombo);
            const int idx = m_backendCombo->findText(b);
            if (idx >= 0)
                m_backendCombo->setCurrentIndex(idx);
        }
        QJsonObject body;
        body.insert(QStringLiteral("backend"), b);
        const QStringList list = m_modelsByBackend.value(b);
        if (b != QStringLiteral("ollama") && !list.isEmpty() && (m_model.isEmpty() || !list.contains(m_model))) {
            m_model = list.first();
            body.insert(QStringLiteral("model"), m_model);
        }
        postConfigAndLog(body, QStringLiteral("backend ") + b);
        refreshModelListForBackend(false);
        updateModelInfoLabels();
        return;
    }
    if (cmd == QStringLiteral("export") || cmd == QStringLiteral("save")) {
        m_console->appendLine(QStringLiteral("✗ :export is not available through the API. Camel keeps saved chats in "
                                             "its own Chats list."),
                              ConsoleView::Warning);
        return;
    }
    if (cmd == QStringLiteral("chat") || cmd == QStringLiteral("ask")) {
        m_console->appendLine(QStringLiteral("✗ :chat is a TUI console command. The API only sends a turn to the "
                                             "current chat; use the composer to ask."),
                              ConsoleView::Warning);
        return;
    }
    if (cmd == QStringLiteral("sudo")) {
        m_console->appendLine(QStringLiteral("Nice try."), ConsoleView::Output);
        return;
    }
    if (cmd == QStringLiteral("doas")) {
        m_console->appendLine(QStringLiteral("Nice try (Secure Edition ™)"), ConsoleView::Output);
        return;
    }
    if (cmd == QStringLiteral("llama")) {
        m_console->appendLine(QStringLiteral("cpp"), ConsoleView::Output);
        return;
    }
    if (cmd == QStringLiteral("unload") || cmd == QStringLiteral("kill") || cmd == QStringLiteral("start")
        || cmd == QStringLiteral("top") || cmd == QStringLiteral("logs") || cmd == QStringLiteral("path")
        || cmd == QStringLiteral("limits") || cmd == QStringLiteral("colors") || cmd == QStringLiteral("colours")
        || cmd == QStringLiteral("color") || cmd == QStringLiteral("images") || cmd == QStringLiteral("imgs")
        || cmd == QStringLiteral("view") || cmd == QStringLiteral("img") || cmd == QStringLiteral("image")
        || cmd == QStringLiteral("copy")) {
        m_console->appendLine(QStringLiteral("✗ :%1 is not available through ollama-tui --api.").arg(cmd),
                              ConsoleView::Warning);
        return;
    }
    m_console->appendLine(QStringLiteral("✗ Unknown command “:%1”. Type :help.").arg(cmd), ConsoleView::Error);
}

// ---- Approval flow ------------------------------------------------------

void MainWindow::clearPendingPanel()
{
    m_pendingFiles.clear();
    m_pendingChecks.clear();
    if (m_approvalLayout) {
        while (QLayoutItem *item = m_approvalLayout->takeAt(0)) {
            if (QWidget *w = item->widget())
                w->deleteLater();
            delete item;
        }
    }
    if (m_approvalPanel)
        m_approvalPanel->setVisible(false);
}

void MainWindow::showPendingPanel(const QList<PendingFile> &files)
{
    clearPendingPanel();
    m_pendingFiles = files;
    if (!m_consolePanel->isVisible()) {
        m_consolePanel->setVisible(true);
        m_actConsole->setChecked(true);
    }

    QLabel *title = makeLabel(QStringLiteral("File changes need approval"), QStringLiteral("warningText"));
    m_approvalLayout->addWidget(title);

    for (const PendingFile &f : files) {
        QCheckBox *check = new QCheckBox(m_approvalPanel);
        const QString action = f.action.toUpper();
        const QString state = f.valid ? QStringLiteral("valid") : QStringLiteral("! invalid");
        check->setText(QStringLiteral("[%1] %2 — %3").arg(action, f.path, state));
        check->setChecked(f.valid);
        m_pendingChecks.append(check);
        m_approvalLayout->addWidget(check);
    }

    QHBoxLayout *row = new QHBoxLayout;
    QPushButton *acceptAll = new QPushButton(QStringLiteral("Accept All"), m_approvalPanel);
    acceptAll->setObjectName(QStringLiteral("primaryButton"));
    QPushButton *rejectAll = new QPushButton(QStringLiteral("Reject All"), m_approvalPanel);
    QPushButton *acceptSel = new QPushButton(QStringLiteral("Accept Selected"), m_approvalPanel);
    connect(acceptAll, &QPushButton::clicked, this, [this]() { approveSelected(true); });
    connect(rejectAll, &QPushButton::clicked, this, [this]() {
        m_client->postApprove(false, QStringList());
        clearPendingPanel();
    });
    connect(acceptSel, &QPushButton::clicked, this, [this]() { approveSelected(false); });
    row->addWidget(acceptAll);
    row->addWidget(rejectAll);
    row->addWidget(acceptSel);
    row->addStretch(1);
    m_approvalLayout->addLayout(row);

    m_approvalPanel->setVisible(true);
    logConsole(QStringLiteral("[pending_change] %1 file(s)").arg(files.size()), ConsoleView::Warning);
}

void MainWindow::approveSelected(bool acceptAll)
{
    QStringList paths;
    if (acceptAll) {
        for (const PendingFile &f : m_pendingFiles)
            paths.append(f.path);
        m_client->postApprove(true, paths);
    } else {
        for (int i = 0; i < m_pendingChecks.size() && i < m_pendingFiles.size(); ++i) {
            if (m_pendingChecks.at(i)->isChecked())
                paths.append(m_pendingFiles.at(i).path);
        }
        m_client->postApprove(!paths.isEmpty(), paths);
    }
    clearPendingPanel();
}

void MainWindow::onPendingChangeReceived(const QList<PendingFile> &files)
{
    showPendingPanel(files);
}

// ---- Misc ---------------------------------------------------------------

void MainWindow::showBanner(const QString &text)
{
    if (!m_banner)
        return;
    m_bannerLabel->setText(text);
    m_banner->setVisible(true);
}

void MainWindow::hideBanner()
{
    if (m_banner)
        m_banner->setVisible(false);
}

void MainWindow::showAbout()
{
    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("About Camel"));
    box.setTextFormat(Qt::RichText);
    QPixmap pix(QStringLiteral(":/assets/icons/camel-128.png"));
    if (pix.isNull())
        pix = QPixmap(QStringLiteral(":/assets/icons/camel-256.png"));
    box.setIconPixmap(pix.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    box.setText(QStringLiteral(
        "<b>Camel</b><br>"
        "v0.2.0 · (un)official<br><br>"
        "A desktop GUI for the Ollama-TUI engine.<br>"
        "Chat with local and cloud models without leaving your desktop.<br><br>"
        "Built with Qt 6 and C++17.<br>"
        "My GitHub Page: <a href=\"https://github.com/AMC-official\">https://github.com/AMC-official</a><br>"
        "Licensed under GPLv3<br><br>"
        "Camel is an independent project and is not affiliated with<br>"
        "or endorsed by Ollama, Inc. Ollama is a trademark of Ollama, Inc."));
    if (QLabel *label = box.findChild<QLabel *>()) {
        label->setOpenExternalLinks(true);
        label->setTextInteractionFlags(Qt::TextBrowserInteraction);
    }
    box.exec();
}
