#include "monitorpage.h"

#include <QEvent>
#include <functional>
#include <QFrame>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QStyleOption>
#include <QUrl>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>

namespace {

// A one-line label that shrinks by eliding with "…" instead of widening the
// sidebar. text() keeps the full string for tooltips, tests and accessibility.
class ElidedLabel : public QLabel {
public:
    explicit ElidedLabel(QWidget *parent = nullptr)
        : QLabel(parent)
    {
        setWordWrap(false);
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setMinimumWidth(0);
        setTextInteractionFlags(Qt::NoTextInteraction);
    }

    QSize sizeHint() const override
    {
        const int h = fontMetrics().height() + 2;
        return QSize(40, h);
    }

    QSize minimumSizeHint() const override
    {
        return QSize(8, fontMetrics().height() + 2);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setFont(font());
        p.setPen(palette().color(foregroundRole()));
        const QRect cr = contentsRect();
        if (cr.width() <= 0)
            return;
        const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, cr.width());
        p.drawText(cr, int(Qt::AlignLeft | Qt::AlignVCenter), shown);
    }
};

QLabel *makeElidedLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    ElidedLabel *label = new ElidedLabel(parent);
    label->setObjectName(objectName);
    label->setText(text);
    label->setToolTip(text);
    return label;
}

void setElidedText(QLabel *label, const QString &text)
{
    if (!label)
        return;
    if (label->text() != text)
        label->setText(text);
    if (label->toolTip() != text)
        label->setToolTip(text);
}

} // namespace

// ---- HistoryGraph -------------------------------------------------------

