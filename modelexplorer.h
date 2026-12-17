#ifndef MODELEXPLORER_H
#define MODELEXPLORER_H

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QNetworkAccessManager;
class QNetworkReply;
class QProgressBar;
class QPushButton;
class QTextEdit;
class QTabWidget;
class QTimer;

struct LocalModel {
    QString name;
    qint64 size = 0;
    QString digest;
};

struct RemoteTag {
    QString tag;      // tag suffix, e.g. "3b" or "8b-instruct-q4_K_M"
    QString sizeStr;  // size shown on the web page, e.g. "2.0GB"
    QString context;
    QString params;
    QString quant;
    qint64 exactSize = 0;   // config + all layers, from the registry manifest
    bool sizeRequested = false;
    bool sizeFailed = false;
};

struct RemoteModel {
    QString name;
    QString desc;
    QString pulls;
    qint64 pullsCount = 0;
    QStringList params;
    QStringList capabilities;
    int tagsCount = 0;
    QVector<RemoteTag> tags;
    bool tagsLoaded = false;
    bool tagsLoading = false;
    bool tagsFailed = false;
};

class ModelExplorer : public QDialog {
    Q_OBJECT
public:
    explicit ModelExplorer(const QString &ollamaHost, QWidget *parent = nullptr);

    // Maps a model name to its family name (lowercase). Empty if unknown.
    static QString modelFamily(const QString &modelName);
    static QString fitEstimateText(qint64 modelBytes, qint64 budgetBytes,
                                 bool hasDgpu = false, bool forLatest = false);
    static QString fitEstimate(qint64 modelBytes, qint64 budgetBytes,
                              bool hasDgpu = false, bool forLatest = false)
    { return fitEstimateText(modelBytes, budgetBytes, hasDgpu, forLatest); }
    static QString estimateFit(qint64 modelBytes, qint64 budgetBytes,
                              bool hasDgpu = false, bool forLatest = false)
    { return fitEstimateText(modelBytes, budgetBytes, hasDgpu, forLatest); }
    static QString fitState(qint64 modelBytes, qint64 budgetBytes);
    ~ModelExplorer() override;

    // Test/automation helpers (do not change normal behavior).
    QString remoteStatusText() const;
    int feedCardCount() const;
    bool feedShowsFallback() const { return m_usingFallback; }

signals:
    void modelsChanged();

private slots:
    void refreshLocal();
    void onLocalFilterChanged(const QString &text);
    void deleteSelectedLocal();
    void exploreSearch();
    void refreshFeed();
    void onFeedSelectionChanged();
    void onTagClicked();
    void downloadSelectedTag();
    void cancelDownload();
    void onPullProgress();

protected:
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void fetchLocalModels();
    void updateLocalList(const QString &filter);

    // Remote catalog / cache
    void loadCacheAndStart();
    bool loadCache();
    void saveCache();
    void loadFallback();
    void startMemorySample();
    void onMemorySampleReady();

    // Feed / search
    void fetchFeed(bool forceRefresh);
    void fetchFeedPage(bool newest, bool forSearch, const QString &query);
    void finishFeedStep();
    void handleFeedPage(bool newest, QNetworkReply *reply, bool forSearch, const QString &query);
    void setStatus(const QString &text);
    void rebuildFeed();
    void refreshFitsList(bool rebuildIfChanged);
    void updateModelCards(const QString &name);
    void updateTagList();
    void syncFeedCardWidths();
    void syncFeedCardSelection();
    QWidget *buildModelCard(const RemoteModel &m);
    QWidget *buildPlaceholderCard(const QString &text);
    QWidget *buildSectionHeader(const QString &title, const QString &subtitle);
    QString versionSummary(const RemoteModel &m) const;
    QString fitSummary(const RemoteModel &m, const QString &tag = QString()) const;
    void updateFitDetail();

    // Details / lazy tag and manifest loading
    void ensureTags(const QString &name, bool priority);
    void pumpTagQueue();
    void handleTagsReply(QNetworkReply *reply, const QString &name);
    void ensureSize(const QString &name, const QString &tag, bool priority = false);
    void pumpSizeQueue();
    void handleManifestReply(QNetworkReply *reply, const QString &name, const QString &tag);
    RemoteModel *findModel(const QString &name);
    const RemoteModel *findModel(const QString &name) const;
    RemoteTag *findTag(const QString &name, const QString &tag);
    QString tagSizeText(const RemoteTag &t) const;
    void selectModel(const QString &name);
    qint64 modelMinBytes(const RemoteModel &m) const;
    static qint64 modelBytesForTag(const RemoteModel &m, const QString &tag = QString());

    QString modelsDir() const;
    qint64 freeDiskBytes() const;
    qint64 freeRamBytes() const;
    void checkDiskAndConfirm(const QString &ref, qint64 size);
    void startPull(const QString &ref, qint64 sizeHint);

    QString m_host;
    QNetworkAccessManager *m_nam = nullptr;

    // Local tab
    QLineEdit *m_localFilter = nullptr;
    QListWidget *m_localList = nullptr;
    QLabel *m_localStatus = nullptr;
    QVector<LocalModel> m_localModels;

    // Remote tab
    QLineEdit *m_remoteSearch = nullptr;
    QPushButton *m_refreshFeedBtn = nullptr;
    QListWidget *m_feedList = nullptr;
    QListWidget *m_tagList = nullptr;
    QTextEdit *m_descView = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_progressLabel = nullptr;
    QLabel *m_remoteStatus = nullptr;
    QPushButton *m_cancelBtn = nullptr;

    // Catalog and feed state
    QVector<RemoteModel> m_catalog;
    QStringList m_popularNames;
    QStringList m_newNames;
    QStringList m_fitsNames;
    QStringList m_searchNames;
    QString m_searchQuery;
    QString m_selectedRemoteName;
    QString m_selectedTag;
    bool m_feedLoading = false;
    bool m_feedFromSearch = false;
    bool m_usingFallback = false;
    bool m_cacheShown = false;
    bool m_started = false;
    qint64 m_cacheSavedAt = 0;
    QVector<RemoteModel> m_pendingPopular;
    QVector<RemoteModel> m_pendingNew;
    bool m_pendingPopularOk = false;
    bool m_pendingNewOk = false;
    bool m_pendingPopularDone = false;
    bool m_pendingNewDone = false;
    QString m_pendingSearchQuery;
    QVector<RemoteModel> m_pendingSearch;
    bool m_searchInFlight = false;

    // Lazy queue state
    QStringList m_tagQueue;
    QSet<QString> m_tagInFlight;
    int m_tagActive = 0;
    struct SizeReq { QString name; QString tag; };
    QVector<SizeReq> m_sizeQueue;
    QSet<QString> m_sizeInFlight;
    int m_sizeActive = 0;

    // Card widgets and memory budget
    QHash<QString, QList<QLabel *>> m_cardVersionLabels;
    QHash<QString, QList<QLabel *>> m_cardFitLabels;
    qint64 m_memBudgetBytes = 0;
    bool m_hasDgpu = false;
    QLabel *m_fitDetailLabel = nullptr;
    QFutureWatcher<QPair<qint64, bool>> *m_memWatcher = nullptr;
    bool m_memSampleStarted = false;

    // Download
    QNetworkReply *m_pullReply = nullptr;
    bool m_cancelRequested = false;
    qint64 m_pullDone = 0;
    qint64 m_pullTotal = 0;
};

#endif // MODELEXPLORER_H
