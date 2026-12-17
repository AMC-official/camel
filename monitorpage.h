#ifndef MONITORPAGE_H
#define MONITORPAGE_H

#include "systemmonitor.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QWidget>
#include <memory>

class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QVBoxLayout;
class QGridLayout;
class QNetworkAccessManager;
class QNetworkReply;

// A small 60-second sparkline drawn from a palette color set by style.qss.
class HistoryGraph : public QWidget {
    Q_OBJECT
public:
    explicit HistoryGraph(QWidget *parent = nullptr);
    void addValue(double percent);
    void clear();
    QSize sizeHint() const override { return QSize(150, 30); }
    QSize minimumSizeHint() const override { return QSize(40, 28); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QVector<double> m_values;
};

// Compact live system monitor meant for the narrow side panel. It never
// covers the chat: it is one page of the sidebar stack.
class MonitorPage : public QWidget {
    Q_OBJECT
    Q_PROPERTY(bool sampling READ isSampling NOTIFY samplingChanged)
public:
    explicit MonitorPage(const QString &ollamaHost, QWidget *parent = nullptr);
    ~MonitorPage() override;

    bool isSampling() const;
    SystemSample lastSample() const { return m_lastSample; }

signals:
    void samplingChanged();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onTimer();
    void onSampleReady();

private:
    struct MetricWidgets {
        QLabel *value = nullptr;
        QLabel *valueFull = nullptr;
        QProgressBar *bar = nullptr;
        HistoryGraph *graph = nullptr;
    };

    void buildUi();
    void setMetricValue(MetricWidgets &mw, const QString &text);
    QWidget *buildMetricCard(const QString &title, const QString &valueObjectName,
                             const QString &graphObjectName, const QString &metricProperty,
                             MetricWidgets *out);
    void startSampling();
    void stopSampling();
    void applySample(const SystemSample &sample);
    void pollLoadedModels();
    void updateLoadedLabel(const QJsonArray &models);
    static QString joinGpuNames(const QVector<GpuStats> &gpus);

    QString m_ollamaHost;
    std::unique_ptr<SystemMonitorBackend> m_backend;
    QTimer *m_timer = nullptr;
    QFutureWatcher<SystemSample> *m_watcher = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_psReply;
    SystemSample m_lastSample;

    QLabel *m_platformLabel = nullptr;
    QLabel *m_gpuNamesLabel = nullptr;
    QLabel *m_loadedLabel = nullptr;
    QLabel *m_swapTitle = nullptr;
    QLabel *m_cpuDetails = nullptr;
    MetricWidgets m_cpuWidgets;
    MetricWidgets m_ramWidgets;
    MetricWidgets m_vramWidgets;
    MetricWidgets m_swapWidgets;
    QGridLayout *m_coreGrid = nullptr;
    QVector<QProgressBar *> m_coreBars;
    QVector<QLabel *> m_coreLabels;
    QVector<QLabel *> m_coreValues;
    QPushButton *m_coresToggle = nullptr;
    QWidget *m_coreContainer = nullptr;
    bool m_coresExpanded = false;
    bool m_windowFilterInstalled = false;
};

#endif // MONITORPAGE_H