HistoryGraph::HistoryGraph(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("historyGraph"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumWidth(0);
    setFixedHeight(36);
}

void HistoryGraph::addValue(double percent)
{
    m_values.append(percent);
    while (m_values.size() > 60)
        m_values.removeFirst();
    update();
}

void HistoryGraph::clear()
{
    m_values.clear();
    update();
}

void HistoryGraph::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Let style.qss draw the background and border first.
    QStyleOption opt;
    opt.initFrom(this);
    style()->drawPrimitive(QStyle::PE_Widget, &opt, &p, this);

    const QRectF r = QRectF(rect()).adjusted(3, 3, -3, -3);
    if (r.width() <= 2 || r.height() <= 2)
        return;

    QColor line = palette().color(QPalette::WindowText);
    if (!line.isValid() || line.alpha() == 0)
        line = palette().color(QPalette::Text);
    if (!line.isValid() || line.alpha() == 0)
        return;

    // Horizontal guide lines at 25 / 50 / 75 %.
    QColor grid = line;
    grid.setAlpha(30);
    p.setPen(QPen(grid, 1.0));
    for (int i = 1; i <= 3; ++i) {
        const qreal y = r.top() + r.height() * (1.0 - i / 4.0);
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }

    const int count = m_values.size();
    if (count < 2)
        return;

    const int kSlots = 60;
    const int offset = kSlots - count;
    auto pointFor = [&](int i) -> QPointF {
        const double v = std::clamp(m_values.at(i), 0.0, 100.0);
        const qreal x = r.left() + r.width() * static_cast<qreal>(offset + i) / static_cast<qreal>(kSlots - 1);
        const qreal y = r.bottom() - r.height() * (v / 100.0);
        return QPointF(x, y);
    };

    QPainterPath linePath;
    QPainterPath fillPath;
    bool drawing = false;
    bool haveFill = false;
    for (int i = 0; i < count; ++i) {
        if (m_values.at(i) < 0.0) {
            if (haveFill) {
                QColor fillColor = line;
                fillColor.setAlpha(28);
                p.fillPath(fillPath, fillColor);
                fillPath = QPainterPath();
                haveFill = false;
            }
            drawing = false;
            continue;
        }
        const QPointF pt = pointFor(i);
        if (!drawing) {
            linePath.moveTo(pt);
            fillPath.moveTo(QPointF(pt.x(), r.bottom()));
            fillPath.lineTo(pt);
            drawing = true;
            haveFill = true;
        } else {
            linePath.lineTo(pt);
            fillPath.lineTo(pt);
        }
    }
    if (haveFill) {
        const QPointF last = pointFor(count - 1);
        if (m_values.last() >= 0.0) {
            fillPath.lineTo(QPointF(last.x(), r.bottom()));
            fillPath.closeSubpath();
        }
        QColor fillColor = line;
        fillColor.setAlpha(28);
        p.fillPath(fillPath, fillColor);
    }

    p.setPen(QPen(line, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(linePath);

    if (count > 0 && m_values.last() >= 0.0) {
        p.setPen(Qt::NoPen);
        p.setBrush(line);
        p.drawEllipse(pointFor(count - 1), 2.0, 2.0);
    }
}

// ---- MonitorPage --------------------------------------------------------

MonitorPage::MonitorPage(const QString &ollamaHost, QWidget *parent)
    : QWidget(parent)
    , m_ollamaHost(ollamaHost)
{
    setObjectName(QStringLiteral("monitorPage"));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    setMinimumWidth(0);
    m_backend.reset(createSystemMonitorBackend());
    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &MonitorPage::onTimer);

    m_watcher = new QFutureWatcher<SystemSample>(this);
    connect(m_watcher, &QFutureWatcher<SystemSample>::finished, this, &MonitorPage::onSampleReady);

    m_nam = new QNetworkAccessManager(this);
    buildUi();
}

MonitorPage::~MonitorPage()
{
    m_timer->stop();
    if (m_watcher->isRunning())
        m_watcher->waitForFinished();
    if (m_psReply)
        m_psReply->abort();
}

bool MonitorPage::isSampling() const
{
    return m_timer && m_timer->isActive();
}

void MonitorPage::buildUi()
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("monitorScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setMinimumWidth(0);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    QWidget *canvas = new QWidget(scroll);
    canvas->setObjectName(QStringLiteral("monitorCanvas"));
    canvas->setMinimumWidth(0);
    canvas->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *layout = new QVBoxLayout(canvas);
    layout->setContentsMargins(6, 6, 6, 8);
    layout->setSpacing(5);

    QLabel *heading = new QLabel(QStringLiteral("MONITOR"), canvas);
    heading->setObjectName(QStringLiteral("monitorTitle"));
    heading->setWordWrap(false);
    layout->addWidget(heading);

    m_platformLabel = new QLabel(canvas);
    m_platformLabel->setObjectName(QStringLiteral("muted"));
    m_platformLabel->setWordWrap(true);
    m_platformLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_platformLabel->setMinimumWidth(0);
    layout->addWidget(m_platformLabel);

    // CPU card with compact single-column per-core bars.
    QWidget *cpuCard = new QWidget(canvas);
    cpuCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *cpuOuter = new QVBoxLayout(cpuCard);
    cpuOuter->setContentsMargins(0, 0, 0, 0);
    cpuOuter->setSpacing(0);
    QWidget *cpuMetric = buildMetricCard(QStringLiteral("CPU"), QStringLiteral("monitorCpuValue"),
                                         QStringLiteral("monitorCpuGraph"), QStringLiteral("cpu"),
                                         &m_cpuWidgets);
    cpuOuter->addWidget(cpuMetric);
    auto *cpuFrame = qobject_cast<QFrame *>(cpuMetric);
    if (cpuFrame && cpuFrame->layout()) {
        auto *v = qobject_cast<QVBoxLayout *>(cpuFrame->layout());
        m_cpuDetails = makeElidedLabel(QStringLiteral("Per-core usage: N/A"),
                                       QStringLiteral("monitorDetail"), cpuFrame);
        if (v)
            v->addWidget(m_cpuDetails);
        m_coresToggle = new QPushButton(QStringLiteral("Per-core usage (0 cores)"), cpuFrame);
        m_coresToggle->setObjectName(QStringLiteral("monitorCoresToggle"));
        m_coresToggle->setCheckable(true);
        m_coresToggle->setChecked(m_coresExpanded);
        m_coresToggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        if (v)
            v->addWidget(m_coresToggle);
        m_coreContainer = new QWidget(cpuFrame);
        m_coreContainer->setObjectName(QStringLiteral("coreHolder"));
        m_coreContainer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_coreContainer->setMinimumWidth(0);
        m_coreContainer->setVisible(m_coresExpanded);
        m_coreGrid = new QGridLayout(m_coreContainer);
        m_coreGrid->setContentsMargins(0, 2, 0, 0);
        m_coreGrid->setHorizontalSpacing(6);
        m_coreGrid->setVerticalSpacing(3);
        m_coreGrid->setColumnStretch(1, 1);
        if (v)
            v->addWidget(m_coreContainer);
        connect(m_coresToggle, &QPushButton::toggled, this, [this](bool checked) {
            m_coresExpanded = checked;
            if (m_coreContainer)
                m_coreContainer->setVisible(checked);
        });
    }
    layout->addWidget(cpuCard);

    layout->addWidget(buildMetricCard(QStringLiteral("RAM"), QStringLiteral("monitorRamValue"),
                                      QStringLiteral("monitorRamGraph"), QStringLiteral("ram"),
                                      &m_ramWidgets));

    QWidget *vramMetric = buildMetricCard(QStringLiteral("VRAM"), QStringLiteral("monitorVramValue"),
                                          QStringLiteral("monitorVramGraph"), QStringLiteral("vram"),
                                          &m_vramWidgets);
    if (auto *vf = qobject_cast<QFrame *>(vramMetric)) {
        auto *v = qobject_cast<QVBoxLayout *>(vf->layout());
        m_gpuNamesLabel = makeElidedLabel(QStringLiteral("GPU: N/A"),
                                          QStringLiteral("monitorDetail"), vf);
        m_loadedLabel = makeElidedLabel(QStringLiteral("Loaded model VRAM: N/A"),
                                        QStringLiteral("monitorLoaded"), vf);
        if (v) {
            v->addWidget(m_gpuNamesLabel);
            v->addWidget(m_loadedLabel);
        }
    }
    layout->addWidget(vramMetric);

    QWidget *swapMetric = buildMetricCard(QStringLiteral("Swap"), QStringLiteral("monitorSwapValue"),
                                          QStringLiteral("monitorSwapGraph"), QStringLiteral("swap"),
                                          &m_swapWidgets);
    if (auto *sf = qobject_cast<QFrame *>(swapMetric)) {
        auto *v = qobject_cast<QVBoxLayout *>(sf->layout());
        if (v) {
            QLabel *title = sf->findChild<QLabel *>(QStringLiteral("monitorCardTitle"));
            m_swapTitle = title;
        }
    }
    layout->addWidget(swapMetric);
    layout->addStretch(1);

    scroll->setWidget(canvas);
    outer->addWidget(scroll);

    const QString platform = m_backend ? m_backend->platformName() : QStringLiteral("Unknown");
    const QString subtitle = QStringLiteral("Platform: %1 · 1 s interval · 60 s history").arg(platform);
    setElidedText(m_platformLabel, subtitle);
}

namespace {
class MetricCardFrame : public QFrame {
public:
    using QFrame::QFrame;
    std::function<void()> onResize;
protected:
    void resizeEvent(QResizeEvent *e) override {
        QFrame::resizeEvent(e);
        if (onResize)
            onResize();
    }
};
} // namespace

QWidget *MonitorPage::buildMetricCard(const QString &title, const QString &valueObjectName,
                                      const QString &graphObjectName, const QString &metricProperty,
                                      MetricWidgets *out)
{
    MetricCardFrame *card = new MetricCardFrame(this);
    card->setObjectName(QStringLiteral("monitorCard"));
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    card->setMinimumWidth(0);
    auto *v = new QVBoxLayout(card);
    v->setContentsMargins(6, 4, 6, 4);
    v->setSpacing(3);

    // Compact row: label on the left, value on the right. The label may elide;
    // the value wins the space and moves to its own line when needed.
    auto *topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(4);
    QLabel *titleLabel = makeElidedLabel(title, QStringLiteral("monitorCardTitle"), card);
    titleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    if (metricProperty == QStringLiteral("swap"))
        m_swapTitle = titleLabel;
    topRow->addWidget(titleLabel);

    QLabel *value = new QLabel(QStringLiteral("N/A"), card);
    value->setObjectName(valueObjectName);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    value->setMinimumWidth(0);
    topRow->addWidget(value);
    v->addLayout(topRow);

    QLabel *valueFull = new QLabel(QStringLiteral("N/A"), card);
    valueFull->setObjectName(valueObjectName);
    valueFull->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    valueFull->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    valueFull->setStyleSheet(QStringLiteral(
        "color: #E8E8E8; font-family: \"DejaVu Sans Mono\", \"Liberation Mono\", monospace; "
        "font-size: 8pt; font-weight: 600;"));
    valueFull->setVisible(false);
    v->addWidget(valueFull);

    QProgressBar *bar = new QProgressBar(card);
    bar->setObjectName(QStringLiteral("monitorBar"));
    bar->setRange(0, 1000);
    bar->setValue(0);
    bar->setTextVisible(false);
    bar->setFixedHeight(5);
    bar->setMinimumWidth(0);
    bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    v->addWidget(bar);

    HistoryGraph *graph = new HistoryGraph(card);
    graph->setObjectName(graphObjectName);
    graph->setProperty("metric", metricProperty);
    graph->setFixedHeight(30);
    v->addWidget(graph);

    card->onResize = [value, valueFull, card]() {
        const int avail = card->contentsRect().width();
        const bool fits = avail >= (value->sizeHint().width() + 16);
        value->setVisible(fits);
        valueFull->setVisible(!fits);
    };
    card->onResize();

    if (out) {
        out->value = value;
        out->valueFull = valueFull;
        out->bar = bar;
        out->graph = graph;
    }
    return card;
}

void MonitorPage::setMetricValue(MetricWidgets &mw, const QString &text)
{
    setElidedText(mw.value, text);
    if (mw.valueFull)
        setElidedText(mw.valueFull, text);
}

void MonitorPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (QWidget *w = window()) {
        if (!m_windowFilterInstalled) {
            w->installEventFilter(this);
            m_windowFilterInstalled = true;
        }
    }
    startSampling();
}

