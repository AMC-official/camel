// Headless UI driver for Camel. Loads style.qss, shows MainWindow offscreen,
// then drives the redesigned UI: dropdowns, conditional toggles, chat bubbles,
// code blocks, session persistence (save only after done), console commands,
// model settings, approval flow, cancel, error path, New Chat and refresh.
// Prints PASS/FAIL per check and exits 0 only if every check passes.

#include "mainwindow.h"
#include "modelexplorer.h"
#include "monitorpage.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextLayout>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

static int g_failures = 0;

static QColor colorAt(const QTextDocument &doc, int line, int col)
{
    const QTextBlock block = doc.findBlockByNumber(line);
    if (!block.isValid() || !block.layout())
        return QColor();
    const QList<QTextLayout::FormatRange> ranges = block.layout()->formats();
    for (const QTextLayout::FormatRange &r : ranges) {
        if (col >= r.start && col < r.start + r.length)
            return r.format.foreground().color();
    }
    return QColor();
}

static bool sameColor(const QColor &a, const char *hex)
{
    return a.isValid() && a == QColor(QLatin1String(hex));
}
static void check(bool ok, const QString &name)
{
    qInfo().noquote() << (ok ? "PASS" : "FAIL") << name;
    if (!ok)
        ++g_failures;
}

template <typename Pred>
static bool waitFor(Pred pred, int timeoutMs = 8000, int stepMs = 40)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        if (pred())
            return true;
        QCoreApplication::processEvents();
        QThread::msleep(stepMs);
    }
    QCoreApplication::processEvents();
    return pred();
}

static void pump(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents();
        QThread::msleep(25);
    }
    QCoreApplication::processEvents();
}

static QLabel *findLabelWithText(const QWidget *root, const QString &needle)
{
    for (QLabel *l : root->findChildren<QLabel *>()) {
        if (l->text().contains(needle))
            return l;
    }
    return nullptr;
}

static bool textPresent(const QWidget *root, const QString &needle)
{
    return findLabelWithText(root, needle) != nullptr;
}

static int labelCount(const QWidget *root, const QString &objectName, const QString &exactText)
{
    int n = 0;
    for (QLabel *l : root->findChildren<QLabel *>(objectName)) {
        if (l->text() == exactText)
            ++n;
    }
    return n;
}

static QList<QPushButton *> buttonsWithText(const QWidget *root, const QString &needle)
{
    QList<QPushButton *> out;
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
        if (b->text().contains(needle))
            out.append(b);
    }
    return out;
}

static QPushButton *findButton(const QWidget *root, const QString &text)
{
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
        if (b->text() == text)
            return b;
    }
    return nullptr;
}

static QWidget *chatCanvas(MainWindow *w)
{
    QScrollArea *area = w->findChild<QScrollArea *>(QStringLiteral("chatScroll"));
    return area ? area->widget() : nullptr;
}

static QString consoleText(MainWindow *w)
{
    QPlainTextEdit *e = w->findChild<QPlainTextEdit *>(QStringLiteral("consoleEdit"));
    return e ? e->toPlainText() : QString();
}