void MonitorPage::hideEvent(QHideEvent *event)
{
    stopSampling();
    QWidget::hideEvent(event);
}

bool MonitorPage::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == window()
        && (event->type() == QEvent::WindowStateChange || event->type() == QEvent::Show
            || event->type() == QEvent::Hide)) {
        if (isVisible() && window() && !window()->isMinimized())
            startSampling();
        else
            stopSampling();
    }
    return QWidget::eventFilter(watched, event);
}

void MonitorPage::startSampling()
{
    if (!m_timer || !isVisible())
        return;
    if (window() && window()->isMinimized())
        return;
    if (m_timer->isActive())
        return;
    m_timer->start();
    emit samplingChanged();
    onTimer(); // show fresh data at once, no one-second blank page
}

void MonitorPage::stopSampling()
{
    if (!m_timer || !m_timer->isActive())
        return;
    m_timer->stop();
    emit samplingChanged();
}

void MonitorPage::onTimer()
{
    if (!isVisible() || (window() && window()->isMinimized())) {
        stopSampling();
        return;
    }
    if (m_watcher->isRunning() || !m_backend)
        return;
    SystemMonitorBackend *backend = m_backend.get();
    m_watcher->setFuture(QtConcurrent::run([backend]() { return backend->sample(); }));
    pollLoadedModels();
}

void MonitorPage::onSampleReady()
{
    if (!isVisible() || m_watcher->isCanceled())
        return;
    const SystemSample sample = m_watcher->result();
    m_lastSample = sample;
    applySample(sample);
}

void MonitorPage::applySample(const SystemSample &s)
{
    const QString na = QStringLiteral("N/A");

    // ---- CPU ----
    if (s.cpu.valid && s.cpu.percent >= 0.0) {
        setMetricValue(m_cpuWidgets, formatPercent(s.cpu.percent));
        m_cpuWidgets.bar->setValue(qRound(s.cpu.percent * 10.0));
        m_cpuWidgets.graph->addValue(s.cpu.percent);
    } else {
        setMetricValue(m_cpuWidgets, na);
        m_cpuWidgets.bar->setValue(0);
        m_cpuWidgets.graph->addValue(-1.0);
    }

    // Per-core bars: one compact row per core, scroll inside the sidebar.
    const int shownCores = qMin(s.cpu.cores.size(), 16);
    if (m_coreGrid) {
        while (m_coreBars.size() < shownCores) {
            const int index = m_coreBars.size();
            auto *label = new QLabel(QStringLiteral("C%1").arg(index), this);
            label->setObjectName(QStringLiteral("monitorCoreLabel"));
            label->setFixedWidth(22);
            auto *bar = new QProgressBar(this);
            bar->setObjectName(QStringLiteral("coreBar"));
            bar->setRange(0, 1000);
            bar->setValue(0);
            bar->setTextVisible(false);
            bar->setFixedHeight(4);
            bar->setMinimumWidth(0);
            bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            auto *value = makeElidedLabel(QStringLiteral("N/A"), QStringLiteral("monitorCoreValue"), this);
            value->setMinimumWidth(0);
            m_coreGrid->addWidget(label, index, 0);
            m_coreGrid->addWidget(bar, index, 1);
            m_coreGrid->addWidget(value, index, 2);
            m_coreBars.append(bar);
            m_coreLabels.append(label);
            m_coreValues.append(value);
        }
        for (int i = 0; i < m_coreBars.size(); ++i) {
            const bool show = i < shownCores;
            m_coreBars.at(i)->setVisible(show);
            m_coreLabels.at(i)->setVisible(show);
            if (i < m_coreValues.size())
                m_coreValues.at(i)->setVisible(show);
            if (!show)
                continue;
            const double pct = s.cpu.cores.at(i);
            if (pct >= 0.0) {
                m_coreBars.at(i)->setValue(qRound(pct * 10.0));
                if (i < m_coreValues.size())
                    setElidedText(m_coreValues.at(i), formatPercent(pct));
            } else {
                m_coreBars.at(i)->setValue(0);
                if (i < m_coreValues.size())
                    setElidedText(m_coreValues.at(i), QStringLiteral("N/A"));
            }
            m_coreBars.at(i)->setToolTip(QStringLiteral("Core %1: %2").arg(i).arg(formatPercent(pct)));
        }
    }
    if (m_coresToggle) {
        const int cores = s.cpu.valid ? s.cpu.cores.size() : 0;
        const QString arrow = m_coresExpanded ? QStringLiteral("▾") : QStringLiteral("▸");
        m_coresToggle->setText(QStringLiteral("Per-core usage (%1 cores) %2").arg(cores).arg(arrow));
    }
    if (m_cpuDetails) {
        if (s.cpu.valid && !s.cpu.cores.isEmpty()) {
            setElidedText(m_cpuDetails,
                          QStringLiteral("Cores (%1%2)")
                              .arg(s.cpu.cores.size())
                              .arg(s.cpu.cores.size() > 16 ? QStringLiteral(", first 16 shown")
                                                           : QString()));
        } else {
            setElidedText(m_cpuDetails, QStringLiteral("Per-core usage: N/A"));
        }
    }

    // ---- RAM ----
    if (s.ram.valid && s.ram.totalBytes > 0) {
        setMetricValue(m_ramWidgets,
                      QStringLiteral("%1 / %2 (%3)")
                          .arg(formatGiB(s.ram.usedBytes), formatGiB(s.ram.totalBytes),
                               formatPercent(s.ram.percent)));
        m_ramWidgets.bar->setValue(qRound(s.ram.percent * 10.0));
        m_ramWidgets.graph->addValue(s.ram.percent);
    } else {
        setMetricValue(m_ramWidgets, na);
        m_ramWidgets.bar->setValue(0);
        m_ramWidgets.graph->addValue(-1.0);
    }

    // ---- VRAM ----
    qint64 vramUsed = 0;
    qint64 vramTotal = 0;
    bool vramUsedKnown = true;
    bool anyGpu = false;
    for (const GpuStats &g : s.gpus) {
        if (g.totalBytes <= 0)
            continue;
        anyGpu = true;
        vramTotal += g.totalBytes;
        if (g.usedKnown && g.usedBytes >= 0)
            vramUsed += g.usedBytes;
        else
            vramUsedKnown = false;
    }
    const bool noDgpu = !anyGpu && s.notes.contains(QStringLiteral("No supported discrete GPU found"));
    if (anyGpu && vramTotal > 0) {
        if (m_vramWidgets.value)
            m_vramWidgets.value->setVisible(true);
        if (m_vramWidgets.bar)
            m_vramWidgets.bar->setVisible(true);
        if (m_vramWidgets.graph)
            m_vramWidgets.graph->setVisible(true);
        if (m_gpuNamesLabel)
            m_gpuNamesLabel->setVisible(true);
        if (m_loadedLabel)
            m_loadedLabel->setVisible(true);
        if (vramUsedKnown) {
            const double pct = 100.0 * static_cast<double>(vramUsed) / static_cast<double>(vramTotal);
            setMetricValue(m_vramWidgets,
                          QStringLiteral("%1 / %2 (%3)")
                              .arg(formatGiB(vramUsed), formatGiB(vramTotal), formatPercent(pct)));
            m_vramWidgets.bar->setValue(qRound(pct * 10.0));
            m_vramWidgets.graph->addValue(pct);
        } else {
            setMetricValue(m_vramWidgets, QStringLiteral("N/A / %1 (N/A)").arg(formatGiB(vramTotal)));
            m_vramWidgets.bar->setValue(0);
            m_vramWidgets.graph->addValue(-1.0);
        }
        if (m_gpuNamesLabel)
            setElidedText(m_gpuNamesLabel, QStringLiteral("GPU: %1").arg(joinGpuNames(s.gpus)));
    } else {
        const QString vramText = noDgpu ? QStringLiteral("No dGPU") : QStringLiteral("N/A");
        const QString vramTip = noDgpu
            ? QStringLiteral("No dedicated GPU detected. Integrated graphics share system RAM, so models use RAM.")
            : QStringLiteral("GPU detection failed or timed out.");
        if (m_vramWidgets.value) {
            setMetricValue(m_vramWidgets, vramText);
            m_vramWidgets.value->setToolTip(vramTip);
        }
        if (m_vramWidgets.valueFull)
            m_vramWidgets.valueFull->setToolTip(vramTip);
        if (m_vramWidgets.bar) {
            m_vramWidgets.bar->setValue(0);
            m_vramWidgets.bar->setVisible(false);
        }
        if (m_vramWidgets.graph) {
            m_vramWidgets.graph->addValue(-1.0);
            m_vramWidgets.graph->setVisible(false);
        }
        if (m_gpuNamesLabel) {
            m_gpuNamesLabel->setVisible(false);
            setElidedText(m_gpuNamesLabel, QStringLiteral("GPU: N/A"));
        }
        if (m_loadedLabel) {
            m_loadedLabel->setVisible(false);
            setElidedText(m_loadedLabel, QStringLiteral("Loaded model VRAM: none reported"));
        }
    }

    // ---- Swap / page file ----
    if (m_swapTitle) {
        const QString label = s.swapLabel.isEmpty() ? QStringLiteral("Swap") : s.swapLabel;
        if (m_swapTitle->text() != label)
            m_swapTitle->setText(label);
    }
    if (s.swap.valid && s.swap.totalBytes >= 0) {
        setMetricValue(m_swapWidgets,
                      QStringLiteral("%1 / %2 (%3)")
                          .arg(formatGiB(s.swap.usedBytes), formatGiB(s.swap.totalBytes),
                               formatPercent(s.swap.percent)));
        m_swapWidgets.bar->setValue(qRound(s.swap.percent * 10.0));
        m_swapWidgets.graph->addValue(s.swap.percent);
    } else {
        setMetricValue(m_swapWidgets, na);
        m_swapWidgets.bar->setValue(0);
        m_swapWidgets.graph->addValue(-1.0);
    }
}