static QString readLog()
{
    QFile f(QStringLiteral("/tmp/mock-requests.log"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    const QString s = QString::fromUtf8(f.readAll());
    f.close();
    return s;
}

static bool logHas(const QString &needle)
{
    return readLog().contains(needle);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("CamelUiTest"));
    app.setStyle(QStringLiteral("Fusion"));

    QFile styleFile(QStringLiteral(":/style.qss"));
    if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
        styleFile.close();
    }

    MainWindow w;
    w.show();
    QCoreApplication::processEvents();

    const bool noServer = qEnvironmentVariableIsSet("CAMEL_TEST_NO_SERVER");
    const bool realServer = qEnvironmentVariableIsSet("CAMEL_TEST_REAL");

    // ---- Initial connection -------------------------------------------
    bool ready = true;
    if (noServer) {
        ready = false;
    } else {
        ready = waitFor([&]() {
            return realServer ? textPresent(&w, QStringLiteral("Backend: ollama"))
                              : textPresent(&w, QStringLiteral("Model: mock-model:7b"));
        }, 12000);
    }

    if (noServer) {
        check(!ready, "no-server: never reports ready");
        const bool banner = waitFor([&]() {
            if (textPresent(&w, QStringLiteral("not responding")))
                return true;
            for (QPushButton *b : w.findChildren<QPushButton *>()) {
                if (b->text() == QStringLiteral("Restart Engine") && b->isVisible())
                    return true;
            }
            return false;
        }, 22000);
        check(banner, "no-server: banner after poll timeout");
        qInfo() << (g_failures == 0 ? "ALL PASS" : "FAILURES") << g_failures;
        return g_failures == 0 ? 0 : 1;
    }
    check(ready, "connect: /status received, engine ready");

    // ---- Real server smoke test ---------------------------------------
    if (realServer) {
        QWidget *chat = chatCanvas(&w);
        check(chat != nullptr, "real: chat canvas found");
        QPlainTextEdit *composer = w.findChild<QPlainTextEdit *>(QStringLiteral("composerInput"));
        QPushButton *sendBtn = findButton(&w, QStringLiteral("Send"));
        check(composer != nullptr && sendBtn != nullptr, "real: composer + Send found");
        if (composer && sendBtn && chat) {
            composer->setPlainText(QStringLiteral("hello real server"));
            sendBtn->click();
            QCoreApplication::processEvents();
            const bool cleared = waitFor([&]() { return composer->toPlainText().isEmpty(); });
            check(cleared, "real: input cleared after stream starts");
            const bool userShown = waitFor([&]() {
                return textPresent(chat, QStringLiteral("hello real server"));
            });
            check(userShown, "real: user bubble rendered");
            const bool errShown = waitFor([&]() {
                return textPresent(&w, QStringLiteral("failed to reach"));
            }, 15000);
            check(errShown, "real: engine error event shown in AI bubble");
            const bool idle = waitFor([&]() { return sendBtn->isEnabled() && sendBtn->text() == QStringLiteral("Send"); });
            check(idle, "real: Send restored after stream end");
            // No done event here, so the chat must stay unsaved.
            QListWidget *list = w.findChild<QListWidget *>(QStringLiteral("sessionList"));
            bool unsavedShown = false;
            if (list) {
                for (int i = 0; i < list->count(); ++i) {
                    if (list->item(i)->text() == QStringLiteral("New chat (unsaved)"))
                        unsavedShown = true;
                }
            }
            check(unsavedShown, "real: error-only chat stays unsaved");
            QPushButton *refreshBtn = w.findChild<QPushButton *>(QStringLiteral("iconButton"));
            if (refreshBtn)
                refreshBtn->click();
            pump(1200);
            check(labelCount(chat, QStringLiteral("bubbleBody"), QStringLiteral("hello real server")) == 1,
                  "real: no duplication after refresh");
            QPushButton *newBtn = findButton(&w, QStringLiteral("+ New Chat"));
            if (newBtn)
                newBtn->click();
            pump(1200);
            check(chat && !textPresent(chat, QStringLiteral("hello real server")),
                  "real: New Chat clears area");
        }
        // Console fallback against the real api.go (POST /command is 404).
        QLineEdit *conIn = w.findChild<QLineEdit *>(QStringLiteral("consoleInput"));
        check(conIn != nullptr, "real: console input found");
        if (conIn) {
            conIn->setText(QStringLiteral(":status"));
            QMetaObject::invokeMethod(conIn, "returnPressed");
            const bool statusLogged = waitFor([&]() {
                const QString t = consoleText(&w);
                return t.contains(QStringLiteral("Generating:")) && t.contains(QStringLiteral("Abilities:"));
            }, 5000);
            check(statusLogged, "real: :status runs through the API bridge (GET /status)");
            conIn->setText(QStringLiteral(":cost"));
            QMetaObject::invokeMethod(conIn, "returnPressed");
            check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Tokens in this run")); }, 5000),
                  "real: :cost reports token totals and price state");
            conIn->setText(QStringLiteral(":compact"));
            QMetaObject::invokeMethod(conIn, "returnPressed");
            check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral(":compact is not available")); }, 5000),
                  "real: :compact explains that --api has no compact endpoint");
        }
        // Settings: the current api.go ignores them, so feedback must say so.
        for (QPushButton *b : w.findChildren<QPushButton *>(QStringLiteral("activityButton"))) {
            if (b->toolTip().startsWith(QStringLiteral("Context"))) {
                b->click();
                QCoreApplication::processEvents();
            }
        }
        QSlider *tempR = w.findChild<QSlider *>(QStringLiteral("tempSlider"));
        QPushButton *saveR = findButton(&w, QStringLiteral("Save settings"));
        check(tempR && saveR, "real: settings controls found");
        if (tempR && saveR) {
            tempR->setValue(110);
            saveR->click();
            const bool warned = waitFor([&]() {
                QLabel *fb = findLabelWithText(&w, QStringLiteral("Not saved"));
                return fb && fb->isVisible();
            }, 5000);
            check(warned, "real: settings feedback reports that the engine ignored the fields");
        }
        qInfo() << (g_failures == 0 ? "ALL PASS" : "FAILURES") << g_failures;
        return g_failures == 0 ? 0 : 1;
    }

    // ================= Mock server tests =================================
    QWidget *chat = chatCanvas(&w);
    check(chat != nullptr, "ui: chat canvas found");
    check(textPresent(&w, QStringLiteral("Model: mock-model:7b")), "status: model shown in inspector");
    check(textPresent(&w, QStringLiteral("Backend: ollama")), "status: backend shown in inspector");

    QComboBox *backendCombo = w.findChild<QComboBox *>(QStringLiteral("backendCombo"));
    QComboBox *modelCombo = w.findChild<QComboBox *>(QStringLiteral("modelCombo"));
    check(backendCombo && !backendCombo->isEditable(), "dropdown: backend is a non-editable QComboBox");
    check(modelCombo && !modelCombo->isEditable(), "dropdown: model is a non-editable QComboBox");
    check(backendCombo && backendCombo->count() == 3, "dropdown: backend lists ollama/openrouter/openai");
    const bool modelPopulated = waitFor([&]() {
        return modelCombo && modelCombo->findText(QStringLiteral("mock-model:7b")) >= 0
               && modelCombo->findText(QStringLiteral("notools:7b")) >= 0;
    }, 4000);
    check(modelPopulated, "dropdown: model list populated (status/tags cache)");

    // ---- VS Code-style shell: activity bar, side panel, console panel ----
    int actCount = 0;
    QPushButton *actChats = nullptr;
    QPushButton *actModels = nullptr;
    QPushButton *actMonitor = nullptr;
    QPushButton *actSettings = nullptr;
    QPushButton *actConsole = nullptr;
    QPushButton *actAbout = nullptr;
    for (QPushButton *b : w.findChildren<QPushButton *>(QStringLiteral("activityButton"))) {
        ++actCount;
        const QString tip = b->toolTip();
        if (tip == QStringLiteral("Chats"))
            actChats = b;
        else if (tip.startsWith(QStringLiteral("Models")))
            actModels = b;
        else if (tip.startsWith(QStringLiteral("Monitor")))
            actMonitor = b;
        else if (tip.startsWith(QStringLiteral("Context")))
            actSettings = b;
        else if (tip.startsWith(QStringLiteral("Console")))
            actConsole = b;
        else if (tip == QStringLiteral("About Camel"))
            actAbout = b;
    }
    check(actCount == 6 && actChats && actModels && actMonitor && actSettings && actConsole && actAbout,
          "shell: activity bar has Chats, Models, Monitor, Context, Console and About icons");
    check(actChats && actChats->isChecked() && !actChats->icon().isNull(), "shell: Chats is the active view");
    QFrame *activityBar = w.findChild<QFrame *>(QStringLiteral("activityBar"));
    check(activityBar && activityBar->width() >= 44 && activityBar->width() <= 48, "shell: activity bar is ~48px wide");
    QStackedWidget *sideStack = w.findChild<QStackedWidget *>(QStringLiteral("sideStack"));
    check(sideStack && sideStack->count() == 4,
          "shell: side panel has Chats, Models, Settings and Monitor pages");
    if (actModels && sideStack) {
        actModels->click();
        QCoreApplication::processEvents();
        check(sideStack->currentIndex() == 1 && backendCombo->isVisible(),
              "shell: Models icon shows backend/model dropdowns in the side panel");
    }
    if (actSettings && sideStack) {
        actSettings->click();
        QCoreApplication::processEvents();
        check(sideStack->currentIndex() == 2 && w.findChild<QSlider *>(QStringLiteral("tempSlider")) != nullptr,
              "shell: Context/Settings icon shows the settings page");
        check(w.findChildren<QDoubleSpinBox *>().isEmpty() && w.findChildren<QSpinBox *>().isEmpty(),
              "settings: spinboxes replaced (no broken arrow buttons)");
    }
    if (actConsole) {
        QFrame *consolePanel = w.findChild<QFrame *>(QStringLiteral("consolePanel"));
        const bool consoleShown = consolePanel && consolePanel->isVisible();
        actConsole->click();
        QCoreApplication::processEvents();
        const bool hidden = consolePanel && !consolePanel->isVisible();
        actConsole->click();
        QCoreApplication::processEvents();
        const bool shownAgain = consolePanel && consolePanel->isVisible();
        check(consoleShown && hidden && shownAgain, "shell: Console icon toggles the bottom console panel");
    }
    if (actChats) {
        actChats->click();
        QCoreApplication::processEvents();
    }

    // ---- System monitor: sidebar page, chat stays visible and usable -------
    {
        MonitorPage *monitor = w.findChild<MonitorPage *>(QStringLiteral("monitorPage"));
        QWidget *chatView = w.findChild<QWidget *>(QStringLiteral("chatCanvas"));
        QFrame *headerFrame = w.findChild<QFrame *>(QStringLiteral("headerBar"));
        QFrame *composerFrame = w.findChild<QFrame *>(QStringLiteral("composerBar"));
        QFrame *sidePanel = w.findChild<QFrame *>(QStringLiteral("sidePanel"));
        check(monitor != nullptr, "monitor: page exists");
        check(monitor && !monitor->property("sampling").toBool(), "monitor: sampling is stopped while hidden");
        check(w.findChild<QStackedWidget *>(QStringLiteral("centerStack")) == nullptr,
              "monitor: no full-width center stack exists");
        if (actMonitor && monitor && sideStack) {
            actMonitor->click();
            QCoreApplication::processEvents();
            pump(120);
            const bool inSidebar = sideStack->currentIndex() == 3 && sidePanel
                                   && sidePanel->isAncestorOf(monitor) && sidePanel->width() <= 240
                                   && monitor->width() <= sidePanel->width();
            const bool chatStays = chatView && chatView->isVisible() && headerFrame && headerFrame->isVisible()
                                   && composerFrame && composerFrame->isVisible()
                                   && !monitor->isAncestorOf(chatView);
            check(inSidebar, "monitor: lives only in the narrow side panel");
            check(chatStays, "monitor: chat, header and composer stay visible");
            check(monitor->isVisible() && monitor->property("sampling").toBool(),
                  "monitor: side page opens and starts sampling");
            const bool gotData = waitFor([&]() {
                auto *cpu = monitor->findChild<QLabel *>(QStringLiteral("monitorCpuValue"));
                auto *ram = monitor->findChild<QLabel *>(QStringLiteral("monitorRamValue"));
                auto *vram = monitor->findChild<QLabel *>(QStringLiteral("monitorVramValue"));
                auto *swap = monitor->findChild<QLabel *>(QStringLiteral("monitorSwapValue"));
                return cpu && ram && vram && swap && cpu->text().contains(QStringLiteral("%"))
                       && ram->text().contains(QStringLiteral(" / ")) && ram->text().contains(QStringLiteral("GiB"))
                       && !vram->text().isEmpty() && !swap->text().isEmpty();
            }, 4000);
            check(gotData, "monitor: CPU, RAM, VRAM and swap labels update");
            auto *ram = monitor->findChild<QLabel *>(QStringLiteral("monitorRamValue"));
            auto *vram = monitor->findChild<QLabel *>(QStringLiteral("monitorVramValue"));
            check(ram && ram->text().contains(QStringLiteral(" / ")) && ram->text().contains(QStringLiteral("GiB")),
                  "monitor: RAM shows used / total in GiB on Linux");
            check(vram && (vram->text() == QStringLiteral("N/A") || vram->text() == QStringLiteral("No dGPU")
                           || vram->text().contains(QStringLiteral(" / ")) || vram->text().startsWith(QStringLiteral("N/A / "))),
                  "monitor: VRAM shows used / total or N/A");
            check(textPresent(monitor, QStringLiteral("Swap")), "monitor: Linux swap label is used");
            const bool graphColored = [&]() {
                auto *graph = monitor->findChild<QWidget *>(QStringLiteral("monitorCpuGraph"));
                return graph && graph->palette().color(QPalette::WindowText) != QColor(QStringLiteral("#8C8C8C"));
            }();
            check(graphColored, "monitor: graph color comes from the theme");
            auto *graph = monitor->findChild<QWidget *>(QStringLiteral("monitorCpuGraph"));
            auto *mscroll = monitor->findChild<QScrollArea *>(QStringLiteral("monitorScroll"));
            check(graph && graph->height() <= 42 && graph->minimumSizeHint().width() <= 40,
                  "monitor: sparklines are small and can shrink");
            check(mscroll && mscroll->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff
                      && mscroll->horizontalScrollBar()->maximum() == 0,
                  "monitor: no horizontal scrolling in the side panel");
            check(monitor->findChildren<QFrame *>(QStringLiteral("monitorCard")).size() == 4,
                  "monitor: four compact stacked metric cards");
            QPlainTextEdit *draftInput = monitor->window()->findChild<QPlainTextEdit *>(QStringLiteral("composerInput"));
            if (draftInput) {
                draftInput->setPlainText(QString(600, QLatin1Char('x')));
                pump(180);
                check(draftInput->toPlainText().size() == 600 && monitor->isSampling()
                          && draftInput->isEnabled(),
                      "monitor: typing works while the monitor samples");
                draftInput->clear();
                pump(180);
            }
            if (qEnvironmentVariableIsSet("CAMEL_TEST_SCREENSHOTS")) {
                monitor->grab().save(QStringLiteral("/tmp/camel-monitor.png"));
                monitor->window()->grab().save(QStringLiteral("/tmp/camel-monitor-window.png"));
            }
            if (actChats) {
                actChats->click();
                QCoreApplication::processEvents();
                check(!monitor->isVisible() && !monitor->property("sampling").toBool(),
                      "monitor: hides and stops sampling when leaving the page");
            }
        }
    }

    // ---- Live context meter: draft, attachments, stream, real counts ------
    {
        QLabel *ctxHeader = w.findChild<QLabel *>(QStringLiteral("contextLabel"));
        QLabel *ctxUsage = w.findChild<QLabel *>(QStringLiteral("contextUsage"));
        QProgressBar *ctxBar = w.findChild<QProgressBar *>(QStringLiteral("contextBar"));
        QPlainTextEdit *composer = w.findChild<QPlainTextEdit *>(QStringLiteral("composerInput"));
        QPushButton *sendBtn = findButton(&w, QStringLiteral("Send"));
        QLineEdit *ctxEdit = w.findChild<QLineEdit *>(QStringLiteral("contextEdit"));
        QPushButton *saveSettings = findButton(&w, QStringLiteral("Save settings"));
        QListWidget *ctxSessionList = w.findChild<QListWidget *>(QStringLiteral("sessionList"));
        check(ctxHeader && ctxUsage && ctxBar && composer && sendBtn,
              "context: header label/bar and sidebar text exist");
        if (ctxHeader && ctxUsage && ctxBar && composer && sendBtn) {
            const bool initial = waitFor([&]() {
                return ctxHeader->text().contains(QStringLiteral("/ 8192"))
                       && ctxUsage->text().contains(QStringLiteral("/ 8192 tokens"));
            }, 4000);
            check(initial, "context: header and sidebar show the engine count in sync");
            check(ctxBar->property("level").toString() == QStringLiteral("normal"),
                  "context: bar starts at the normal level");

            composer->setPlainText(QString(400, QLatin1Char('a')));
            const bool draftLive = waitFor([&]() {
                return ctxHeader->text().contains(QStringLiteral("~142 / 8192"))
                       && ctxUsage->text().contains(QStringLiteral("~142 / 8192 tokens"));
            }, 1500, 20);
            check(draftLive, "context: typed draft updates both displays with ~ after debounce");

            const QString attachPath = QStringLiteral("/tmp/camel-ctx-attach.txt");
            QFile af(attachPath);
            if (af.open(QIODevice::WriteOnly)) {
                af.write(QByteArray(400, 'b'));
                af.close();
            }
            w.stageAttachmentFiles({attachPath});
            const bool attachLive = waitFor([&]() {
                return ctxHeader->text().contains(QStringLiteral("~242 / 8192"))
                       && ctxUsage->text().contains(QStringLiteral("~242 / 8192 tokens"));
            }, 1500, 20);
            check(attachLive, "context: staged attachment is included in the estimate");
            w.stageAttachmentFiles({});
            composer->clear();
            const bool backToReal = waitFor([&]() {
                return ctxHeader->text().contains(QStringLiteral("42 / 8192"))
                       && !ctxHeader->text().contains(QStringLiteral("~"))
                       && ctxUsage->text().contains(QStringLiteral("42 / 8192 tokens"))
                       && !ctxUsage->text().contains(QStringLiteral("~"));
            }, 1500, 20);
            check(backToReal, "context: clearing draft and attachments returns to the real count");

            composer->setPlainText(QStringLiteral("CTXSTREAM please"));
            sendBtn->click();
            QCoreApplication::processEvents();
            const bool streamLive = waitFor([&]() {
                return sendBtn->text() == QStringLiteral("Stop")
                       && ctxHeader->text().contains(QStringLiteral("~"))
                       && ctxHeader->text().contains(QStringLiteral("/ 8192"))
                       && ctxUsage->text().contains(QStringLiteral("~"))
                       && ctxUsage->text().contains(QStringLiteral("/ 8192 tokens"));
            }, 3000, 20);
            check(streamLive, "context: meter grows with ~ while reply tokens stream");
            const bool realWins = waitFor([&]() {
                return sendBtn->text() == QStringLiteral("Send")
                       && !ctxHeader->text().contains(QStringLiteral("~"))
                       && !ctxUsage->text().contains(QStringLiteral("~"))
                       && ctxHeader->text().contains(QStringLiteral("/ 8192"))
                       && ctxUsage->text().contains(QStringLiteral("/ 8192 tokens"));
            }, 6000, 30);
            check(realWins, "context: engine-reported count replaces the estimate and both stay in sync");

            QPushButton *newBtn = findButton(&w, QStringLiteral("+ New Chat"));
            if (newBtn)
                newBtn->click();
            check(waitFor([&]() { return ctxHeader->text().contains(QStringLiteral("0 / 8192")); }, 4000),
                  "context: New Chat resets the meter immediately");

            if (ctxEdit && saveSettings) {
                ctxEdit->setText(QStringLiteral("512"));
                saveSettings->click();
                check(waitFor([&]() { return ctxHeader->text().contains(QStringLiteral("/ 512")); }, 4000),
                      "context: new context window updates the meter");
                composer->setPlainText(QString(1700, QLatin1Char('w')));
                check(waitFor([&]() {
                          return ctxBar->property("level").toString() == QStringLiteral("warning");
                      }, 1500, 20),
                      "context: bar turns warning around 80%");
                composer->setPlainText(QString(2000, QLatin1Char('c')));
                check(waitFor([&]() {
                          return ctxBar->property("level").toString() == QStringLiteral("critical");
                      }, 1500, 20),
                      "context: bar turns critical around 95%");
                composer->clear();
                check(waitFor([&]() {
                          return ctxBar->property("level").toString() == QStringLiteral("normal");
                      }, 1500, 20),
                      "context: bar returns to normal when the draft is empty");
                ctxEdit->clear();
                saveSettings->click();
                check(waitFor([&]() { return ctxHeader->text().contains(QStringLiteral("/ 8192")); }, 4000),
                      "context: model default restores the 8192 limit");
            }

            composer->setPlainText(QStringLiteral("CTXUNKNOWN please"));
            sendBtn->click();
            QCoreApplication::processEvents();
            const bool unknown = waitFor([&]() {
                return sendBtn->text() == QStringLiteral("Send")
                       && ctxHeader->text().contains(QStringLiteral("limit unknown"))
                       && ctxUsage->text().contains(QStringLiteral("limit unknown"))
                       && !ctxHeader->text().contains(QStringLiteral("0 / 0"))
                       && !ctxUsage->text().contains(QStringLiteral("0 / 0"));
            }, 5000, 30);
            check(unknown, "context: unknown limit shows a clear message, never 0 / 0");
            check(ctxBar->value() == 0, "context: unknown limit keeps the bar at zero without dividing by zero");

            if (newBtn)
                newBtn->click();
            pump(200);
            if (ctxEdit && saveSettings) {
                ctxEdit->clear();
                saveSettings->click();
                waitFor([&]() { return ctxHeader->text().contains(QStringLiteral("/ 8192")); }, 4000);
            }
            // Remove the two chats made by this block so later checks start clean.
            if (ctxSessionList) {
                QStringList ids;
                for (int i = 0; i < ctxSessionList->count(); ++i) {
                    QListWidgetItem *it = ctxSessionList->item(i);
                    if (it->data(Qt::UserRole).toString() == QStringLiteral("saved"))
                        ids.append(it->data(Qt::UserRole + 1).toString());
                }
                for (const QString &id : ids) {
                    QTimer::singleShot(40, [&]() {
                        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                            for (QAbstractButton *b : box->buttons()) {
                                if (b->text().contains(QStringLiteral("Delete"))) {
                                    b->click();
                                    return;
                                }
                            }
                        }
                    });
                    w.deleteSavedSessionById(id);
                    pump(150);
                }
            }
            check(ctxSessionList && ctxSessionList->count() == 1,
                  "context: cleanup leaves only the fresh unsaved chat");
        }
    }

    // ---- Model Explorer: cached feed, cards, sizes, offline fallback -----
    {
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QDir().mkpath(cacheDir);
        const QString cachePath = cacheDir + QStringLiteral("/explorer_cache.json");
        QFile cache(cachePath);
        const bool hadCache = cache.open(QIODevice::ReadOnly);
        const QByteArray oldCache = hadCache ? cache.readAll() : QByteArray();
        cache.close();

        QJsonObject t1;
        t1[QStringLiteral("tag")] = QStringLiteral("3b");
        t1[QStringLiteral("sizeStr")] = QStringLiteral("2.0GB");
        t1[QStringLiteral("params")] = QStringLiteral("3B");
        t1[QStringLiteral("quant")] = QStringLiteral("Q4_K_M");
        t1[QStringLiteral("exactSize")] = 2019393189.0;
        QJsonObject m1;
        m1[QStringLiteral("name")] = QStringLiteral("llama3.2");
        m1[QStringLiteral("desc")] = QStringLiteral("Meta's Llama 3.2 goes small.");
        m1[QStringLiteral("pulls")] = QStringLiteral("89.8M");
        m1[QStringLiteral("pullsCount")] = 89800000.0;
        m1[QStringLiteral("params")] = QJsonArray{QStringLiteral("3b")};
        m1[QStringLiteral("capabilities")] = QJsonArray{QStringLiteral("tools")};
        m1[QStringLiteral("tagsCount")] = 63;
        m1[QStringLiteral("tagsLoaded")] = true;
        m1[QStringLiteral("tags")] = QJsonArray{t1};
        QJsonObject root;
        root[QStringLiteral("version")] = 1;
        root[QStringLiteral("savedAt")] = static_cast<double>(QDateTime::currentSecsSinceEpoch());
        root[QStringLiteral("popular")] = QJsonArray{QStringLiteral("llama3.2")};
        root[QStringLiteral("new")] = QJsonArray{QStringLiteral("llama3.2")};
        root[QStringLiteral("models")] = QJsonArray{m1};
        if (cache.open(QIODevice::WriteOnly)) {
            cache.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
            cache.close();
        }

        ModelExplorer dlg(QStringLiteral("http://127.0.0.1:1"));
        dlg.show();
        const bool feedAppeared = waitFor([&]() { return dlg.feedCardCount() > 0; }, 2000);
        check(feedAppeared, "explorer: home feed shows models without a search");
        check(dlg.remoteStatusText().contains(QStringLiteral("Showing cached feed")),
              "explorer: fresh cache appears instantly and skips the network");
        check(textPresent(&dlg, QStringLiteral("POPULAR")) && textPresent(&dlg, QStringLiteral("NEW")),
              "explorer: feed renders New and Popular sections");
        check(textPresent(&dlg, QStringLiteral("download size 1.9 GiB")),
              "explorer: card shows download size in GiB");
        check(textPresent(&dlg, QStringLiteral("tools")), "explorer: card shows capability tags");
        check(textPresent(&dlg, QStringLiteral("3B")), "explorer: card shows parameter count");
        check(textPresent(&dlg, QStringLiteral("Q4_K_M")), "explorer: card shows quantization");
        auto *tagList = dlg.findChild<QListWidget *>(QStringLiteral("explorerTags"));
        check(tagList && tagList->count() > 0, "explorer: selecting a model loads its versions");
        dlg.close();

        QFile::remove(cachePath);
        if (hadCache) {
            QFile restore(cachePath);
            if (restore.open(QIODevice::WriteOnly)) {
                restore.write(oldCache);
                restore.close();
            }
        }

        // Offline with no cache falls back to the bundled popular list.
        qputenv("CAMEL_EXPLORER_OFFLINE", "1");
        ModelExplorer offlineDlg(QStringLiteral("http://127.0.0.1:1"));
        offlineDlg.show();
        check(offlineDlg.feedCardCount() == 0
                  && (textPresent(&offlineDlg, QStringLiteral("Loading New models"))
                      || textPresent(&offlineDlg, QStringLiteral("Loading the model feed"))),
              "explorer: loading placeholders show before data arrives");
        const bool fallbackShown = waitFor([&]() {
            return offlineDlg.feedCardCount() > 0 && offlineDlg.feedShowsFallback()
                   && offlineDlg.remoteStatusText().contains(QStringLiteral("Couldn't refresh"));
        }, 2000);
        check(fallbackShown, "explorer: offline mode falls back to bundled popular models");
        check(offlineDlg.remoteStatusText().contains(QStringLiteral("Couldn't refresh")),
              "explorer: offline mode shows a polite refresh message");
        offlineDlg.close();
        qunsetenv("CAMEL_EXPLORER_OFFLINE");
    }

    // ---- Model family matching unit tests ---------------------------------
    {
        struct Case { const char *name; const char *family; };
        const Case cases[] = {
            {"llama3.2", "llama"}, {"llama3.2-vision", "llama"},
            {"codellama:7b", "llama"}, {"qwen3-coder", "qwen"},
            {"granite3.1-moe", "granite"}, {"smollm2", "smollm"},
            {"gemma2:2b", "gemma"}, {"mistral:7b", "mistral"},
            {"mixtral:8x7b", "mistral"}, {"deepseek-r1", "deepseek"},
            {"phi4", "phi"},             {"starcoder2", ""}, {"llava:13b", "llava"}, {"nomic-embed-text", ""},
            {"yi:34b", "yi"}, {"falcon:7b", "falcon"},
            {"command-r", "cohere"}, {"command-r-plus", "cohere"},
            {"user/llama3.2", "llama"}, {"org/qwen2.5:7b", "qwen"},
            {"gpt-4o", ""}, {"unknown-model", ""},
            {"mxbai-embed-large", ""}
        };
        for (const Case &c : cases) {
            const QString got = ModelExplorer::modelFamily(QString::fromLatin1(c.name));
            const QString want = QString::fromLatin1(c.family);
            check(got == want, QStringLiteral("modelFamily: %1 -> %2").arg(c.name, c.family));
        }
    }

    // ---- Fit estimate unit tests -----------------------------------------
    {
        const qint64 gib = 1024LL * 1024 * 1024;
        const qint64 m46 = static_cast<qint64>(4.6 * gib);
        const qint64 budget75 = static_cast<qint64>(7.5 * gib);
        const QString t1 = ModelExplorer::fitEstimateText(m46, budget75, false, true);
        check(t1.contains(QStringLiteral("Tight")), "fit: llama3.1 4.6 GiB is Tight at 7.5 GiB available");
        check(t1.contains(QStringLiteral("5.5 GiB")), "fit: llama3.1 needs about 5.5 GiB");
        check(t1.contains(QStringLiteral("7.5 GiB")), "fit: available 7.5 GiB shown");
        check(t1.contains(QStringLiteral("(RAM)")), "fit: no dGPU says RAM");
        check(!t1.contains(QStringLiteral("VRAM")), "fit: no dGPU does not mention VRAM");

        const qint64 m19 = static_cast<qint64>(1.9 * gib);
        const QString t2 = ModelExplorer::fitEstimateText(m19, budget75, false, true);
        check(t2.contains(QStringLiteral("Should fit")), "fit: llama3.2 1.9 GiB should fit");

        const qint64 budgetTight = static_cast<qint64>(2.5 * gib);
        const QString t3 = ModelExplorer::fitEstimateText(m46, budgetTight, false, false);
        check(t3.contains(QStringLiteral("Won't fit")), "fit: over budget is Won't fit");

        const qint64 budgetDgpu = static_cast<qint64>(11.5 * gib);
        const QString t4 = ModelExplorer::fitEstimateText(m46, budgetDgpu, true, false);
        check(t4.contains(QStringLiteral("RAM + VRAM")), "fit: dGPU mentions RAM + VRAM");

        check(ModelExplorer::fitState(m46, budget75) == QStringLiteral("tight"), "fitState: tight case");
        check(ModelExplorer::fitState(m19, budget75) == QStringLiteral("should"), "fitState: should case");
    }

    // ---- Optional live Explorer check (only when explicitly requested) ------
    if (qEnvironmentVariableIsSet("CAMEL_TEST_EXPLORER_LIVE")) {
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QFile::remove(cacheDir + QStringLiteral("/explorer_cache.json"));
        ModelExplorer live(QStringLiteral("http://127.0.0.1:1"));
        live.show();
        const bool liveFeed = waitFor([&]() {
            return live.feedCardCount() > 0
                   && (live.remoteStatusText().contains(QStringLiteral("Feed updated"))
                       || live.remoteStatusText().contains(QStringLiteral("Couldn't refresh")));
        }, 30000, 100);
        check(liveFeed && live.remoteStatusText().contains(QStringLiteral("Feed updated")),
              "explorer live: feed loaded from ollama.com");
        if (liveFeed && live.remoteStatusText().contains(QStringLiteral("Feed updated"))) {
            check(textPresent(&live, QStringLiteral("NEW")), "explorer live: New section rendered");
            check(textPresent(&live, QStringLiteral("POPULAR")), "explorer live: Popular section rendered");
            const bool sizedCards = waitFor([&]() {
                return textPresent(&live, QStringLiteral("download size"));
            }, 15000, 100);
            check(sizedCards, "explorer live: sizes are shown");
            if (qEnvironmentVariableIsSet("CAMEL_TEST_SCREENSHOTS"))
                live.grab().save(QStringLiteral("/tmp/camel-explorer.png"));
            const bool fitsShown = waitFor([&]() {
                return textPresent(&live, QStringLiteral("FITS YOUR MACHINE"))
                       || textPresent(&live, QStringLiteral("Should fit"))
                       || textPresent(&live, QStringLiteral("Tight"))
                       || textPresent(&live, QStringLiteral("Won't fit"));
            }, 20000, 100);
            check(fitsShown, "explorer live: Fits your machine section appears when sizes/memory are known");
            const bool gotExact = waitFor([&]() {
                auto *tags = live.findChild<QListWidget *>(QStringLiteral("explorerTags"));
                if (!tags || tags->count() == 0)
                    return false;
                for (int i = 0; i < tags->count(); ++i) {
                    if (tags->item(i)->text().contains(QStringLiteral(" GiB")))
                        return true;
                }
                return false;
            }, 20000, 100);
            check(gotExact, "explorer live: manifest download size resolved to GiB");
            qInfo().noquote() << "LIVE_STATUS:" << live.remoteStatusText() << "cards:" << live.feedCardCount();
        } else {
            qInfo().noquote() << "LIVE_STATUS:" << live.remoteStatusText();
        }
        live.close();
    }

    QFrame *headerBar = w.findChild<QFrame *>(QStringLiteral("headerBar"));
    QFrame *composerBar = w.findChild<QFrame *>(QStringLiteral("composerBar"));
    QPushButton *thinkingToggle = findButton(&w, QStringLiteral("Thinking"));
    QPushButton *toolsToggle = findButton(&w, QStringLiteral("Tools"));
    QPushButton *writesToggle = findButton(&w, QStringLiteral("Writes"));
    check(thinkingToggle && toolsToggle && writesToggle, "toggles: Thinking/Tools/Writes exist");
    check(thinkingToggle && composerBar && composerBar->isAncestorOf(thinkingToggle),
          "toggles: Thinking is in the composer bar");
    check(toolsToggle && composerBar && composerBar->isAncestorOf(toolsToggle),
          "toggles: Tools is in the composer bar");
    check(thinkingToggle && headerBar && !headerBar->isAncestorOf(thinkingToggle),
          "toggles: Thinking removed from header");
    check(thinkingToggle && thinkingToggle->isVisible() && toolsToggle && toolsToggle->isVisible(),
          "toggles: Thinking + Tools visible for supported model");

    QPlainTextEdit *composer = w.findChild<QPlainTextEdit *>(QStringLiteral("composerInput"));
    QPushButton *sendBtn = findButton(&w, QStringLiteral("Send"));
    check(composer && sendBtn, "ui: composer + Send found");
    QListWidget *sessionList = w.findChild<QListWidget *>(QStringLiteral("sessionList"));
    check(sessionList != nullptr, "sessions: sidebar list found");
    auto sessionHas = [&](const QString &needle) {
        if (!sessionList)
            return false;
        for (int i = 0; i < sessionList->count(); ++i) {
            if (sessionList->item(i)->text().contains(needle))
                return true;
        }
        return false;
    };
    auto savedCount = [&]() {
        int n = 0;
        if (!sessionList)
            return 0;
        for (int i = 0; i < sessionList->count(); ++i) {
            if (sessionList->item(i)->data(Qt::UserRole).toString() == QStringLiteral("saved"))
                ++n;
        }
        return n;
    };
    check(sessionHas(QStringLiteral("New chat (unsaved)")), "sessions: fresh chat labelled 'New chat (unsaved)'");
    check(savedCount() == 0, "sessions: fresh chat not in saved list");

    auto sendPrompt = [&](const QString &prompt) {
        composer->setPlainText(prompt);
        sendBtn->click();
        QCoreApplication::processEvents();
    };

    auto badgeOn = [&](const QString &text) {
        for (QLabel *l : w.findChildren<QLabel *>(QStringLiteral("badgeOn"))) {
            if (l->text() == text)
                return true;
        }
        return false;
    };
    auto badgeOff = [&](const QString &text) {
        for (QLabel *l : w.findChildren<QLabel *>(QStringLiteral("badgeOff"))) {
            if (l->text() == text)
                return true;
        }
        return false;
    };
    {
        QLabel *completionBadge = nullptr;
        for (QLabel *l : w.findChildren<QLabel *>()) {
            if (l->text() == QStringLiteral("completion"))
                completionBadge = l;
        }
        check(completionBadge && completionBadge->objectName() == QStringLiteral("badgeOn") && badgeOn(QStringLiteral("tools"))
                  && badgeOn(QStringLiteral("thinking")),
              "badges: completion, tools and thinking on for the default model");
    }

    // ---- Conditional toggles: switch model to notools / nothink --------
    if (modelCombo) {
        int idx = modelCombo->findText(QStringLiteral("notools:7b"));
        if (idx >= 0) {
            modelCombo->setCurrentIndex(idx);
            emit modelCombo->activated(idx);
        }
        const bool toolsHidden = waitFor([&]() {
            return textPresent(&w, QStringLiteral("Model: notools:7b")) && toolsToggle && !toolsToggle->isVisible();
        }, 6000);
        check(toolsHidden, "toggles: Tools hidden for notools:7b");
        check(thinkingToggle && thinkingToggle->isVisible(), "toggles: Thinking stays visible for notools:7b");
        check(badgeOff(QStringLiteral("tools")) && badgeOn(QStringLiteral("thinking")),
              "badges: tools badge off for notools:7b");
        idx = modelCombo->findText(QStringLiteral("nothink:7b"));
        if (idx >= 0) {
            modelCombo->setCurrentIndex(idx);
            emit modelCombo->activated(idx);
        }
        const bool thinkHidden = waitFor([&]() {
            return textPresent(&w, QStringLiteral("Model: nothink:7b")) && thinkingToggle && !thinkingToggle->isVisible();
        }, 6000);
        check(thinkHidden, "toggles: Thinking hidden for nothink:7b");
        idx = modelCombo->findText(QStringLiteral("mock-model:7b"));
        if (idx >= 0) {
            modelCombo->setCurrentIndex(idx);
            emit modelCombo->activated(idx);
        }
        const bool bothBack = waitFor([&]() {
            return textPresent(&w, QStringLiteral("Model: mock-model:7b")) && thinkingToggle && thinkingToggle->isVisible()
                   && toolsToggle && toolsToggle->isVisible();
        }, 6000);
        check(bothBack, "toggles: both visible again for mock-model:7b");
        check(badgeOn(QStringLiteral("tools")) && badgeOn(QStringLiteral("thinking")),
              "badges: tools and thinking badges back on for mock-model:7b");
        pump(250);
    }

    // ---- Backend dropdown refreshes model list -------------------------
    if (backendCombo && modelCombo) {
        backendCombo->setCurrentIndex(1); // openrouter
        emit backendCombo->activated(1);
        const bool orOk = waitFor([&]() {
            return textPresent(&w, QStringLiteral("Backend: openrouter"))
                   && modelCombo->findText(QStringLiteral("openai/gpt-4o-mini")) >= 0;
        }, 6000);
        check(orOk, "dropdown: backend change to openrouter refreshes model list");
        backendCombo->setCurrentIndex(0); // ollama
        emit backendCombo->activated(0);
        const bool backOk = waitFor([&]() {
            return textPresent(&w, QStringLiteral("Backend: ollama"))
                   && modelCombo->currentText() == QStringLiteral("mock-model:7b");
        }, 6000);
        check(backOk, "dropdown: backend change back to ollama restores model list");
        pump(250);
        if (thinkingToggle) {
            thinkingToggle->click();
            check(waitFor([&]() { return thinkingToggle->isChecked() && logHas(QStringLiteral("\"thinking\": true")); }, 5000),
                  "config: Thinking pill posts /config and updates");
        }
    }

    // ---- Normal chat: bubbles, code block, Copy, stats -----------------
    sendPrompt(QStringLiteral("hello there"));
    bool cleared = waitFor([&]() { return composer->toPlainText().isEmpty(); });
    check(cleared, "chat: input cleared only after /chat stream starts");
    const bool hello = waitFor([&]() { return textPresent(chat, QStringLiteral("Hello ")); });
    check(hello, "chat: token text rendered in AI bubble");
    const bool userBubble = waitFor([&]() {
        return !chat->findChildren<QFrame *>(QStringLiteral("userBubble")).isEmpty();
    });
    check(userBubble, "bubbles: User message uses a userBubble frame");
    check(!chat->findChildren<QFrame *>(QStringLiteral("aiBubble")).isEmpty(), "bubbles: AI reply uses an aiBubble frame");
    {
        QFrame *ub = chat->findChild<QFrame *>(QStringLiteral("userBubble"));
        QFrame *ab = chat->findChild<QFrame *>(QStringLiteral("aiBubble"));
        const int vw = chat->width();
        check(ub && vw > 0 && ub->maximumWidth() <= int(vw * 0.70) + 4, "bubbles: user bubble max width ~65%");
        check(ab && vw > 0 && ab->maximumWidth() >= int(vw * 0.95) && ab->maximumWidth() > ub->maximumWidth(),
              "bubbles: AI reply spans the full chat width");
        QLabel *role = ab ? ab->findChild<QLabel *>(QStringLiteral("bubbleRoleAi")) : nullptr;
        check(role && role->text().startsWith(QStringLiteral("AI · ")), "bubbles: AI header shows 'AI · model'");
        QLabel *uRole = ub ? ub->findChild<QLabel *>(QStringLiteral("bubbleRoleUser")) : nullptr;
        check(uRole && uRole->text().startsWith(QStringLiteral("You")), "bubbles: user header shows 'You · time'");
    }
    const bool code = waitFor([&]() {
        for (QPlainTextEdit *e : chat->findChildren<QPlainTextEdit *>()) {
            if (e->objectName() == QStringLiteral("codeEdit")
                && e->toPlainText().contains(QStringLiteral("print('hi')")))
                return true;
        }
        return false;
    });
    check(code, "chat: code fence rendered as monospace code block");
    pump(120);
    {
        QPlainTextEdit *shortCode = nullptr;
        for (QPlainTextEdit *e : chat->findChildren<QPlainTextEdit *>()) {
            if (e->objectName() == QStringLiteral("codeEdit")
                && e->toPlainText().contains(QStringLiteral("print('hi')")))
                shortCode = e;
        }
        check(shortCode && shortCode->height() <= 70 && shortCode->height() >= 20,
              "code block: short snippet uses compact height (no empty box)");
        check(shortCode && shortCode->verticalScrollBarPolicy() == Qt::ScrollBarAlwaysOff,
              "code block: short snippet has no inner scrollbar");
    }
    QPushButton *copyBtn = nullptr;
    for (QPushButton *b : chat->findChildren<QPushButton *>(QStringLiteral("copyButton")))
        copyBtn = b;
    check(copyBtn != nullptr, "chat: Copy button on code block");
    if (copyBtn) {
        QApplication::clipboard()->clear();
        copyBtn->click();
        QCoreApplication::processEvents();
        check(QApplication::clipboard()->text() == QStringLiteral("print('hi')"),
              "chat: Copy button copies code text");
    }
    const bool stats = waitFor([&]() { return textPresent(chat, QStringLiteral("128 out")); });
    check(stats, "chat: stats line rendered in bubble footer");
    check(waitFor([&]() { return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled(); }),
          "chat: Send restored after done");
    check(labelCount(chat, QStringLiteral("bubbleBody"), QStringLiteral("hello there")) == 1,
          "chat: exactly one user bubble for the prompt");
    w.grab().save(QStringLiteral("/tmp/camel-chat.png")); // best-effort mid-chat screenshot

    // ---- Persistence: saved only after done ----------------------------
    const bool savedNow = waitFor([&]() {
        return savedCount() == 1 && !sessionHas(QStringLiteral("New chat (unsaved)"));
    }, 6000);
    check(savedNow, "sessions: chat saved after first AI done event");
    check(sessionHas(QStringLiteral("hello there")), "sessions: saved session auto-named from first question");
    {
        const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                             + QStringLiteral("/sessions.json");
        QFile f(path);
        bool okFile = f.open(QIODevice::ReadOnly);
        QString body = okFile ? QString::fromUtf8(f.readAll()) : QString();
        f.close();
        check(okFile && body.contains(QStringLiteral("hello there")) && body.contains(QStringLiteral("print('hi')")),
              "sessions: transcript persisted to sessions.json");
    }

    // ---- Markdown rendering (headings, emphasis, lists, quotes, links) --
    sendPrompt(QStringLiteral("MARKDOWN please"));
    const bool mdOk = waitFor([&]() {
        for (QLabel *l : chat->findChildren<QLabel *>(QStringLiteral("bubbleBody"))) {
            const QString t = l->text();
            if (l->textFormat() == Qt::RichText && t.contains(QStringLiteral("<b>bold</b>"))
                && t.contains(QStringLiteral("<i>italic</i>")) && t.contains(QStringLiteral("<code"))
                && t.contains(QStringLiteral("<ul")) && t.contains(QStringLiteral("<blockquote"))
                && t.contains(QStringLiteral("<h1")) && t.contains(QStringLiteral("<a href=")))
                return true;
        }
        return false;
    }, 8000);
    check(mdOk, "markdown: headings, bold, italic, inline code, lists, quotes and links rendered");
    {
        bool rawLeft = false;
        for (QLabel *l : chat->findChildren<QLabel *>(QStringLiteral("bubbleBody"))) {
            const QString t = l->text();
            if (l->textFormat() == Qt::RichText
                && (t.contains(QStringLiteral("**")) || t.contains(QStringLiteral("`inline`"))
                    || t.contains(QStringLiteral("[link]"))))
                rawLeft = true;
        }
        check(!rawLeft, "markdown: no raw asterisks or backticks left in the reply");
    }
    {
        bool mdCode = false;
        for (QPlainTextEdit *e : chat->findChildren<QPlainTextEdit *>(QStringLiteral("codeEdit"))) {
            if (e->toPlainText().contains(QStringLiteral("console.log(1)")))
                mdCode = true;
        }
        check(mdCode, "markdown: fenced code block rendered in its own code card");
    }
    waitFor([&]() { return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled(); }, 8000);

    // ---- Long code block: capped height with internal scrolling --------
    sendPrompt(QStringLiteral("LONGCODE please"));
    waitFor([&]() { return textPresent(chat, QStringLiteral("After long block.")); }, 8000);
    waitFor([&]() { return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled(); }, 8000);
    pump(150);
    {
        QPlainTextEdit *longCode = nullptr;
        for (QPlainTextEdit *e : chat->findChildren<QPlainTextEdit *>()) {
            if (e->objectName() == QStringLiteral("codeEdit")
                && e->toPlainText().contains(QStringLiteral("line_59")))
                longCode = e;
        }
        check(longCode != nullptr, "code block: long snippet rendered");
        check(longCode && longCode->height() >= 120 && longCode->height() <= 400,
              "code block: long snippet capped at a reasonable max height");
        check(longCode && longCode->verticalScrollBarPolicy() == Qt::ScrollBarAsNeeded
                  && longCode->verticalScrollBar()->maximum() > 0,
              "code block: capped long snippet scrolls inside the editor");
    }

    // ---- Syntax highlighting: tokens, comments, strings, states --------
    {
        QTextDocument doc;
        doc.setPlainText(QStringLiteral("int x = 1; // return true\nreturn foo(42);"));
        CamelSyntaxHighlighter hl(&doc, QStringLiteral("C++"));
        hl.rehighlight();
        check(sameColor(colorAt(doc, 0, 0), "#C7B8E8"), "syntax: C++ type keyword uses lavender");
        check(sameColor(colorAt(doc, 0, 0), "#C7B8E8") && sameColor(colorAt(doc, 1, 0), "#8FAADC"),
              "syntax: keyword in code uses blue-violet");
        const int cmt = QStringLiteral("int x = 1; // return true").indexOf(QStringLiteral("return"));
        check(sameColor(colorAt(doc, 0, cmt), "#6E7480"),
              "syntax: keywords inside comments stay comment-colored");
        const int fooPos = QStringLiteral("return foo(42);").indexOf(QStringLiteral("foo"));
        check(sameColor(colorAt(doc, 1, fooPos), "#E6D8B8"),
              "syntax: function call names are highlighted");
        const int numPos = QStringLiteral("return foo(42);").indexOf(QStringLiteral("42"));
        check(sameColor(colorAt(doc, 1, numPos), "#D8B26E"),
              "syntax: numbers use muted amber");
    }
    {
        QTextDocument doc;
        doc.setPlainText(QStringLiteral("const char *s = \"if (x) \\\\n\";"));
        CamelSyntaxHighlighter hl(&doc, QStringLiteral("C++"));
        hl.rehighlight();
        const QString line = doc.firstBlock().text();
        const int ifPos = line.indexOf(QStringLiteral("if (x)"));
        const int escPos = line.indexOf(QStringLiteral("\\n"));
        check(sameColor(colorAt(doc, 0, ifPos), "#8FBF9A"),
              "syntax: keywords inside strings stay string-colored");
        check(sameColor(colorAt(doc, 0, escPos), "#C9A7C7"),
              "syntax: string escape sequences highlighted");
    }
    {
        QTextDocument doc;
        doc.setPlainText(QStringLiteral("/* start\nreturn int\n*/\nreturn 1;"));
        CamelSyntaxHighlighter hl(&doc, QStringLiteral("C++"));
        hl.rehighlight();
        check(sameColor(colorAt(doc, 1, 0), "#6E7480")
                  && sameColor(colorAt(doc, 3, 0), "#8FAADC"),
              "syntax: multi-line block comments keep state across lines");
    }
    {
        QTextDocument doc;
        doc.setPlainText(QStringLiteral("x = \"\"\"\nif def class\n\"\"\"\nif True: pass"));
        CamelSyntaxHighlighter hl(&doc, QStringLiteral("Python"));
        hl.rehighlight();
        check(sameColor(colorAt(doc, 1, 0), "#8FBF9A"),
              "syntax: Python triple-quoted strings span multiple lines");
        check(sameColor(colorAt(doc, 3, 0), "#8FAADC")
                  && sameColor(colorAt(doc, 3, 3), "#D8B26E"),
              "syntax: Python keyword and constant colors");
    }
    {
        QTextDocument doc;
        doc.setPlainText(QStringLiteral("# Heading\nSee [link](https://example.com) and `code`\n")
                         + QStringLiteral("--- a\n+++ b\n+added line\n-removed line\n@@ -1 +1 @@"));
        CamelSyntaxHighlighter mdHl(&doc, QStringLiteral("Markdown"));
        mdHl.rehighlight();
        check(sameColor(colorAt(doc, 0, 0), "#D8D2E8"),
              "syntax: markdown headings highlighted");
        const int linkPos = doc.findBlockByNumber(1).text().indexOf(QStringLiteral("https://"));
        check(sameColor(colorAt(doc, 1, linkPos), "#8FAADC"),
              "syntax: markdown links highlighted");
        const int codePos = doc.findBlockByNumber(1).text().indexOf(QStringLiteral("`code`"));
        check(sameColor(colorAt(doc, 1, codePos), "#8FBF9A"),
              "syntax: markdown inline code highlighted");
        CamelSyntaxHighlighter diffHl(&doc, QStringLiteral("Diff"));
        diffHl.rehighlight();
        check(sameColor(colorAt(doc, 4, 0), "#8FBF9A")
                  && sameColor(colorAt(doc, 5, 0), "#D97B7B")
                  && sameColor(colorAt(doc, 6, 0), "#8FAADC"),
              "syntax: diff added/removed/hunk lines highlighted");
    }

    // ---- Markdown table: full height, no nested scroll container -------
    sendPrompt(QStringLiteral("TABLE please"));
    const bool tableOk = waitFor([&]() { return textPresent(chat, QStringLiteral("row 12 col C")); }, 10000);
    check(tableOk, "table: streamed markdown table rendered");
    waitFor([&]() { return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled(); }, 8000);
    pump(200);
    {
        QLabel *tableLabel = findLabelWithText(chat, QStringLiteral("row 12 col C"));
        int innerScrolls = 0;
        for (QScrollArea *a : chat->findChildren<QScrollArea *>()) {
            if (a->objectName() != QStringLiteral("chatScroll"))
                ++innerScrolls;
        }
        check(tableLabel != nullptr, "table: rendered in rich-text bubble body");
        check(innerScrolls == 0, "table: no nested scroll area");
        if (tableLabel) {
            check(tableLabel->height() >= tableLabel->minimumHeight()
                      && tableLabel->height() >= 280,
                  "table: bubble body expands to full table height");
            check(tableLabel->text().contains(QStringLiteral("Done after the table.")),
                  "table: text after the table is kept in the reply");
            const int needed = tableLabel->heightForWidth(tableLabel->width());
            check(needed <= 0 || tableLabel->height() >= needed,
                  "table: bubble body height covers table and following text");
        }
        QPixmap tableShot = w.grab();
        tableShot.save(QStringLiteral("/tmp/camel-table.png"));
    }
    {
        QScrollArea *area = w.findChild<QScrollArea *>(QStringLiteral("chatScroll"));
        check(area && area->horizontalScrollBar()->maximum() == 0,
              "chat: no horizontal scroll range after long replies");
        check(area && chat->width() <= area->viewport()->width(),
              "chat: canvas width fits the viewport");
    }
    {
        // Regenerate on an earlier AI reply: Cancel must keep every bubble.
        QList<QFrame *> aiBubbles = chat->findChildren<QFrame *>(QStringLiteral("aiBubble"));
        const int bubblesBefore = aiBubbles.size();
        QPushButton *regenEarly = aiBubbles.isEmpty()
                                      ? nullptr
                                      : aiBubbles.first()->findChild<QPushButton *>(QStringLiteral("msgRegenButton"));
        check(regenEarly != nullptr, "regen: button found on an earlier AI reply");
        if (regenEarly) {
            QTimer::singleShot(50, [&]() {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    QAbstractButton *no = box->button(QMessageBox::No);
                    if (!no) {
                        for (QAbstractButton *b : box->buttons()) {
                            if (b->text().contains(QStringLiteral("No"))) {
                                no = b;
                                break;
                            }
                        }
                    }
                    if (no)
                        no->click();
                }
            });
            regenEarly->click();
            pump(150);
            check(chat->findChildren<QFrame *>(QStringLiteral("aiBubble")).size() == bubblesBefore
                      && textPresent(chat, QStringLiteral("Hello ")),
                  "regen: Cancel keeps the AI reply and later messages");
        }
    }

    // ---- Refresh does not duplicate bubbles ----------------------------
    QPushButton *refreshBtn = w.findChild<QPushButton *>(QStringLiteral("iconButton"));
    if (refreshBtn)
        refreshBtn->click();
    pump(1200);
    check(labelCount(chat, QStringLiteral("bubbleBody"), QStringLiteral("hello there")) == 1,
          "refresh: no duplicate user bubbles");
    check(savedCount() == 1, "refresh: saved session count unchanged");
    check(sendBtn->isEnabled() && sendBtn->text() == QStringLiteral("Send"), "refresh: composer idle after refresh");

    // ---- Split NDJSON line ---------------------------------------------
    sendPrompt(QStringLiteral("SPLIT please"));
    const bool splitOk = waitFor([&]() { return textPresent(chat, QStringLiteral("split-token")); }, 10000);
    check(splitOk, "ndjson: token split across reads reassembled");
    waitFor([&]() { return sendBtn->text() == QStringLiteral("Send"); });

    // ---- No trailing newline on final line -----------------------------
    sendPrompt(QStringLiteral("NONL please"));
    const bool nonlOk = waitFor([&]() {
        return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled();
    }, 10000);
    check(nonlOk, "ndjson: stream without trailing newline finishes");
    pump(400);

    // ---- Interactive console -------------------------------------------
    QLineEdit *consoleInput = w.findChild<QLineEdit *>(QStringLiteral("consoleInput"));
    check(consoleInput != nullptr, "console: command input found");
    auto runConsole = [&](const QString &cmd) {
        consoleInput->setText(cmd);
        QMetaObject::invokeMethod(consoleInput, "returnPressed");
        QCoreApplication::processEvents();
    };
    {
        QPlainTextEdit *con = w.findChild<QPlainTextEdit *>(QStringLiteral("consoleEdit"));
        bool timestamped = false;
        if (con) {
            const QStringList lines = con->toPlainText().split(QLatin1Char('\n'));
            for (const QString &l : lines) {
                if (l.contains(QStringLiteral("Engine ready")) || l.contains(QStringLiteral("Camel started"))) {
                    // "[HH:mm:ss] text"
                    timestamped = l.startsWith(QLatin1Char('[')) && l.mid(1, 8).contains(QLatin1Char(':'));
                    if (timestamped)
                        break;
                }
            }
        }
        check(timestamped, "console: log lines are timestamped API events");
    }
    {
        QPlainTextEdit *con = w.findChild<QPlainTextEdit *>(QStringLiteral("consoleEdit"));
        check(con && con->isReadOnly(), "console: log area is read-only");
    }
    runConsole(QStringLiteral(":help"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Console commands:")); }, 1500),
          "console: :help lists the ollama-tui commands");

    const QString beforeStatus = consoleText(&w);
    runConsole(QStringLiteral(":status"));
    check(waitFor([&]() {
              const QString t = consoleText(&w);
              return t.size() > beforeStatus.size() && t.contains(QStringLiteral("Backend:"))
                     && t.contains(QStringLiteral("Abilities:")) && t.contains(QStringLiteral("Generating:"));
          }, 5000),
          "console: :status runs GET /status and prints status lines");

    runConsole(QStringLiteral(":tokens"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Last reply:")); }, 2000),
          "console: :tokens prints token totals and last reply stats");
    runConsole(QStringLiteral(":models"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("* mock-model:7b")); }, 3000),
          "console: :models lists the backend models with the active one marked");
    runConsole(QStringLiteral(":ctx"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Chat:")) && consoleText(&w).contains(QStringLiteral("[You]")); }, 5000),
          "console: :ctx prints the chat from GET /session");

    runConsole(QStringLiteral(":writes on"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Sending writes on via POST /config")); }, 4000),
          "console: :writes on posts /config");
    check(waitFor([&]() { return writesToggle && writesToggle->isChecked(); }, 4000),
          "console: :writes on updates the Writes pill");
    check(waitFor([&]() { return logHas(QStringLiteral("\"writes\": true")); }, 4000),
          "console: :writes on reached the engine");

    runConsole(QStringLiteral(":set temp 0.3"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Sending :set temp 0.3 via POST /config")); }, 4000),
          "console: :set temp 0.3 posts /config");
    check(waitFor([&]() { return logHas(QStringLiteral("\"temperature\": 0.3")); }, 4000),
          "console: :set temp reached the engine");

    runConsole(QStringLiteral(":compact"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral(":compact is not available")); }, 4000),
          "console: :compact explains the API limit");
    runConsole(QStringLiteral(":cost"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Tokens in this run")); }, 2000),
          "console: :cost reports tokens and price state");
    runConsole(QStringLiteral(":price"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("No prices set")); }, 2000),
          "console: :price reads the price state from config");
    runConsole(QStringLiteral(":bogus"));
    check(waitFor([&]() { return consoleText(&w).contains(QStringLiteral("Unknown command")); }, 4000),
          "console: unknown command shows a clear message");
    check(logHas(QStringLiteral("POST /command")), "console: POST /command probed first");

    // ---- Model settings sync (sliders + context line edit) -------------
    QPlainTextEdit *systemEdit = w.findChild<QPlainTextEdit *>(QStringLiteral("systemPromptEdit"));
    QSlider *tempSlider = w.findChild<QSlider *>(QStringLiteral("tempSlider"));
    QSlider *topPSlider = w.findChild<QSlider *>(QStringLiteral("topPSlider"));
    QSlider *topKSlider = w.findChild<QSlider *>(QStringLiteral("topKSlider"));
    QLineEdit *contextEdit = w.findChild<QLineEdit *>(QStringLiteral("contextEdit"));
    QPushButton *saveSettingsBtn = findButton(&w, QStringLiteral("Save settings"));
    check(systemEdit && tempSlider && topPSlider && topKSlider && contextEdit && saveSettingsBtn,
          "settings: system prompt, temperature, top_p, top_k, context tokens and Save found");
    if (systemEdit && tempSlider && topPSlider && topKSlider && contextEdit && saveSettingsBtn) {
        if (actSettings) {
            actSettings->click();
            QCoreApplication::processEvents();
        }
        check(waitFor([&]() { return tempSlider->value() == 30; }, 3000),
              "settings: current temperature loaded from engine status (:set temp 0.3)");
        check(std::abs(topPSlider->value() - 90) <= 1 && topKSlider->value() == 40,
              "settings: top_p and top_k loaded from engine status");
        systemEdit->setPlainText(QStringLiteral("You are a terse assistant."));
        tempSlider->setValue(45);
        topPSlider->setValue(80);
        topKSlider->setValue(25);
        contextEdit->setText(QStringLiteral("4096"));
        saveSettingsBtn->click();
        QCoreApplication::processEvents();
        check(waitFor([&]() {
                  QLabel *feedback = findLabelWithText(&w, QStringLiteral("Saved"));
                  return feedback && feedback->isVisible();
              }, 5000),
              "settings: Save shows confirmation feedback");
        check(waitFor([&]() { return logHas(QStringLiteral("\"system\": \"You are a terse assistant.\""))
                                     && logHas(QStringLiteral("\"top_p\": 0.8"))
                                     && logHas(QStringLiteral("\"top_k\": 25"))
                                     && logHas(QStringLiteral("\"context_tokens\": 4096"))
                                     && logHas(QStringLiteral("\"temperature\": 0.45")); }, 4000),
              "settings: POST /config carries all settings");
        tempSlider->setValue(125);
        if (refreshBtn)
            refreshBtn->click();
        check(waitFor([&]() { return tempSlider->value() == 45; }, 5000),
              "settings: refresh reloads saved values from engine");
        w.grab().save(QStringLiteral("/tmp/camel-settings.png"));
    }

    // ---- Approval flow --------------------------------------------------
    sendPrompt(QStringLiteral("PENDING please"));
    const bool panelShown = waitFor([&]() {
        return !buttonsWithText(&w, QStringLiteral("Accept All")).isEmpty();
    }, 8000);
    check(panelShown, "approve: panel appears on pending_change");
    bool writeListed = false;
    bool trashListed = false;
    for (QCheckBox *c : w.findChildren<QCheckBox *>()) {
        if (c->text().contains(QStringLiteral("[WRITE]")) && c->text().contains(QStringLiteral("hello.txt")))
            writeListed = true;
        if (c->text().contains(QStringLiteral("[TRASH]")))
            trashListed = true;
    }
    check(writeListed, "approve: WRITE file listed");
    check(trashListed, "approve: TRASH file listed");
    QPushButton *acceptAll = findButton(&w, QStringLiteral("Accept All"));
    if (acceptAll)
        acceptAll->click();
    QCoreApplication::processEvents();
    const bool approved = waitFor([&]() { return textPresent(chat, QStringLiteral("Approved=")); }, 10000);
    check(approved, "approve: stream resumed after approval");
    waitFor([&]() { return sendBtn->text() == QStringLiteral("Send"); });

    // ---- Cancel ---------------------------------------------------------
    sendPrompt(QStringLiteral("SLOW please"));
    const bool stopShown = waitFor([&]() {
        return sendBtn->text() == QStringLiteral("Stop") && sendBtn->isEnabled();
    }, 6000);
    check(stopShown, "cancel: Send turns into an enabled Stop button while generating");
    check(composer->toPlainText().isEmpty(), "cancel: input cleared after stream start");
    sendBtn->click(); // Stop
    QCoreApplication::processEvents();
    const bool cancelled = waitFor([&]() {
        return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled();
    }, 8000);
    check(cancelled, "cancel: Stop calls /cancel and Send is restored");
    pump(400);

    // ---- New chat stays unsaved until done; error path does not save ---
    QPushButton *newBtn = findButton(&w, QStringLiteral("+ New Chat"));
    check(newBtn != nullptr, "new: New Chat button found");
    const int savedBeforeNew = savedCount();
    if (newBtn)
        newBtn->click();
    check(waitFor([&]() { return !textPresent(chat, QStringLiteral("print('hi')")); }, 4000),
          "new: chat area cleared after New Chat");
    check(waitFor([&]() { return sessionHas(QStringLiteral("New chat (unsaved)")) && savedCount() == savedBeforeNew; }, 4000),
          "new: sidebar shows 'New chat (unsaved)', saved list unchanged");

    sendPrompt(QStringLiteral("ERROR please"));
    const bool errShown = waitFor([&]() { return textPresent(chat, QStringLiteral("mock engine boom")); }, 8000);
    check(errShown, "error: error event shown inside the AI bubble");
    const bool errDone = waitFor([&]() {
        return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled();
    }, 8000);
    check(errDone, "error: Send restored after error stream ends");
    pump(600);
    check(sessionHas(QStringLiteral("New chat (unsaved)")) && savedCount() == savedBeforeNew,
          "sessions: chat without a done event is not saved");

    sendPrompt(QStringLiteral("hello again"));
    const bool savedAgain = waitFor([&]() {
        return savedCount() == savedBeforeNew + 1 && !sessionHas(QStringLiteral("New chat (unsaved)"));
    }, 8000);
    check(savedAgain, "sessions: new chat moved into saved list after first done");
    // "ERROR please" was the first question of this chat, so it names the session.
    check(sessionHas(QStringLiteral("ERROR please")), "sessions: new session auto-named from its first question");
    waitFor([&]() { return sendBtn->text() == QStringLiteral("Send"); });

    // ---- Saved session resume (live chat) -------------------------------
    QListWidgetItem *savedItem = nullptr;
    for (int i = 0; i < sessionList->count(); ++i) {
        QListWidgetItem *it = sessionList->item(i);
        if (it->data(Qt::UserRole).toString() == QStringLiteral("saved")
            && it->text().contains(QStringLiteral("hello there"))) {
            savedItem = it;
            break;
        }
    }
    check(savedItem != nullptr, "sessions: first saved session still in list");
    if (savedItem) {
        const QString savedId = savedItem->data(Qt::UserRole + 1).toString();
        emit sessionList->itemClicked(savedItem);
        QCoreApplication::processEvents();
        auto codeShown = [&](const QString &needle) {
            for (QPlainTextEdit *e : chat->findChildren<QPlainTextEdit *>()) {
                if (e->objectName() == QStringLiteral("codeEdit") && e->toPlainText().contains(needle))
                    return true;
            }
            return false;
        };
        const bool resumed = waitFor([&]() {
            return codeShown(QStringLiteral("print('hi')")) && composer->isEnabled()
                   && logHas(QStringLiteral("POST /session/load"));
        }, 5000);
        check(resumed, "sessions: clicking a saved session resumes it as a live chat");
        check(waitFor([&]() { return logHas(QStringLiteral("\"messages\"")) && logHas(QStringLiteral("\"settings\"")); }, 3000),
              "sessions: resume sends messages and settings to /session/load");
        check(waitFor([&]() {
                  for (int i = 0; i < sessionList->count(); ++i) {
                      QListWidgetItem *it = sessionList->item(i);
                      if (it->data(Qt::UserRole).toString() == QStringLiteral("saved"))
                          return it->data(Qt::UserRole + 1).toString() == savedId;
                  }
                  return false;
              }, 3000),
              "sessions: resumed chat moves to the top of the history");
        sendPrompt(QStringLiteral("what did I just say earlier?"));
        check(waitFor([&]() { return logHas(QStringLiteral("what did I just say earlier?")); }, 5000),
              "sessions: follow-up in a resumed chat reaches /chat");
        waitFor([&]() { return sendBtn->text() == QStringLiteral("Send"); }, 8000);
        pump(300);
        const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                             + QStringLiteral("/sessions.json");
        QFile f(path);
        const QString body = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        check(body.contains(QStringLiteral("what did I just say earlier?")),
              "sessions: resumed chat autosaves the new reply");
        QPushButton *newBtn2 = findButton(&w, QStringLiteral("+ New Chat"));
        if (newBtn2)
            newBtn2->click();
        check(waitFor([&]() { return composer->isEnabled() && !codeShown(QStringLiteral("print('hi')")); }, 4000),
              "sessions: New Chat after resume returns to an empty composer");
        check(waitFor([&]() { return sessionHas(QStringLiteral("New chat (unsaved)")); }, 4000),
              "sessions: after New Chat the sidebar shows an unsaved chat");
        check(body.contains(savedId), "sessions: old resumed chat is still saved after New Chat");
    }

    // ---- Session row actions: Duplicate / Delete ------------------------
    {
        if (actChats) {
            actChats->click();
            QCoreApplication::processEvents();
        }
        auto savedItemAt = [&](int savedIndex) -> QListWidgetItem * {
            int seen = 0;
            for (int i = 0; i < sessionList->count(); ++i) {
                QListWidgetItem *it = sessionList->item(i);
                if (it->data(Qt::UserRole).toString() == QStringLiteral("saved")) {
                    if (seen == savedIndex)
                        return it;
                    ++seen;
                }
            }
            return nullptr;
        };
        QListWidgetItem *orig = savedItemAt(0);
        check(orig != nullptr, "actions: saved chat row found");
        if (orig) {
            sessionList->scrollToItem(orig);
            QCoreApplication::processEvents();
            QWidget *vp = sessionList->viewport();
            const QRect rowRect = sessionList->visualItemRect(orig);
            const int y = rowRect.top() + (rowRect.height() - 20) / 2;
            const QRect delRect(rowRect.right() - 4 - 20 + 1, y, 20, 20);
            const QRect dupRect(delRect.left() - 2 - 20, y, 20, 20);
            auto sendMouse = [&](QEvent::Type type, const QPoint &pos, Qt::MouseButton btn = Qt::NoButton,
                                 Qt::MouseButtons buttons = Qt::NoButton) {
                QMouseEvent ev(type, pos, vp->mapToGlobal(pos), btn, buttons, Qt::NoModifier);
                QCoreApplication::sendEvent(vp, &ev);
                QCoreApplication::processEvents();
            };
            sendMouse(QEvent::MouseMove, rowRect.center());
            check(vp->cursor().shape() != Qt::PointingHandCursor,
                  "actions: no hand cursor over chat text");
            sendMouse(QEvent::MouseMove, dupRect.center());
            check(vp->cursor().shape() == Qt::PointingHandCursor,
                  "actions: hand cursor over row button");
            sendMouse(QEvent::MouseMove, delRect.center());
            w.grab().save(QStringLiteral("/tmp/camel-session-actions.png"));
            sendMouse(QEvent::Leave, QPoint(-1, -1));
            check(vp->cursor().shape() != Qt::PointingHandCursor,
                  "actions: hover clears when pointer leaves list");

            const int before = savedCount();
            const QString origId = orig->data(Qt::UserRole + 1).toString();
            sendMouse(QEvent::MouseMove, dupRect.center());
            sendMouse(QEvent::MouseButtonPress, dupRect.center(), Qt::LeftButton, Qt::LeftButton);
            sendMouse(QEvent::MouseButtonRelease, dupRect.center(), Qt::LeftButton, Qt::NoButton);
            const bool dupOk = waitFor([&]() { return savedCount() == before + 1; }, 3000);
            check(dupOk, "actions: Duplicate adds a saved chat");
            sessionList->scrollToTop();
            pump(100);
            QListWidgetItem *copy = nullptr;
            int origRow = -1, copyRow = -1;
            for (int i = 0; i < sessionList->count(); ++i) {
                QListWidgetItem *it = sessionList->item(i);
                if (it->data(Qt::UserRole).toString() != QStringLiteral("saved"))
                    continue;
                if (it->data(Qt::UserRole + 1).toString() == origId)
                    origRow = i;
                if (it->text().endsWith(QStringLiteral(" (copy)")))
                    copy = it;
            }
            copyRow = copy ? sessionList->row(copy) : -1;
            check(copy && copyRow == origRow + 1, "actions: copy is named '<name> (copy)' and placed after original");
            if (copy) {
                const QString copyId = copy->data(Qt::UserRole + 1).toString();
                check(copyId != origId, "actions: copy gets a new unique id");
                const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                     + QStringLiteral("/sessions.json");
                QFile f(path);
                const QString body = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
                check(body.contains(copyId), "actions: copy is persisted to sessions.json");

                sessionList->scrollToItem(copy);
                pump(100);
                const QRect copyRect = sessionList->visualItemRect(copy);
                const int cy = copyRect.top() + (copyRect.height() - 20) / 2;
                const QRect copyDel(copyRect.right() - 4 - 20 + 1, cy, 20, 20);
                bool cancelDefault = false;
                QTimer::singleShot(50, [&]() {
                    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                        cancelDefault = box->defaultButton()
                                        && box->defaultButton()->text() == QStringLiteral("Cancel");
                        if (QAbstractButton *b = box->button(QMessageBox::Cancel)) {
                            b->click();
                        } else {
                            for (QAbstractButton *b : box->buttons()) {
                                if (b->text().contains(QStringLiteral("Cancel")))
                                    b->click();
                            }
                        }
                    }
                });
                sendMouse(QEvent::MouseButtonPress, copyDel.center(), Qt::LeftButton, Qt::LeftButton);
                sendMouse(QEvent::MouseButtonRelease, copyDel.center(), Qt::LeftButton, Qt::NoButton);
                pump(100);
                check(cancelDefault, "actions: Delete dialog defaults to Cancel");
                check(savedCount() == before + 1, "actions: Cancel keeps the chat");

                sessionList->scrollToItem(copy);
                pump(100);
                const QRect copyRect2 = sessionList->visualItemRect(copy);
                const int cy2 = copyRect2.top() + (copyRect2.height() - 20) / 2;
                const QRect copyDel2(copyRect2.right() - 4 - 20 + 1, cy2, 20, 20);
                QTimer::singleShot(50, [&]() {
                    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                        for (QAbstractButton *b : box->buttons()) {
                            if (b->text().contains(QStringLiteral("Delete")))
                                b->click();
                        }
                    }
                });
                sendMouse(QEvent::MouseButtonPress, copyDel2.center(), Qt::LeftButton, Qt::LeftButton);
                sendMouse(QEvent::MouseButtonRelease, copyDel2.center(), Qt::LeftButton, Qt::NoButton);
                const bool deleted = waitFor([&]() { return savedCount() == before; }, 3000);
                check(deleted, "actions: Delete removes the chat after confirmation");
            }

        }
    }

    // ---- Console clear ---------------------------------------------------
    QPushButton *clearConsole = findButton(&w, QStringLiteral("Clear"));
    if (clearConsole) {
        clearConsole->click();
        QCoreApplication::processEvents();
        check(consoleText(&w).isEmpty(), "console: Clear button empties the log");
    }

    // ---- Attachment save / reload / regenerate / delete -----------------
    {
        const QString attachPath = QStringLiteral("/tmp/camel-attach.txt");
        QFile af(attachPath);
        if (af.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            af.write("ATTACHMENT CONTENT MARKER");
            af.close();
        }
        QPushButton *newBtn = findButton(&w, QStringLiteral("+ New Chat"));
        if (newBtn)
            newBtn->click();
        pump(200);
        w.stageAttachmentFiles({attachPath});
        pump(100);
        sendPrompt(QStringLiteral("ATTACH please"));
        const bool chipAppeared = waitFor([&]() {
            for (QPushButton *b : chat->findChildren<QPushButton *>()) {
                if (b->text().contains(QStringLiteral("camel-attach.txt")))
                    return true;
            }
            return false;
        }, 10000);
        check(chipAppeared, "attach: sent user bubble shows attachment chip");
        const bool done = waitFor([&]() { return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled(); }, 10000);
        check(done, "attach: stream finishes");
        bool chipFound = chipAppeared;
        const QString sessionsPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                     + QStringLiteral("/sessions.json");
        auto sessionsBody = [&]() {
            QFile f(sessionsPath);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const bool persisted = waitFor([&]() { return sessionsBody().contains(QStringLiteral("ATTACHMENT CONTENT MARKER")); }, 5000);
        check(persisted, "attach: attachment content persisted to sessions.json");

        // Regenerate the turn and make sure /chat carries the file content.
        QList<QFrame *> aiBubbles = chat->findChildren<QFrame *>(QStringLiteral("aiBubble"));
        QPushButton *regenBtn = aiBubbles.isEmpty() ? nullptr
                                                  : aiBubbles.last()->findChild<QPushButton *>(QStringLiteral("msgRegenButton"));
        if (regenBtn) {
            QTimer::singleShot(50, [&]() {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    QAbstractButton *yes = box->button(QMessageBox::Yes);
                    if (!yes) {
                        for (QAbstractButton *b : box->buttons()) {
                            if (b->text().contains(QStringLiteral("Yes"))) {
                                yes = b;
                                break;
                            }
                        }
                    }
                    if (yes)
                        yes->click();
                }
            });
            regenBtn->click();
            pump(200);
        }
        const bool regenDone = waitFor([&]() { return sendBtn->text() == QStringLiteral("Send") && sendBtn->isEnabled(); }, 10000);
        check(regenDone, "attach: regenerate finishes");
        check(logHas(QStringLiteral("ATTACHMENT CONTENT MARKER")),
              "attach: regenerated /chat request carries attachment content");

        // Reload the saved session and check the chip survives.
        QListWidgetItem *attachItem = nullptr;
        for (int i = 0; i < sessionList->count(); ++i) {
            QListWidgetItem *it = sessionList->item(i);
            if (it->data(Qt::UserRole).toString() == QStringLiteral("saved")
                && it->text().contains(QStringLiteral("ATTACH please"))) {
                attachItem = it;
                break;
            }
        }
        check(attachItem != nullptr, "attach: saved session listed");
        if (attachItem) {
            // The list is rebuilt when status/session refreshes arrive, so keep
            // the id value rather than the item pointer after this click.
            const QString attachId = attachItem->data(Qt::UserRole + 1).toString();
            emit sessionList->itemClicked(attachItem);
            QCoreApplication::processEvents();
            const bool reloaded = waitFor([&]() {
                for (QPushButton *b : chat->findChildren<QPushButton *>()) {
                    if (b->text().contains(QStringLiteral("camel-attach.txt")))
                        return true;
                }
                return false;
            }, 5000);
            check(reloaded, "attach: reloaded user bubble shows attachment chip");

            const QString id = attachId;
            const int before = savedCount();
            QTimer::singleShot(50, [&]() {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    for (QAbstractButton *b : box->buttons()) {
                        if (b->text().contains(QStringLiteral("Delete")))
                            b->click();
                    }
                }
            });
            w.deleteSavedSessionById(id);
            const bool deleted = waitFor([&]() { return savedCount() == before - 1; }, 3000);
            check(deleted, "attach: Delete removes the chat");
            check(!sessionsBody().contains(id), "attach: deleted session removed from sessions.json");
        }
    }

    // ---- Chat still streams while the monitor is open in the sidebar ------
    if (actMonitor && actChats) {
        actMonitor->click();
        QCoreApplication::processEvents();
        MonitorPage *monitor = w.findChild<MonitorPage *>(QStringLiteral("monitorPage"));
        sendPrompt(QStringLiteral("monitor is open"));
        const bool streamedWithMonitor = waitFor([&]() {
            return sendBtn->text() == QStringLiteral("Send")
                   && textPresent(chat, QStringLiteral("Hello world"))
                   && monitor && monitor->isVisible() && monitor->property("sampling").toBool()
                   && composer->isEnabled();
        }, 8000);
        check(streamedWithMonitor, "monitor: reply streams normally while the sidebar monitor is open");
        actChats->click();
        QCoreApplication::processEvents();
        check(monitor && !monitor->isVisible() && !monitor->property("sampling").toBool(),
              "monitor: closing the sidebar monitor stops sampling");
    }

    // ---- Server-side request log ----------------------------------------
    {
        const QString log = readLog();
        QStringList missing;
        const QStringList need = {
            QStringLiteral("GET /status"), QStringLiteral("GET /session"),
            QStringLiteral("POST /chat"), QStringLiteral("POST /config"),
            QStringLiteral("POST /approve"), QStringLiteral("POST /cancel"),
            QStringLiteral("POST /new"), QStringLiteral("POST /command"),
            QStringLiteral("\"backend\": \"openrouter\""),
            QStringLiteral("\"model\": \"notools:7b\""),
            QStringLiteral("\"thinking\": true"),
            QStringLiteral("\"writes\": true"),
        };
        for (const QString &n : need) {
            if (!log.contains(n))
                missing.append(n);
        }
        const bool acceptOk = log.contains(QStringLiteral("\"accept\": true"))
                              || log.contains(QStringLiteral("\"accept\":true"));
        check(missing.isEmpty() && acceptOk, "server log: all endpoints + payloads hit");
        if (!missing.isEmpty() || !acceptOk)
            qWarning().noquote() << "missing:" << missing << "acceptOk:" << acceptOk;
    }

    // ---- Screenshot (best effort) ----------------------------------------
    if (actModels) {
        actModels->click();
        QCoreApplication::processEvents();
    }
    pump(200);
    const QPixmap shot = w.grab();
    shot.save(QStringLiteral("/tmp/camel-ui.png"));

    qInfo() << (g_failures == 0 ? "ALL PASS" : "FAILURES") << g_failures;
    w.close();
    return g_failures == 0 ? 0 : 1;
}