QString MonitorPage::joinGpuNames(const QVector<GpuStats> &gpus)
{
    QStringList names;
    for (const GpuStats &g : gpus) {
        if (!g.name.isEmpty())
            names << g.name;
    }
    if (names.isEmpty())
        return QStringLiteral("N/A");
    return names.join(QStringLiteral(", "));
}

void MonitorPage::pollLoadedModels()
{
    if (m_psReply || m_ollamaHost.isEmpty())
        return;
    QNetworkRequest req(QUrl(m_ollamaHost + QStringLiteral("/api/ps")));
    req.setTransferTimeout(2000);
    QNetworkReply *reply = m_nam->get(req);
    m_psReply = reply;
    QTimer::singleShot(2000, reply, [reply]() {
        if (reply && reply->isRunning())
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (m_psReply == reply)
            m_psReply = nullptr;
        if (reply->error() != QNetworkReply::NoError) {
            if (m_loadedLabel)
                setElidedText(m_loadedLabel, QStringLiteral("Loaded model VRAM: N/A"));
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        updateLoadedLabel(doc.object().value(QStringLiteral("models")).toArray());
    });
}

void MonitorPage::updateLoadedLabel(const QJsonArray &models)
{
    if (!m_loadedLabel)
        return;
    QStringList parts;
    for (const QJsonValue &v : models) {
        const QJsonObject o = v.toObject();
        const QString name = o.value(QStringLiteral("name")).toString();
        if (name.isEmpty())
            continue;
        const QJsonValue vram = o.value(QStringLiteral("size_vram"));
        if (vram.isDouble()) {
            const qint64 bytes = vram.toVariant().toLongLong();
            parts << QStringLiteral("%1 — %2 VRAM").arg(name, formatGiB(bytes));
        } else {
            parts << QStringLiteral("%1 — N/A VRAM").arg(name);
        }
    }
    if (parts.isEmpty())
        setElidedText(m_loadedLabel, QStringLiteral("Loaded model VRAM: none reported"));
    else
        setElidedText(m_loadedLabel, QStringLiteral("Loaded model VRAM: ") + parts.join(QStringLiteral("; ")));
}
