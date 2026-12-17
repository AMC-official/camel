#include "modelexplorer.h"
#include "systemmonitor.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSvgRenderer>
#include <QHash>
#include <QSet>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QScreen>

// ---- Logo mapping (data-driven) ---------------------------------------

static QString userLogosDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + QStringLiteral("/camel/logos");
}

static QString resolveSvgPath(const QString &family)
{
    if (family.isEmpty())
        return QString();
    const QString userPath = userLogosDir() + QLatin1Char('/') + family + QStringLiteral(".svg");
    if (QFile::exists(userPath))
        return userPath;
    const QString resPath1 = QStringLiteral(":/assets/icons/models/%1.svg").arg(family);
    if (QFile::exists(resPath1))
        return resPath1;
    const QString resPath2 = QStringLiteral(":/icons/models/%1.svg").arg(family);
    if (QFile::exists(resPath2))
        return resPath2;
    const QString fsPath = QStringLiteral("assets/icons/models/%1.svg").arg(family);
    if (QFile::exists(fsPath))
        return fsPath;
    return QString();
}

static QHash<QString, QStringList> builtinLogoMapping()
{
    QHash<QString, QStringList> m;
    const QStringList families = {
        QStringLiteral("llama"), QStringLiteral("qwen"), QStringLiteral("gemma"),
        QStringLiteral("mistral"), QStringLiteral("mixtral"), QStringLiteral("deepseek"),
        QStringLiteral("phi"), QStringLiteral("granite"), QStringLiteral("smollm"),
        QStringLiteral("codellama"), QStringLiteral("starcoder"), QStringLiteral("llava"),
        QStringLiteral("nomic"), QStringLiteral("yi"), QStringLiteral("falcon"),
        QStringLiteral("command-r")
    };
    for (const QString &f : families)
        m.insert(f, QStringList() << f);
    return m;
}

static bool loadLogoMappingFile(const QString &path, QHash<QString, QStringList> &out)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = f.readAll();
    f.close();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject obj = doc.object();
    if (obj.isEmpty())
        return false;
    QHash<QString, QStringList> tmp;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (!it.value().isArray())
            return false;
        QStringList prefixes;
        for (const QJsonValue &v : it.value().toArray()) {
            if (!v.isString())
                return false;
            prefixes << v.toString();
        }
        tmp.insert(it.key(), prefixes);
    }
    out = tmp;
    return true;
}

static const QHash<QString, QStringList> &logoMapping()
{
    static QHash<QString, QStringList> mapping;
    static bool loaded = false;
    static QSet<QString> warned;
    if (loaded)
        return mapping;
    loaded = true;

    QHash<QString, QStringList> bundled;
    if ((loadLogoMappingFile(QStringLiteral(":/assets/icons/models/logos.json"), bundled) && !bundled.isEmpty())
        || (loadLogoMappingFile(QStringLiteral(":/icons/models/logos.json"), bundled) && !bundled.isEmpty())) {
        mapping = bundled;
    } else {
        // try filesystem fallback
        QHash<QString, QStringList> fs;
        if (loadLogoMappingFile(QStringLiteral("assets/icons/models/logos.json"), fs) && !fs.isEmpty())
            mapping = fs;
        else
            mapping = builtinLogoMapping();
    }

    // merge user override on top
    const QString userJson = userLogosDir() + QStringLiteral("/logos.json");
    QHash<QString, QStringList> userMap;
    if (QFile::exists(userJson)) {
        if (loadLogoMappingFile(userJson, userMap) && !userMap.isEmpty()) {
            for (auto it = userMap.begin(); it != userMap.end(); ++it)
                mapping.insert(it.key(), it.value());
        } else {
            qWarning() << "Camel: user logos.json is missing or invalid; using bundled mapping";
        }
    }

    // one-time warnings for missing mapped logo files
    for (auto it = mapping.begin(); it != mapping.end(); ++it) {
        const QString family = it.key();
        if (resolveSvgPath(family).isEmpty() && !warned.contains(family)) {
            warned.insert(family);
            qWarning() << "Camel: mapped logo file not found:" << family + QStringLiteral(".svg");
        }
    }
    return mapping;
}

static QPixmap renderModelLogo(const QString &family, const QString &fallbackText,
                        const QPalette &pal, int size);
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QSizePolicy>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTabWidget>
#include <QTextDocumentFragment>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>
#include <memory>

namespace {

const int kCacheVersion = 1;
const qint64 kCacheTtlSecs = 3600;

QString humanBytes(qint64 b)
{
    if (b <= 0) return QStringLiteral("—");
    const double kb = 1024.0;
    double v = b;
    const char *u = "B";
    if (v >= kb) { v /= kb; u = "KB"; }
    if (v >= kb) { v /= kb; u = "MB"; }
    if (v >= kb) { v /= kb; u = "GB"; }
    if (v >= kb) { v /= kb; u = "TB"; }
    return QString::number(v, 'f', 1) + QString::fromLatin1(u);
}

void armTimeout(QNetworkReply *reply, int ms)
{
    QTimer::singleShot(ms, reply, [reply]() {
        if (reply && reply->isRunning())
            reply->abort();
    });
}

QString cleanHtml(const QString &html)
{
    const QString text = QTextDocumentFragment::fromHtml(html).toPlainText();
    return text.simplified();
}

QString compactNumber(qint64 n)
{
    if (n >= 1000000000LL) return QString::number(n / 1000000000.0, 'f', 1) + QStringLiteral("B");
    if (n >= 1000000LL) return QString::number(n / 1000000.0, 'f', 1) + QStringLiteral("M");
    if (n >= 1000LL) return QString::number(n / 1000.0, 'f', 1) + QStringLiteral("K");
    return QString::number(n);
}

qint64 parseCompactCount(const QString &raw)
{
    QString s = raw.trimmed();
    s.remove(QLatin1Char(','));
    double mul = 1.0;
    if (s.endsWith(QLatin1Char('K'), Qt::CaseInsensitive)) { mul = 1e3; s.chop(1); }
    else if (s.endsWith(QLatin1Char('M'), Qt::CaseInsensitive)) { mul = 1e6; s.chop(1); }
    else if (s.endsWith(QLatin1Char('B'), Qt::CaseInsensitive)) { mul = 1e9; s.chop(1); }
    bool ok = false;
    const double v = s.toDouble(&ok);
    return ok ? static_cast<qint64>(v * mul) : 0;
}

qint64 sizeFromString(const QString &raw)
{
    static const QRegularExpression re(QStringLiteral("([0-9]+(?:\\.[0-9]+)?)\\s*(TB|GB|MB|KB)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(raw);
    if (!m.hasMatch())
        return 0;
    const double v = m.captured(1).toDouble();
    const QString u = m.captured(2).toUpper();
    double mul = 1e9;
    if (u == QStringLiteral("TB")) mul = 1e12;
    else if (u == QStringLiteral("GB")) mul = 1e9;
    else if (u == QStringLiteral("MB")) mul = 1e6;
    else if (u == QStringLiteral("KB")) mul = 1e3;
    return static_cast<qint64>(v * mul);
}

QString encodeLibraryPath(const QString &name)
{
    QStringList parts = name.split(QLatin1Char('/'));
    for (QString &p : parts)
        p = QString::fromLatin1(QUrl::toPercentEncoding(p));
    return parts.join(QLatin1Char('/'));
}

QString extractParam(const QString &tag)
{
    static const QRegularExpression re(QStringLiteral("(?i)([0-9]+(?:\\.[0-9]+)?[bm])\\b"));
    const auto m = re.match(tag);
    return m.hasMatch() ? m.captured(1).toUpper() : QString();
}

QString extractQuant(const QString &tag)
{
    static const QRegularExpression re(
        QStringLiteral("(?i)(q[0-9][0-9]*(?:_[a-z0-9]+)*|iq[0-9][0-9]*(?:_[a-z0-9]+)*|fp16|f16|bf16|f32)"));
    const auto m = re.match(tag);
    return m.hasMatch() ? m.captured(1).toUpper() : QString();
}

QVector<RemoteModel> parseLibraryHtml(const QString &body)
{
    QVector<RemoteModel> out;
    QSet<QString> seen;
    static const QRegularExpression hrefRe(QStringLiteral("href=\"/library/([^\"?#]+)\""));
    static const QRegularExpression descRe(
        QStringLiteral("<p[^>]*class=\"[^\"]*(?:line-clamp-2|max-w-lg)[^\"]*\"[^>]*>(.*?)</p>"),
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression badgeRe(
        QStringLiteral("<span[^>]*class=\"[^\"]*inline-flex[^\"]*\"[^>]*>([^<]+)</span>"));
    static const QRegularExpression paramRe(QStringLiteral("^[0-9]+(?:\\.[0-9]+)?[bBmM]$"));
    static const QRegularExpression pullsRe(
        QStringLiteral(">\\s*([0-9][0-9.,]*\\s*[KMB]?)\\s*</span>\\s*<span[^>]*>\\s*(?:&nbsp;|\\s)*Pulls"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression oldPullsRe(QStringLiteral("title=\"([0-9,]+) downloads\""));
    static const QRegularExpression tagsRe(
        QStringLiteral(">\\s*([0-9][0-9,]*)\\s*</span>\\s*<span[^>]*>\\s*(?:&nbsp;|\\s)*Tags"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression oldTagsRe(QStringLiteral("title=\"([0-9,]+) tags\""));
    QRegularExpressionMatchIterator it = hrefRe.globalMatch(body);
    QList<QRegularExpressionMatch> matches;
    while (it.hasNext())
        matches.append(it.next());
    const QSet<QString> capSet = {QStringLiteral("vision"), QStringLiteral("tools"),
                                  QStringLiteral("thinking"), QStringLiteral("embedding"),
                                  QStringLiteral("audio")};
    for (int i = 0; i < matches.size(); ++i) {
        const auto &m = matches.at(i);
        const QString name = m.captured(1).trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char(':')) || name.endsWith(QStringLiteral("/tags")))
            continue;
        if (seen.contains(name))
            continue;
        seen.insert(name);
        const int start = m.capturedStart(0);
        const int end = (i + 1 < matches.size()) ? matches.at(i + 1).capturedStart(0)
                                                 : qMin(body.size(), start + 12000);
        const QString seg = body.mid(start, qBound(0, end - start, 12000));

        RemoteModel rm;
        rm.name = name;
        const auto dm = descRe.match(seg);
        if (dm.hasMatch())
            rm.desc = cleanHtml(dm.captured(1));

        auto bit = badgeRe.globalMatch(seg);
        while (bit.hasNext()) {
            const QString b = cleanHtml(bit.next().captured(1));
            const QString low = b.toLower();
            if (capSet.contains(low)) {
                if (!rm.capabilities.contains(low))
                    rm.capabilities.append(low);
            } else if (paramRe.match(b).hasMatch()) {
                const QString p = low;
                if (!rm.params.contains(p))
                    rm.params.append(p);
            }
        }

        auto pm = pullsRe.match(seg);
        if (!pm.hasMatch())
            pm = oldPullsRe.match(seg);
        if (pm.hasMatch()) {
            const QString cap = pm.captured(1).trimmed();
            rm.pullsCount = parseCompactCount(cap);
            rm.pulls = cap.contains(QLatin1Char('.')) || cap.contains(QLatin1Char(',')) || cap.size() > 1
                           ? cap
                           : (rm.pullsCount > 0 ? compactNumber(rm.pullsCount) : cap);
            if (rm.pullsCount > 0 && rm.pulls.size() > 12)
                rm.pulls = compactNumber(rm.pullsCount);
        }
        auto tm = tagsRe.match(seg);
        if (!tm.hasMatch())
            tm = oldTagsRe.match(seg);
        if (tm.hasMatch()) {
            QString n = tm.captured(1);
            n.remove(QLatin1Char(','));
            rm.tagsCount = n.toInt();
        }
        // Some versions of the page put pulls count right before "Pulls".
        if (rm.pulls.isEmpty()) {
            static const QRegularExpression fallbackPulls(
                QStringLiteral(">([0-9][0-9.,]*[KMB]?)</span>\\s*<span[^>]*>[^<]*Pulls"),
                QRegularExpression::CaseInsensitiveOption);
            const auto fm = fallbackPulls.match(seg);
            if (fm.hasMatch()) {
                rm.pulls = fm.captured(1);
                rm.pullsCount = parseCompactCount(rm.pulls);
            }
        }
        out.append(rm);
    }
    return out;
}

QVector<RemoteTag> parseTagPage(const QString &body, const QString &name, QString *descOut)
{
    QVector<RemoteTag> tags;
    if (descOut) {
        static const QRegularExpression metaRe(QStringLiteral("<meta name=\"description\" content=\"([^\"]*)\""));
        const auto mm = metaRe.match(body);
        if (mm.hasMatch())
            *descOut = cleanHtml(mm.captured(1));
    }
    const QRegularExpression linkRe(
        QStringLiteral("href=\"/library/") + QRegularExpression::escape(name) + QStringLiteral(":([^\"]+)\""));
    static const QRegularExpression sizeRe(QStringLiteral("([0-9]+(?:\\.[0-9]+)?)\\s*(TB|GB|MB|KB)"));
    QSet<QString> seen;
    auto it = linkRe.globalMatch(body);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString tag = cleanHtml(m.captured(1));
        if (tag.isEmpty() || seen.contains(tag))
            continue;
        seen.insert(tag);
        RemoteTag rt;
        rt.tag = tag;
        rt.params = extractParam(tag);
        rt.quant = extractQuant(tag);
        const int start = m.capturedEnd(0);
        const int end = qMin(body.size(), start + 2500);
        const QString win = body.mid(start, end - start);
        const auto sm = sizeRe.match(win);
        if (sm.hasMatch()) {
            rt.sizeStr = sm.captured(1) + sm.captured(2);
            static const QRegularExpression ctxRe(QStringLiteral("([0-9]+(?:\\.[0-9]+)?[KM])\\b"));
            const auto cm = ctxRe.match(win.mid(sm.capturedEnd(0)));
            if (cm.hasMatch())
                rt.context = cm.captured(1);
        }
        tags.append(rt);
    }
    return tags;
}

QJsonObject tagToJson(const RemoteTag &t)
{
    QJsonObject o;
    o.insert(QStringLiteral("tag"), t.tag);
    o.insert(QStringLiteral("sizeStr"), t.sizeStr);
    o.insert(QStringLiteral("context"), t.context);
    o.insert(QStringLiteral("params"), t.params);
    o.insert(QStringLiteral("quant"), t.quant);
    o.insert(QStringLiteral("exactSize"), static_cast<double>(t.exactSize));
    return o;
}

RemoteTag tagFromJson(const QJsonObject &o)
{
    RemoteTag t;
    t.tag = o.value(QStringLiteral("tag")).toString();
    t.sizeStr = o.value(QStringLiteral("sizeStr")).toString();
    t.context = o.value(QStringLiteral("context")).toString();
    t.params = o.value(QStringLiteral("params")).toString();
    t.quant = o.value(QStringLiteral("quant")).toString();
    t.exactSize = static_cast<qint64>(o.value(QStringLiteral("exactSize")).toDouble());
    if (t.params.isEmpty())
        t.params = extractParam(t.tag);
    if (t.quant.isEmpty())
        t.quant = extractQuant(t.tag);
    return t;
}

QJsonObject modelToJson(const RemoteModel &m)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), m.name);
    o.insert(QStringLiteral("desc"), m.desc);
    o.insert(QStringLiteral("pulls"), m.pulls);
    o.insert(QStringLiteral("pullsCount"), static_cast<double>(m.pullsCount));
    o.insert(QStringLiteral("params"), QJsonArray::fromStringList(m.params));
    o.insert(QStringLiteral("capabilities"), QJsonArray::fromStringList(m.capabilities));
    o.insert(QStringLiteral("tagsCount"), m.tagsCount);
    o.insert(QStringLiteral("tagsLoaded"), m.tagsLoaded);
    QJsonArray tags;
    for (const RemoteTag &t : m.tags)
        tags.append(tagToJson(t));
    o.insert(QStringLiteral("tags"), tags);
    return o;
}

RemoteModel modelFromJson(const QJsonObject &o)
{
    RemoteModel m;
    m.name = o.value(QStringLiteral("name")).toString();
    m.desc = o.value(QStringLiteral("desc")).toString();
    m.pulls = o.value(QStringLiteral("pulls")).toString();
    m.pullsCount = static_cast<qint64>(o.value(QStringLiteral("pullsCount")).toDouble());
    for (const QJsonValue &v : o.value(QStringLiteral("params")).toArray())
        m.params.append(v.toString());
    for (const QJsonValue &v : o.value(QStringLiteral("capabilities")).toArray())
        m.capabilities.append(v.toString());
    m.tagsCount = o.value(QStringLiteral("tagsCount")).toInt();
    m.tagsLoaded = o.value(QStringLiteral("tagsLoaded")).toBool();
    for (const QJsonValue &v : o.value(QStringLiteral("tags")).toArray())
        m.tags.append(tagFromJson(v.toObject()));
    return m;
}

QString sectionTitleQss()
{
    return QStringLiteral("explorerSectionTitle");
}

} // namespace

ModelExplorer::ModelExplorer(const QString &ollamaHost, QWidget *parent)
    : QDialog(parent)
{
    m_host = ollamaHost;
    if (m_host.isEmpty()) m_host = QStringLiteral("http://localhost:11434");
    logoMapping(); // load mapping at startup
    m_nam = new QNetworkAccessManager(this);
    setObjectName(QStringLiteral("modelExplorer"));
    setWindowTitle(QStringLiteral("Model Explorer"));
    resize(980, 760);
    setModal(true);
    buildUi();
    refreshLocal();
}

ModelExplorer::~ModelExplorer() = default;

void ModelExplorer::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!m_started) {
        m_started = true;
        loadCacheAndStart();
    }
}

void ModelExplorer::buildUi()
{
    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    tabs->setObjectName(QStringLiteral("explorerTabs"));
    layout->addWidget(tabs, 1);

    // ---- Local tab (unchanged behavior) ----
    auto *localPage = new QWidget;
    localPage->setObjectName(QStringLiteral("explorerLocalPage"));
    auto *localLayout = new QVBoxLayout(localPage);
    m_localFilter = new QLineEdit(localPage);
    m_localFilter->setPlaceholderText(QStringLiteral("Filter local models..."));
    connect(m_localFilter, &QLineEdit::textChanged, this, &ModelExplorer::onLocalFilterChanged);
    localLayout->addWidget(m_localFilter);
    m_localList = new QListWidget(localPage);
    m_localList->setObjectName(QStringLiteral("explorerLocalList"));
    localLayout->addWidget(m_localList, 1);
    auto *localBtns = new QHBoxLayout;
    QPushButton *refreshBtn = new QPushButton(QStringLiteral("Refresh"), localPage);
    QPushButton *delBtn = new QPushButton(QStringLiteral("Delete"), localPage);
    localBtns->addWidget(refreshBtn);
    localBtns->addWidget(delBtn);
    localLayout->addLayout(localBtns);
    m_localStatus = new QLabel(localPage);
    m_localStatus->setObjectName(QStringLiteral("explorerMuted"));
    localLayout->addWidget(m_localStatus);
    connect(refreshBtn, &QPushButton::clicked, this, &ModelExplorer::refreshLocal);
    connect(delBtn, &QPushButton::clicked, this, &ModelExplorer::deleteSelectedLocal);
    tabs->addTab(localPage, QStringLiteral("Local"));

    // ---- Explore / Download tab ----
    auto *remotePage = new QWidget;
    remotePage->setObjectName(QStringLiteral("explorerRemotePage"));
    auto *remoteLayout = new QVBoxLayout(remotePage);

    auto *searchRow = new QHBoxLayout;
    m_remoteSearch = new QLineEdit(remotePage);
    m_remoteSearch->setObjectName(QStringLiteral("explorerSearch"));
    m_remoteSearch->setPlaceholderText(QStringLiteral("Search library (e.g. llama, qwen)..."));
    QPushButton *searchBtn = new QPushButton(QStringLiteral("Search"), remotePage);
    searchBtn->setObjectName(QStringLiteral("explorerSearchBtn"));
    m_refreshFeedBtn = new QPushButton(QStringLiteral("Refresh"), remotePage);
    m_refreshFeedBtn->setObjectName(QStringLiteral("explorerRefreshBtn"));
    m_refreshFeedBtn->setToolTip(QStringLiteral("Refresh the library feed and sizes"));
    searchRow->addWidget(m_remoteSearch, 1);
    searchRow->addWidget(searchBtn);
    searchRow->addWidget(m_refreshFeedBtn);
    remoteLayout->addLayout(searchRow);
    connect(searchBtn, &QPushButton::clicked, this, &ModelExplorer::exploreSearch);
    connect(m_remoteSearch, &QLineEdit::returnPressed, this, &ModelExplorer::exploreSearch);
    connect(m_refreshFeedBtn, &QPushButton::clicked, this, &ModelExplorer::refreshFeed);

    m_feedList = new QListWidget(remotePage);
    m_feedList->setObjectName(QStringLiteral("explorerFeed"));
    m_feedList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_feedList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_feedList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_feedList->setMinimumHeight(220);
    m_feedList->viewport()->installEventFilter(this);
    remoteLayout->addWidget(m_feedList, 1);
    connect(m_feedList, &QListWidget::itemSelectionChanged, this, &ModelExplorer::onFeedSelectionChanged);

    auto *detailTitle = new QLabel(QStringLiteral("VERSIONS"), remotePage);
    detailTitle->setObjectName(QStringLiteral("explorerSectionTitle"));
    remoteLayout->addWidget(detailTitle);

    m_tagList = new QListWidget(remotePage);
    m_tagList->setObjectName(QStringLiteral("explorerTags"));
    m_tagList->setMaximumHeight(138);
    m_tagList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tagList->setWordWrap(true);
    remoteLayout->addWidget(m_tagList);
    connect(m_tagList, &QListWidget::itemClicked, this, &ModelExplorer::onTagClicked);

    m_descView = new QTextEdit(remotePage);
    m_descView->setObjectName(QStringLiteral("explorerDescView"));
    m_descView->setReadOnly(true);
    m_descView->setMaximumHeight(72);
    remoteLayout->addWidget(m_descView);

    m_fitDetailLabel = new QLabel(remotePage);
    m_fitDetailLabel->setObjectName(QStringLiteral("explorerFit"));
    m_fitDetailLabel->setWordWrap(true);
    m_fitDetailLabel->setVisible(false);
    remoteLayout->addWidget(m_fitDetailLabel);

    auto *dlRow = new QHBoxLayout;
    QPushButton *dlBtn = new QPushButton(QStringLiteral("Download selected"), remotePage);
    dlBtn->setObjectName(QStringLiteral("explorerDownloadBtn"));
    m_cancelBtn = new QPushButton(QStringLiteral("Cancel"), remotePage);
    m_cancelBtn->setEnabled(false);
    dlRow->addWidget(dlBtn);
    dlRow->addWidget(m_cancelBtn);
    remoteLayout->addLayout(dlRow);
    connect(dlBtn, &QPushButton::clicked, this, &ModelExplorer::downloadSelectedTag);
    connect(m_cancelBtn, &QPushButton::clicked, this, &ModelExplorer::cancelDownload);

    m_progress = new QProgressBar(remotePage);
    m_progress->setObjectName(QStringLiteral("explorerProgress"));
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    remoteLayout->addWidget(m_progress);
    m_progressLabel = new QLabel(remotePage);
    m_progressLabel->setObjectName(QStringLiteral("explorerMuted"));
    remoteLayout->addWidget(m_progressLabel);
    m_remoteStatus = new QLabel(remotePage);
    m_remoteStatus->setObjectName(QStringLiteral("explorerMuted"));
    m_remoteStatus->setWordWrap(true);
    remoteLayout->addWidget(m_remoteStatus);
    tabs->addTab(remotePage, QStringLiteral("Explore / Download"));
    // Open on the home feed. Search and Local remain one click away.
    tabs->setCurrentIndex(1);
}

void ModelExplorer::refreshLocal()
{
    fetchLocalModels();
}

void ModelExplorer::fetchLocalModels()
{
    QNetworkRequest req = QNetworkRequest(QUrl(m_host + QStringLiteral("/api/tags")));
    req.setTransferTimeout(6000);
    QNetworkReply *reply = m_nam->get(req);
    armTimeout(reply, 6000);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        m_localModels.clear();
        if (reply->error() == QNetworkReply::NoError) {
            QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            QJsonArray arr = doc.object().value(QStringLiteral("models")).toArray();
            for (const QJsonValue &v : arr) {
                QJsonObject o = v.toObject();
                LocalModel lm;
                lm.name = o.value(QStringLiteral("name")).toString();
                lm.size = o.value(QStringLiteral("size")).toVariant().toLongLong();
                lm.digest = o.value(QStringLiteral("digest")).toString();
                m_localModels.append(lm);
            }
        }
        reply->deleteLater();
        updateLocalList(m_localFilter->text());
        m_localStatus->setText(QStringLiteral("%1 local models").arg(m_localModels.size()));
    });
}

void ModelExplorer::updateLocalList(const QString &filter)
{
    m_localList->clear();
    m_localList->setIconSize(QSize(24, 24));
    for (const LocalModel &lm : m_localModels) {
        if (!filter.isEmpty() && !lm.name.contains(filter, Qt::CaseInsensitive))
            continue;
        QListWidgetItem *it = new QListWidgetItem(lm.name + QStringLiteral("  ") + humanBytes(lm.size));
        it->setData(Qt::UserRole, lm.name);
        const QString family = ModelExplorer::modelFamily(lm.name);
        const QPixmap pm = renderModelLogo(family, lm.name, palette(), 24);
        it->setIcon(QIcon(pm));
        m_localList->addItem(it);
    }
}

void ModelExplorer::onLocalFilterChanged(const QString &text)
{
    updateLocalList(text);
}

void ModelExplorer::deleteSelectedLocal()
{
    QListWidgetItem *it = m_localList->currentItem();
    if (!it) return;
    const QString name = it->data(Qt::UserRole).toString();
    const auto reply = QMessageBox::question(this, QStringLiteral("Delete model"),
        QStringLiteral("Delete %1?").arg(name));
    if (reply != QMessageBox::Yes) return;
    QNetworkRequest req = QNetworkRequest(QUrl(m_host + QStringLiteral("/api/delete")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QJsonObject body; body.insert(QStringLiteral("name"), name); body.insert(QStringLiteral("model"), name);
    QNetworkReply *r = m_nam->sendCustomRequest(req, "DELETE", QJsonDocument(body).toJson());
    connect(r, &QNetworkReply::finished, this, [this, r, name]() {
        r->deleteLater();
        refreshLocal();
        emit modelsChanged();
        m_localStatus->setText(QStringLiteral("Deleted ") + name);
    });
}

// ---- Model family matching ----------------------------------------------

QString ModelExplorer::modelFamily(const QString &modelName)
{
    QString name = modelName.trimmed().toLower();
    const int slash = name.lastIndexOf(QLatin1Char('/'));
    if (slash >= 0)
        name = name.mid(slash + 1);
    const QHash<QString, QStringList> &mapping = logoMapping();
    QString bestFamily;
    int bestLen = 0;
    for (auto it = mapping.begin(); it != mapping.end(); ++it) {
        for (const QString &prefix : it.value()) {
            const QString p = prefix.trimmed().toLower();
            if (!p.isEmpty() && name.startsWith(p) && p.size() > bestLen) {
                bestLen = p.size();
                bestFamily = it.key();
            }
        }
    }
    return bestFamily;
}

QString ModelExplorer::modelsDir() const
{
    QString v = qgetenv("OLLAMA_MODELS");
    if (!v.isEmpty()) return v;
    return QDir::homePath() + QStringLiteral("/.ollama/models");
}

qint64 ModelExplorer::freeDiskBytes() const
{
    QStorageInfo si(modelsDir());
    if (!si.isValid()) {
        QStorageInfo si2(QDir::rootPath());
        return si2.bytesAvailable();
    }
    return si.bytesAvailable();
}

qint64 ModelExplorer::freeRamBytes() const
{
    QFile f(QStringLiteral("/proc/meminfo"));
    if (!f.open(QIODevice::ReadOnly)) return 0;
    QByteArray data = f.readAll();
    f.close();
    for (const QByteArray &line : data.split('\n')) {
        if (line.startsWith("MemAvailable:")) {
            QList<QByteArray> parts = line.split(' ');
            for (const QByteArray &p : parts) {
                bool ok; qint64 v = p.toLongLong(&ok);
                if (ok && v > 0) return v * 1024;
            }
        }
    }
    return 0;
}

// ---- Cache, fallback and feed ------------------------------------------

QString ModelExplorer::remoteStatusText() const
{
    return m_remoteStatus ? m_remoteStatus->text() : QString();
}

int ModelExplorer::feedCardCount() const
{
    if (!m_feedList)
        return 0;
    int n = 0;
    for (int i = 0; i < m_feedList->count(); ++i) {
        if (!m_feedList->item(i)->data(Qt::UserRole).toString().isEmpty())
            ++n;
    }
    return n;
}

RemoteModel *ModelExplorer::findModel(const QString &name)
{
    for (RemoteModel &m : m_catalog) {
        if (m.name == name)
            return &m;
    }
    return nullptr;
}

const RemoteModel *ModelExplorer::findModel(const QString &name) const
{
    for (const RemoteModel &m : m_catalog) {
        if (m.name == name)
            return &m;
    }
    return nullptr;
}

RemoteTag *ModelExplorer::findTag(const QString &name, const QString &tag)
{
    RemoteModel *m = findModel(name);
    if (!m)
        return nullptr;
    for (RemoteTag &t : m->tags) {
        if (t.tag == tag)
            return &t;
    }
    return nullptr;
}

void ModelExplorer::setStatus(const QString &text)
{
    if (m_remoteStatus)
        m_remoteStatus->setText(text);
}

void ModelExplorer::loadCacheAndStart()
{
    startMemorySample();
    if (loadCache()) {
        m_cacheShown = true;
        m_usingFallback = false;
        refreshFitsList(false);
        rebuildFeed();
        const qint64 age = qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - m_cacheSavedAt);
        if (age > kCacheTtlSecs) {
            setStatus(QStringLiteral("Showing cached feed — refreshing in the background..."));
            fetchFeed(false);
        } else {
            setStatus(QStringLiteral("Showing cached feed · updated %1 min ago").arg(age / 60));
        }
        return;
    }
    // No cache yet: show loading placeholders while the first fetch runs.
    // The bundled fallback list is only used if that fetch fails.
    fetchFeed(false);
}

bool ModelExplorer::loadCache()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (dir.isEmpty())
        return false;
    QFile f(dir + QStringLiteral("/explorer_cache.json"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (!doc.isObject())
        return false;
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt() != kCacheVersion)
        return false;
    m_cacheSavedAt = static_cast<qint64>(root.value(QStringLiteral("savedAt")).toDouble());
    const QStringList pop = [&]() {
        QStringList l;
        for (const QJsonValue &v : root.value(QStringLiteral("popular")).toArray()) l << v.toString();
        return l;
    }();
    const QStringList nw = [&]() {
        QStringList l;
        for (const QJsonValue &v : root.value(QStringLiteral("new")).toArray()) l << v.toString();
        return l;
    }();
    QVector<RemoteModel> models;
    for (const QJsonValue &v : root.value(QStringLiteral("models")).toArray())
        models.append(modelFromJson(v.toObject()));
    if ((pop.isEmpty() && nw.isEmpty()) || models.isEmpty())
        return false;
    m_catalog = models;
    m_popularNames.clear();
    for (const QString &n : pop) if (findModel(n)) m_popularNames << n;
    m_newNames.clear();
    for (const QString &n : nw) if (findModel(n)) m_newNames << n;
    if (m_popularNames.isEmpty() && m_newNames.isEmpty())
        return false;
    if (m_popularNames.isEmpty()) m_popularNames = m_newNames;
    if (m_newNames.isEmpty()) m_newNames = m_popularNames.mid(0, qMin(6, m_popularNames.size()));
    return true;
}

void ModelExplorer::saveCache()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    QSaveFile f(dir + QStringLiteral("/explorer_cache.json"));
    if (!f.open(QIODevice::WriteOnly))
        return;
    QJsonObject root;
    root.insert(QStringLiteral("version"), kCacheVersion);
    root.insert(QStringLiteral("savedAt"), static_cast<double>(QDateTime::currentSecsSinceEpoch()));
    root.insert(QStringLiteral("popular"), QJsonArray::fromStringList(m_popularNames));
    root.insert(QStringLiteral("new"), QJsonArray::fromStringList(m_newNames));
    QJsonArray models;
    for (const RemoteModel &m : m_catalog)
        models.append(modelToJson(m));
    root.insert(QStringLiteral("models"), models);
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    f.commit();
}

void ModelExplorer::loadFallback()
{
    m_catalog.clear();
    m_popularNames.clear();
    m_newNames.clear();
    m_fitsNames.clear();
    m_usingFallback = true;
    QFile f(QStringLiteral(":/fallback_models.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    const QJsonObject root = doc.object();
    for (const QJsonValue &v : root.value(QStringLiteral("models")).toArray()) {
        RemoteModel m = modelFromJson(v.toObject());
        m.tagsLoaded = true;
        m_catalog.append(m);
    }
    for (const QJsonValue &v : root.value(QStringLiteral("popular")).toArray())
        m_popularNames << v.toString();
    for (const QJsonValue &v : root.value(QStringLiteral("new")).toArray())
        m_newNames << v.toString();
    if (m_popularNames.isEmpty()) {
        for (const RemoteModel &m : m_catalog)
            m_popularNames << m.name;
    }
    if (m_newNames.isEmpty())
        m_newNames = m_popularNames.mid(0, qMin(4, m_popularNames.size()));
}

void ModelExplorer::startMemorySample()
{
    if (m_memSampleStarted)
        return;
    m_memSampleStarted = true;
    m_memWatcher = new QFutureWatcher<QPair<qint64, bool>>(this);
    connect(m_memWatcher, &QFutureWatcher<qint64>::finished, this, &ModelExplorer::onMemorySampleReady);
    m_memWatcher->setFuture(QtConcurrent::run([]() -> QPair<qint64, bool> {
        std::unique_ptr<SystemMonitorBackend> backend(createSystemMonitorBackend());
        if (!backend)
            return {0, false};
        const SystemSample s = backend->sample();
        qint64 available = s.ram.valid ? s.ram.availableBytes : 0;
        if (available <= 0 && s.ram.valid)
            available = s.ram.totalBytes;
        qint64 vram = 0;
        bool hasDgpu = false;
        for (const GpuStats &g : s.gpus) {
            if (g.totalBytes > 0) {
                hasDgpu = true;
                vram += g.totalBytes;
            }
        }
        qint64 budget = available;
        if (hasDgpu)
            budget += vram;
        return {budget, hasDgpu};
    }));
}

void ModelExplorer::onMemorySampleReady()
{
    if (!m_memWatcher)
        return;
    const auto result = m_memWatcher->result();
    m_memBudgetBytes = result.first;
    m_hasDgpu = result.second;
    refreshFitsList(true);
}

void ModelExplorer::fetchFeed(bool forceRefresh)
{
    if (m_feedLoading) {
        if (forceRefresh)
            setStatus(QStringLiteral("A refresh is already running..."));
        return;
    }
    Q_UNUSED(forceRefresh);
    m_searchQuery.clear();
    m_feedFromSearch = false;
    m_searchInFlight = false;
    m_feedLoading = true;
    m_pendingPopular.clear();
    m_pendingNew.clear();
    m_pendingPopularOk = false;
    m_pendingNewOk = false;
    m_pendingPopularDone = false;
    m_pendingNewDone = false;
    if (feedCardCount() == 0) {
        rebuildFeed(); // loading placeholders
        setStatus(QStringLiteral("Loading the library from ollama.com..."));
    } else {
        setStatus(QStringLiteral("Refreshing library in the background..."));
    }
    if (qEnvironmentVariableIsSet("CAMEL_EXPLORER_OFFLINE")) {
        // Test hook: simulate an offline machine without waiting for a timeout.
        QTimer::singleShot(0, this, [this]() {
            m_feedLoading = false;
            loadFallback();
            rebuildFeed();
            setStatus(QStringLiteral("Couldn't refresh — showing a small bundled list of popular models"));
        });
        return;
    }
    fetchFeedPage(false, false, QString());
    fetchFeedPage(true, false, QString());
}

void ModelExplorer::refreshFeed()
{
    if (m_remoteSearch)
        m_remoteSearch->clear();
    m_searchQuery.clear();
    m_feedFromSearch = false;
    fetchFeed(true);
}

void ModelExplorer::fetchFeedPage(bool newest, bool forSearch, const QString &query)
{
    QString url = QStringLiteral("https://ollama.com/library");
    if (forSearch)
        url = QStringLiteral("https://ollama.com/search?q=") + QString::fromLatin1(QUrl::toPercentEncoding(query));
    else if (newest)
        url += QStringLiteral("?sort=newest");
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) Camel/1.0"));
    req.setTransferTimeout(12000);
    QNetworkReply *reply = m_nam->get(req);
    armTimeout(reply, 12000);
    connect(reply, &QNetworkReply::finished, this, [this, reply, newest, forSearch, query]() {
        reply->deleteLater();
        handleFeedPage(newest, reply, forSearch, query);
    });
}

void ModelExplorer::handleFeedPage(bool newest, QNetworkReply *reply, bool forSearch, const QString &query)
{
    const bool ok = reply->error() == QNetworkReply::NoError;
    QVector<RemoteModel> parsed;
    if (ok)
        parsed = parseLibraryHtml(QString::fromUtf8(reply->readAll()));

    if (forSearch) {
        m_searchInFlight = false;
        m_feedLoading = false;
        if (!ok || parsed.isEmpty()) {
            // Stay useful offline: filter the feed/fallback models we already have.
            m_searchQuery = query;
            m_searchNames.clear();
            const QStringList source = !m_popularNames.isEmpty() ? m_popularNames : m_newNames;
            for (const QString &n : source) {
                if (query.isEmpty() || n.contains(query, Qt::CaseInsensitive))
                    m_searchNames << n;
            }
            rebuildFeed();
            setStatus(ok ? QStringLiteral("No models found — the site's format may have changed")
                         : QStringLiteral("Couldn't reach ollama.com — showing local matches"));
            return;
        }
        for (const RemoteModel &rm : parsed) {
            RemoteModel *existing = findModel(rm.name);
            if (existing) {
                existing->desc = rm.desc.isEmpty() ? existing->desc : rm.desc;
                existing->pulls = rm.pulls.isEmpty() ? existing->pulls : rm.pulls;
                existing->pullsCount = rm.pullsCount > 0 ? rm.pullsCount : existing->pullsCount;
                existing->params = rm.params;
                existing->capabilities = rm.capabilities;
                existing->tagsCount = rm.tagsCount;
            } else {
                m_catalog.append(rm);
            }
        }
        m_searchQuery = query;
        m_searchNames.clear();
        for (const RemoteModel &rm : parsed)
            m_searchNames << rm.name;
        m_feedFromSearch = true;
        rebuildFeed();
        setStatus(QStringLiteral("%1 results for “%2”").arg(m_searchNames.size()).arg(query));
        return;
    }

    if (newest) {
        m_pendingNew = parsed;
        m_pendingNewOk = ok && !parsed.isEmpty();
        m_pendingNewDone = true;
    } else {
        m_pendingPopular = parsed;
        m_pendingPopularOk = ok && !parsed.isEmpty();
        m_pendingPopularDone = true;
    }
    finishFeedStep();
}

void ModelExplorer::finishFeedStep()
{
    if (!m_pendingPopularDone || !m_pendingNewDone)
        return;
    m_feedLoading = false;
    if (!m_pendingPopularOk && !m_pendingNewOk) {
        if (m_cacheShown && !m_popularNames.isEmpty()) {
            setStatus(QStringLiteral("Couldn't refresh — showing the cached feed"));
            rebuildFeed();
        } else {
            loadFallback();
            rebuildFeed();
            setStatus(QStringLiteral("Couldn't refresh — showing a small bundled list of popular models"));
        }
        return;
    }
    const QVector<RemoteModel> popular = m_pendingPopularOk ? m_pendingPopular : m_pendingNew;
    const QVector<RemoteModel> newest = m_pendingNewOk ? m_pendingNew : m_pendingPopular;

    // Keep already-loaded tags and exact sizes when refreshing.
    QHash<QString, RemoteModel> old;
    for (const RemoteModel &m : m_catalog) {
        if (m.tagsLoaded || !m.tags.isEmpty())
            old.insert(m.name, m);
    }
    QVector<RemoteModel> merged;
    auto mergeAdd = [&](const RemoteModel &src) -> RemoteModel & {
        for (RemoteModel &m : merged) {
            if (m.name == src.name) {
                m.desc = src.desc;
                m.pulls = src.pulls;
                m.pullsCount = src.pullsCount;
                m.params = src.params;
                m.capabilities = src.capabilities;
                m.tagsCount = src.tagsCount;
                return m;
            }
        }
        RemoteModel m = src;
        if (old.contains(src.name)) {
            const RemoteModel &prev = old.value(src.name);
            m.tags = prev.tags;
            m.tagsLoaded = prev.tagsLoaded;
            m.tagsFailed = prev.tagsFailed;
        }
        merged.append(m);
        return merged.last();
    };
    QStringList popNames, newNames;
    for (const RemoteModel &m : popular) {
        mergeAdd(m);
        popNames << m.name;
    }
    for (const RemoteModel &m : newest) {
        mergeAdd(m);
        newNames << m.name;
    }
    m_catalog = merged;
    m_popularNames = popNames;
    m_newNames = newNames;
    m_searchQuery.clear();
    m_feedFromSearch = false;
    m_usingFallback = false;
    m_cacheShown = true;
    m_cacheSavedAt = QDateTime::currentSecsSinceEpoch();
    saveCache();
    refreshFitsList(false);
    rebuildFeed();
    setStatus(QStringLiteral("Feed updated · %1 new · %2 popular models")
                  .arg(m_newNames.size()).arg(m_popularNames.size()));
}

void ModelExplorer::exploreSearch()
{
    const QString query = m_remoteSearch ? m_remoteSearch->text().trimmed() : QString();
    if (query.isEmpty()) {
        m_searchQuery.clear();
        m_feedFromSearch = false;
        if (m_popularNames.isEmpty() && m_newNames.isEmpty())
            loadFallback();
        refreshFitsList(false);
        rebuildFeed();
        setStatus(m_usingFallback ? QStringLiteral("Showing bundled popular models")
                                  : QStringLiteral("Showing the library feed"));
        return;
    }
    if (m_searchInFlight)
        return;
    m_searchInFlight = true;
    m_searchQuery = query;
    m_feedFromSearch = true;
    m_searchNames.clear();
    m_feedLoading = true;
    m_selectedRemoteName.clear();
    rebuildFeed();
    setStatus(QStringLiteral("Searching ollama.com..."));
    fetchFeedPage(false, true, query);
}

// ---- Feed rendering -----------------------------------------------------

QString ModelExplorer::tagSizeText(const RemoteTag &t) const
{
    if (t.exactSize > 0)
        return formatGiB(t.exactSize);
    if (t.sizeRequested && !t.sizeFailed)
        return QStringLiteral("loading…");
    if (!t.sizeStr.isEmpty()) {
        const qint64 b = sizeFromString(t.sizeStr);
        if (b > 0)
            return QStringLiteral("≈ ") + formatGiB(b) + QStringLiteral(" (site)");
    }
    if (t.sizeFailed)
        return QStringLiteral("N/A");
    return QStringLiteral("loading…");
}

qint64 ModelExplorer::modelMinBytes(const RemoteModel &m) const
{
    return modelBytesForTag(m, QString());
}

qint64 ModelExplorer::modelBytesForTag(const RemoteModel &m, const QString &tag)
{
    if (!m.tagsLoaded || m.tags.isEmpty())
        return 0;
    auto tagBytes = [](const RemoteTag &t) {
        return t.exactSize > 0 ? t.exactSize : sizeFromString(t.sizeStr);
    };
    if (tag.isEmpty()) {
        for (const RemoteTag &t : m.tags) {
            if (t.tag.compare(QStringLiteral("latest"), Qt::CaseInsensitive) == 0)
                return tagBytes(t);
        }
        return tagBytes(m.tags.first());
    }
    for (const RemoteTag &t : m.tags) {
        if (t.tag == tag)
            return tagBytes(t);
    }
    return 0;
}

QString ModelExplorer::versionSummary(const RemoteModel &m) const
{
    if (!m.tagsLoaded) {
        if (m.tagsLoading)
            return QStringLiteral("Versions: loading…");
        if (m.tagsFailed)
            return QStringLiteral("Versions: N/A (tags page unavailable)");
        return QStringLiteral("Versions: loading…");
    }
    if (m.tags.isEmpty())
        return QStringLiteral("Versions: N/A");
    QStringList lines;
    const int shown = qMin(3, m.tags.size());
    for (int i = 0; i < shown; ++i) {
        const RemoteTag &t = m.tags.at(i);
        const QString params = t.params.isEmpty() ? QStringLiteral("params N/A") : t.params;
        const QString quant = t.quant.isEmpty() ? QStringLiteral("quant N/A") : t.quant;
        lines << QStringLiteral("%1  ·  %2  ·  %3  ·  download size %4")
                     .arg(t.tag, params, quant, tagSizeText(t));
    }
    if (m.tags.size() > shown)
        lines << QStringLiteral("+%1 more versions — select this model to see all").arg(m.tags.size() - shown);
    return lines.join(QLatin1Char('\n'));
}

QString ModelExplorer::fitState(qint64 modelBytes, qint64 budgetBytes)
{
    if (modelBytes <= 0 || budgetBytes <= 0)
        return QStringLiteral("tight");
    const double neededGiB = (static_cast<double>(modelBytes) * 1.2) / 1073741824.0;
    const double budgetGiB = static_cast<double>(budgetBytes) / 1073741824.0;
    if (neededGiB < 0.7 * budgetGiB)
        return QStringLiteral("should");
    if (neededGiB <= budgetGiB)
        return QStringLiteral("tight");
    return QStringLiteral("wont");
}

QString ModelExplorer::fitEstimateText(qint64 modelBytes, qint64 budgetBytes,
                                      bool hasDgpu, bool forLatest)
{
    if (modelBytes <= 0 || budgetBytes <= 0)
        return QString();
    const qint64 neededBytes = static_cast<qint64>(static_cast<double>(modelBytes) * 1.2);
    const QString state = fitState(modelBytes, budgetBytes) == QStringLiteral("should")
                              ? QStringLiteral("Should fit")
                          : fitState(modelBytes, budgetBytes) == QStringLiteral("tight")
                              ? QStringLiteral("Tight")
                              : QStringLiteral("Won't fit");
    const QString where = hasDgpu ? QStringLiteral("RAM + VRAM") : QStringLiteral("RAM");
    QString text = QStringLiteral("%1 — estimate: needs about %2, available %3 (%4).")
                       .arg(state, formatGiB(neededBytes), formatGiB(budgetBytes), where);
    if (forLatest)
        text += QStringLiteral(" For latest.");
    text += QStringLiteral(" This is an estimate, not a guarantee.");
    return text;
}

QString ModelExplorer::fitSummary(const RemoteModel &m, const QString &tag) const
{
    if (!m_fitsNames.contains(m.name) || m_memBudgetBytes <= 0)
        return QString();
    const qint64 bytes = modelBytesForTag(m, tag);
    if (bytes <= 0)
        return QString();
    return fitEstimateText(bytes, m_memBudgetBytes, m_hasDgpu, tag.isEmpty());
}

void ModelExplorer::updateFitDetail()
{
    if (!m_fitDetailLabel)
        return;
    RemoteModel *m = findModel(m_selectedRemoteName);
    if (!m) {
        m_fitDetailLabel->setVisible(false);
        return;
    }
    QString tag = m_selectedTag;
    if (tag.isEmpty() && m->tagsLoaded && !m->tags.isEmpty())
        tag = m->tags.first().tag;
    const qint64 bytes = modelBytesForTag(*m, tag);
    if (bytes <= 0 || m_memBudgetBytes <= 0) {
        m_fitDetailLabel->setText(QStringLiteral("Fit estimate: loading version size…"));
        m_fitDetailLabel->setVisible(true);
        return;
    }
    const QString text = fitEstimateText(bytes, m_memBudgetBytes, m_hasDgpu, false);
    m_fitDetailLabel->setText(text);
    m_fitDetailLabel->setProperty("fitState", fitState(bytes, m_memBudgetBytes));
    if (m_fitDetailLabel->style()) {
        m_fitDetailLabel->style()->unpolish(m_fitDetailLabel);
        m_fitDetailLabel->style()->polish(m_fitDetailLabel);
    }
    m_fitDetailLabel->setVisible(true);
}

QWidget *ModelExplorer::buildSectionHeader(const QString &title, const QString &subtitle)
{
    QWidget *w = new QWidget(m_feedList);
    w->setObjectName(QStringLiteral("explorerSection"));
    w->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(4, 8, 4, 3);
    v->setSpacing(1);
    auto *t = new QLabel(title, w);
    t->setObjectName(sectionTitleQss());
    v->addWidget(t);
    if (!subtitle.isEmpty()) {
        auto *s = new QLabel(subtitle, w);
        s->setObjectName(QStringLiteral("explorerMuted"));
        s->setWordWrap(true);
        v->addWidget(s);
    }
    return w;
}

QWidget *ModelExplorer::buildPlaceholderCard(const QString &text)
{
    QFrame *card = new QFrame(m_feedList);
    card->setObjectName(QStringLiteral("explorerPlaceholder"));
    card->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *v = new QVBoxLayout(card);
    v->setContentsMargins(10, 10, 10, 10);
    auto *lbl = new QLabel(text, card);
    lbl->setObjectName(QStringLiteral("explorerMuted"));
    v->addWidget(lbl);
    auto *bar = new QFrame(card);
    bar->setObjectName(QStringLiteral("explorerPlaceholderBar"));
    bar->setFixedHeight(8);
    v->addWidget(bar);
    return card;
}

static QPixmap renderModelLogo(const QString &family, const QString &fallbackText,
                        const QPalette &pal, int size)
{
    static QHash<QString, QPixmap> cache;
    const QString resolvedPath = family.isEmpty() ? QString() : resolveSvgPath(family);
    const QString key = family + QLatin1Char('|') + fallbackText + QLatin1Char('|')
                        + QString::number(size) + QLatin1Char('|')
                        + pal.color(QPalette::WindowText).name() + QLatin1Char('|')
                        + resolvedPath;
    if (cache.contains(key))
        return cache.value(key);

    const qreal dpr = QGuiApplication::primaryScreen()
                          ? QGuiApplication::primaryScreen()->devicePixelRatio()
                          : 1.0;
    const int px = qRound(size * dpr);
    QPixmap pm(px, px);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QPainter q(&pm);
    q.setRenderHint(QPainter::Antialiasing, true);
    q.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QString path = resolvedPath;
    QSvgRenderer renderer;
    bool loaded = false;
    if (!path.isEmpty()) {
        renderer.load(path);
        loaded = renderer.isValid();
    }
    if (loaded) {
        renderer.render(&q);
        q.setCompositionMode(QPainter::CompositionMode_SourceIn);
        q.fillRect(pm.rect(), pal.color(QPalette::WindowText));
    } else {
        static const QList<QPalette::ColorRole> roles = {
            QPalette::Highlight, QPalette::Link, QPalette::Mid,
                                QPalette::Dark, QPalette::Midlight
        };
        QList<QColor> colors;
        for (QPalette::ColorRole role : roles)
            colors.append(pal.color(role));
        if (colors.isEmpty())
            colors.append(pal.color(QPalette::Button));
        const QString key = family.isEmpty() ? fallbackText : family;
        const uint hash = qHash(key);
        const QColor bg = colors.at(hash % static_cast<uint>(colors.size()));
        q.setBrush(bg);
        q.setPen(Qt::NoPen);
        q.drawRoundedRect(pm.rect().adjusted(1, 1, -1, -1), px * 0.18, px * 0.18);
        const QString letter = fallbackText.isEmpty() ? QStringLiteral("?")
                                                     : fallbackText.left(1).toUpper();
        QColor fg = pal.color(QPalette::WindowText);
        if (bg.lightness() > 160)
            fg = Qt::black;
        q.setPen(fg);
        QFont f;
        f.setBold(true);
        f.setPixelSize(qMax(1, qRound(px * 0.42)));
        q.setFont(f);
        q.drawText(pm.rect(), Qt::AlignCenter, letter);
    }
    q.end();
    cache.insert(key, pm);
    return pm;
}

namespace {

class ModelLogo : public QWidget {
public:
    ModelLogo(const QString &family, const QString &fallbackText, QWidget *parent)
        : QWidget(parent)
        , m_family(family)
        , m_fallback(fallbackText)
    {
        setObjectName(QStringLiteral("modelLogo"));
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        setFixedWidth(40);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        int side = qMin(40, height());
        if (side < 8)
            side = qMax(1, height());
        if (side < 1 || width() < 1)
            return;

        const QPalette pal = palette();
        QPixmap pm = renderModelLogo(m_family, m_fallback, pal, side);
        if (qgetenv("CAMEL_DEBUG_LOGOS") == "1") {
            bool svgFound = false;
            if (!m_family.isEmpty()) {
                if (!resolveSvgPath(m_family).isEmpty())
                    svgFound = true;
            }
            qWarning() << "ModelLogo:" << m_fallback << "family=" << m_family
                       << "svg=" << svgFound << "pixmap=" << pm.size();
        }
        const int x = (width() - side) / 2;
        p.drawPixmap(x, 0, side, side, pm);
        return;
    }

private:
    QString m_family;
    QString m_fallback;
};

} // namespace


QWidget *ModelExplorer::buildModelCard(const RemoteModel &m)
{
    QFrame *card = new QFrame(m_feedList);
    card->setObjectName(QStringLiteral("explorerCard"));
    card->setAttribute(Qt::WA_TransparentForMouseEvents);
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    card->setProperty("selected", false);

    auto *row = new QHBoxLayout(card);
    row->setContentsMargins(11, 9, 11, 9);
    row->setSpacing(8);

    const QString family = ModelExplorer::modelFamily(m.name);
    ModelLogo *logo = new ModelLogo(family, m.name, card);
    row->addWidget(logo, 0);

    auto *textCol = new QWidget(card);
    textCol->setObjectName(QStringLiteral("explorerTextCol"));
    auto *v = new QVBoxLayout(textCol);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(5);
    row->addWidget(textCol, 1);

    auto *top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(8);
    auto *name = new QLabel(m.name, card);
    name->setObjectName(QStringLiteral("explorerName"));
    name->setTextInteractionFlags(Qt::NoTextInteraction);
    top->addWidget(name);
    top->addStretch(1);
    QString meta;
    if (!m.pulls.isEmpty())
        meta += QStringLiteral("%1 pulls").arg(m.pulls);
    if (m.tagsCount > 0)
        meta += QString(meta.isEmpty() ? QString() : QStringLiteral("  ·  ")) + QStringLiteral("%1 tags").arg(m.tagsCount);
    if (!meta.isEmpty()) {
        auto *metaLabel = new QLabel(meta, card);
        metaLabel->setObjectName(QStringLiteral("explorerMuted"));
        top->addWidget(metaLabel);
    }
    v->addLayout(top);

    auto *desc = new QLabel(m.desc.isEmpty() ? QStringLiteral("(no description)") : m.desc, card);
    desc->setObjectName(QStringLiteral("explorerDesc"));
    desc->setWordWrap(true);
    v->addWidget(desc);

    if (!m.capabilities.isEmpty()) {
        auto *capRow = new QHBoxLayout;
        capRow->setContentsMargins(0, 0, 0, 0);
        capRow->setSpacing(5);
        for (const QString &cap : m.capabilities) {
            auto *chip = new QLabel(cap, card);
            chip->setObjectName(QStringLiteral("explorerCap"));
            capRow->addWidget(chip);
        }
        capRow->addStretch(1);
        v->addLayout(capRow);
    }

    auto *versions = new QLabel(versionSummary(m), card);
    versions->setObjectName(QStringLiteral("explorerVersion"));
    versions->setWordWrap(true);
    versions->setTextInteractionFlags(Qt::NoTextInteraction);
    v->addWidget(versions);
    m_cardVersionLabels[m.name].append(versions);

    const QString fitText = fitSummary(m);
    if (!fitText.isEmpty()) {
        auto *fit = new QLabel(fitText, card);
        fit->setObjectName(QStringLiteral("explorerFit"));
        fit->setProperty("fitState", fitState(modelBytesForTag(m, QString()), m_memBudgetBytes));
        fit->setWordWrap(true);
        v->addWidget(fit);
        m_cardFitLabels[m.name].append(fit);
    }
    return card;
}

void ModelExplorer::updateModelCards(const QString &name)
{
    if (!m_feedList)
        return;
    const RemoteModel *m = findModel(name);
    if (!m)
        return;

    // Update version labels in place.
    auto it = m_cardVersionLabels.find(name);
    if (it != m_cardVersionLabels.end()) {
        for (QLabel *lbl : it.value()) {
            if (lbl)
                lbl->setText(versionSummary(*m));
        }
    }
    const QString fitText = fitSummary(*m);
    auto fitIt = m_cardFitLabels.find(name);
    if (fitIt != m_cardFitLabels.end()) {
        for (QLabel *lbl : fitIt.value()) {
            if (lbl && !fitText.isEmpty()) {
                lbl->setText(fitText);
                lbl->setProperty("fitState", fitState(modelBytesForTag(*m, QString()), m_memBudgetBytes));
                if (lbl->style()) {
                    lbl->style()->unpolish(lbl);
                    lbl->style()->polish(lbl);
                }
            }
        }
    }
    // Update list item size hints for cards showing this model.
    const int vw = m_feedList->viewport()->width();
    for (int i = 0; i < m_feedList->count(); ++i) {
        QListWidgetItem *item = m_feedList->item(i);
        if (!item || item->data(Qt::UserRole).toString() != name)
            continue;
        if (QWidget *w = m_feedList->itemWidget(item)) {
            if (vw > 0)
                w->setFixedWidth(vw);
            int h = (vw > 0) ? w->heightForWidth(vw) : w->sizeHint().height();
            if (h < 0) h = w->sizeHint().height();
            item->setSizeHint(QSize(vw > 0 ? vw : 0, h));
        }
    }
    syncFeedCardWidths();
}

void ModelExplorer::rebuildFeed()
{
    if (!m_feedList)
        return;
    const int scroll = m_feedList->verticalScrollBar() ? m_feedList->verticalScrollBar()->value() : 0;
    m_feedList->blockSignals(true);
    m_feedList->clear();
    m_cardVersionLabels.clear();
    m_cardFitLabels.clear();

    auto addHeader = [&](const QString &title, const QString &subtitle) {
        QListWidgetItem *it = new QListWidgetItem(m_feedList);
        it->setFlags(Qt::NoItemFlags);
        QWidget *w = buildSectionHeader(title, subtitle);
        it->setSizeHint(QSize(0, w->sizeHint().height()));
        m_feedList->addItem(it);
        m_feedList->setItemWidget(it, w);
    };
    auto addPlaceholder = [&](const QString &text) {
        QListWidgetItem *it = new QListWidgetItem(m_feedList);
        it->setFlags(Qt::NoItemFlags);
        QWidget *w = buildPlaceholderCard(text);
        it->setSizeHint(QSize(0, w->sizeHint().height()));
        m_feedList->addItem(it);
        m_feedList->setItemWidget(it, w);
    };
    auto addModelCard = [&](const QString &name) {
        const RemoteModel *m = findModel(name);
        if (!m)
            return;
        QListWidgetItem *it = new QListWidgetItem(m_feedList);
        it->setData(Qt::UserRole, name);
        QWidget *w = buildModelCard(*m);
        const int vw = m_feedList->viewport()->width();
        if (vw > 0) {
            w->setFixedWidth(vw);
            int h = w->heightForWidth(vw);
            if (h < 0) h = w->sizeHint().height();
            it->setSizeHint(QSize(vw, h));
        } else {
            it->setSizeHint(QSize(0, w->sizeHint().height()));
        }
        m_feedList->addItem(it);
        m_feedList->setItemWidget(it, w);
        if (!m->tagsLoaded && !m->tagsLoading)
            ensureTags(name, name == m_selectedRemoteName);
    };

    if (m_feedLoading && m_popularNames.isEmpty() && m_newNames.isEmpty() && m_searchQuery.isEmpty()) {
        addHeader(QStringLiteral("LIBRARY"), QStringLiteral("Loading the model feed from ollama.com..."));
        addPlaceholder(QStringLiteral("Loading New models…"));
        addPlaceholder(QStringLiteral("Loading Popular models…"));
        addPlaceholder(QStringLiteral("Loading models that fit your machine…"));
    } else if (m_searchInFlight && m_searchQuery.isEmpty()) {
        addHeader(QStringLiteral("SEARCH"), QStringLiteral("Searching ollama.com..."));
        addPlaceholder(QStringLiteral("Searching…"));
    } else if (m_searchInFlight) {
        addHeader(QStringLiteral("SEARCH"), QStringLiteral("Searching ollama.com for “%1”...").arg(m_searchQuery));
        addPlaceholder(QStringLiteral("Searching…"));
    } else if (m_feedFromSearch || !m_searchQuery.isEmpty()) {
        addHeader(QStringLiteral("SEARCH RESULTS"),
                  QStringLiteral("%1 models for “%2”").arg(m_searchNames.size()).arg(m_searchQuery));
        if (m_searchNames.isEmpty())
            addPlaceholder(QStringLiteral("No models found. Try another search, or clear the search to return to the feed."));
        for (const QString &n : m_searchNames)
            addModelCard(n);
    } else {
        if (!m_newNames.isEmpty()) {
            addHeader(QStringLiteral("NEW"), QStringLiteral("Recently added to the Ollama library"));
            for (const QString &n : m_newNames.mid(0, qMin(6, m_newNames.size())))
                addModelCard(n);
        }
        if (!m_popularNames.isEmpty()) {
            addHeader(QStringLiteral("POPULAR"), QStringLiteral("Most downloaded in the Ollama library"));
            for (const QString &n : m_popularNames.mid(0, qMin(8, m_popularNames.size())))
                addModelCard(n);
        }
        if (m_memBudgetBytes > 0 && !m_fitsNames.isEmpty()) {
            const QString sub = QStringLiteral("Estimate only: small enough for about %1 of RAM + VRAM (download × 1.2).")
                                    .arg(formatGiB(m_memBudgetBytes));
            addHeader(QStringLiteral("FITS YOUR MACHINE"), sub);
            for (const QString &n : m_fitsNames.mid(0, qMin(6, m_fitsNames.size())))
                addModelCard(n);
        }
        if (feedCardCount() == 0)
            addPlaceholder(QStringLiteral("No models to show. Press Refresh to try again."));
    }

    // Preserve or pick a selection; firing itemSelectionChanged once updates
    // the details pane without starting a rebuild loop.
    int selectRow = -1;
    for (int i = 0; i < m_feedList->count(); ++i) {
        const QString name = m_feedList->item(i)->data(Qt::UserRole).toString();
        if (name.isEmpty())
            continue;
        if (selectRow < 0)
            selectRow = i;
        if (name == m_selectedRemoteName) {
            selectRow = i;
            break;
        }
    }
    if (selectRow >= 0)
        m_feedList->setCurrentRow(selectRow);
    syncFeedCardWidths();
    m_feedList->blockSignals(false);
    if (m_feedList->verticalScrollBar())
        m_feedList->verticalScrollBar()->setValue(scroll);
    if (selectRow >= 0)
        onFeedSelectionChanged();
    else {
        m_selectedRemoteName.clear();
        m_selectedTag.clear();
        if (m_tagList)
            m_tagList->clear();
        if (m_descView)
            m_descView->clear();
    }
}

void ModelExplorer::refreshFitsList(bool rebuildIfChanged)
{
    QStringList fits;
    if (m_memBudgetBytes > 0) {
        const double budgetGiB = bytesToGiB(m_memBudgetBytes);
        QSet<QString> seen;
        QStringList order = m_popularNames;
        order += m_newNames;
        for (const QString &n : order) {
            if (seen.contains(n))
                continue;
            seen.insert(n);
            const RemoteModel *m = findModel(n);
            if (!m)
                continue;
            const qint64 b = modelBytesForTag(*m, QString());
            if (b <= 0)
                continue;
            const double estGiB = (static_cast<double>(b) * 1.2) / 1073741824.0;
            if (estGiB <= budgetGiB)
                fits << n;
        }
    }
    if (fits != m_fitsNames) {
        m_fitsNames = fits;
        if (rebuildIfChanged && !m_feedFromSearch && m_searchQuery.isEmpty() && !m_searchInFlight)
            rebuildFeed();
    }
}

void ModelExplorer::onFeedSelectionChanged()
{
    if (!m_feedList)
        return;
    QListWidgetItem *it = m_feedList->currentItem();
    QString name = it ? it->data(Qt::UserRole).toString() : QString();
    if (name.isEmpty())
        return;
    m_selectedRemoteName = name;
    m_selectedTag.clear();
    RemoteModel *m = findModel(name);
    if (!m) {
        if (m_descView) m_descView->clear();
        if (m_tagList) m_tagList->clear();
        return;
    }
    if (m_descView)
        m_descView->setPlainText(m->desc.isEmpty() ? name : m->desc);
    updateTagList();
    updateFitDetail();
    if (!m->tagsLoaded && !m->tagsLoading)
        ensureTags(name, true);
    syncFeedCardSelection();
}

void ModelExplorer::syncFeedCardWidths()
{
    if (!m_feedList)
        return;
    const int vw = m_feedList->viewport()->width();
    if (vw <= 0)
        return;
    for (int i = 0; i < m_feedList->count(); ++i) {
        QListWidgetItem *item = m_feedList->item(i);
        if (!item)
            continue;
        QWidget *w = m_feedList->itemWidget(item);
        if (!w)
            continue;
        w->setFixedWidth(vw);
        int h = w->heightForWidth(vw);
        if (h < 0)
            h = w->sizeHint().height();
        item->setSizeHint(QSize(vw, h));
    }
}

void ModelExplorer::syncFeedCardSelection()
{
    if (!m_feedList)
        return;
    for (int i = 0; i < m_feedList->count(); ++i) {
        QListWidgetItem *item = m_feedList->item(i);
        if (!item)
            continue;
        QWidget *w = m_feedList->itemWidget(item);
        if (!w || w->objectName() != QStringLiteral("explorerCard"))
            continue;
        const QString name = item->data(Qt::UserRole).toString();
        const bool selected = !m_selectedRemoteName.isEmpty() && name == m_selectedRemoteName;
        if (w->property("selected").toBool() != selected) {
            w->setProperty("selected", selected);
            if (style()) {
                style()->unpolish(w);
                style()->polish(w);
            }
            w->update();
        }
    }
}

bool ModelExplorer::eventFilter(QObject *watched, QEvent *event)
{
    if (m_feedList && watched == m_feedList->viewport() && event->type() == QEvent::Resize) {
        QTimer::singleShot(0, this, [this]() { syncFeedCardWidths(); });
    }
    return QDialog::eventFilter(watched, event);
}

void ModelExplorer::updateTagList()
{
    if (!m_tagList)
        return;
    const QString keepTag = m_selectedTag;
    m_tagList->blockSignals(true);
    m_tagList->clear();
    RemoteModel *m = findModel(m_selectedRemoteName);
    if (!m) {
        m_tagList->blockSignals(false);
        return;
    }
    if (!m->tagsLoaded) {
        auto *ph = new QListWidgetItem(m->tagsFailed ? QStringLiteral("Versions: N/A (tags page unavailable)")
                                                     : QStringLiteral("Loading versions…"));
        ph->setFlags(Qt::NoItemFlags);
        m_tagList->addItem(ph);
        m_tagList->blockSignals(false);
        return;
    }
    if (m->tags.isEmpty()) {
        auto *ph = new QListWidgetItem(QStringLiteral("No versions found (the site's format may have changed)"));
        ph->setFlags(Qt::NoItemFlags);
        m_tagList->addItem(ph);
        m_tagList->blockSignals(false);
        return;
    }
    int keepRow = -1;
    for (int i = 0; i < m->tags.size(); ++i) {
        const RemoteTag &t = m->tags.at(i);
        const QString params = t.params.isEmpty() ? QStringLiteral("params N/A") : t.params;
        const QString quant = t.quant.isEmpty() ? QStringLiteral("quant N/A") : t.quant;
        const QString text = QStringLiteral("%1  ·  %2  ·  %3  ·  download size %4")
                                 .arg(t.tag, params, quant, tagSizeText(t));
        QListWidgetItem *item = new QListWidgetItem(text, m_tagList);
        item->setData(Qt::UserRole, t.tag);
        item->setToolTip(QStringLiteral("%1:%2 — download size only, not RAM needed").arg(m->name, t.tag));
        if (t.tag == keepTag)
            keepRow = i;
    }
    if (keepRow >= 0)
        m_tagList->setCurrentRow(keepRow);
    m_tagList->blockSignals(false);
    if (keepRow >= 0)
        ensureSize(m_selectedRemoteName, m->tags.at(keepRow).tag, true);
    updateFitDetail();
}

void ModelExplorer::onTagClicked()
{
    if (!m_tagList)
        return;
    QListWidgetItem *it = m_tagList->currentItem();
    if (!it)
        return;
    const QString tag = it->data(Qt::UserRole).toString();
    if (tag.isEmpty() || m_selectedRemoteName.isEmpty())
        return;
    m_selectedTag = tag;
    ensureSize(m_selectedRemoteName, tag, true);
    updateFitDetail();
}

// ---- Lazy tags and manifest sizes --------------------------------------

void ModelExplorer::ensureTags(const QString &name, bool priority)
{
    RemoteModel *m = findModel(name);
    if (!m || m->tagsLoaded || m->tagsLoading)
        return;
    if (m_tagQueue.contains(name) || m_tagInFlight.contains(name))
        return;
    if (priority)
        m_tagQueue.push_front(name);
    else
        m_tagQueue.append(name);
    pumpTagQueue();
}

void ModelExplorer::pumpTagQueue()
{
    while (m_tagActive < 3 && !m_tagQueue.isEmpty()) {
        const QString name = m_tagQueue.takeFirst();
        if (m_tagInFlight.contains(name))
            continue;
        RemoteModel *m = findModel(name);
        if (!m || m->tagsLoaded || m->tagsLoading)
            continue;
        m->tagsLoading = true;
        m_tagInFlight.insert(name);
        ++m_tagActive;
        const QString url = QStringLiteral("https://ollama.com/library/") + encodeLibraryPath(name)
                            + QStringLiteral("/tags");
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) Camel/1.0"));
        req.setTransferTimeout(10000);
        QNetworkReply *reply = m_nam->get(req);
        armTimeout(reply, 10000);
        connect(reply, &QNetworkReply::finished, this, [this, reply, name]() {
            reply->deleteLater();
            handleTagsReply(reply, name);
        });
        updateModelCards(name);
    }
}

void ModelExplorer::handleTagsReply(QNetworkReply *reply, const QString &name)
{
    --m_tagActive;
    m_tagInFlight.remove(name);
    RemoteModel *m = findModel(name);
    if (!m) {
        pumpTagQueue();
        return;
    }
    m->tagsLoading = false;
    if (reply->error() != QNetworkReply::NoError) {
        m->tagsFailed = true;
        m->tagsLoaded = false;
    } else {
        QString desc;
        const QVector<RemoteTag> tags = parseTagPage(QString::fromUtf8(reply->readAll()), name, &desc);
        if (!desc.isEmpty() && m->desc.isEmpty())
            m->desc = desc;
        if (tags.isEmpty()) {
            m->tagsFailed = true;
            m->tagsLoaded = false;
        } else {
            m->tags = tags;
            m->tagsLoaded = true;
            m->tagsFailed = false;
        }
    }
    if (m->tagsLoaded) {
        for (int i = 0; i < qMin(3, m->tags.size()); ++i)
            ensureSize(name, m->tags.at(i).tag, false);
        if (name == m_selectedRemoteName) {
            for (int i = 0; i < qMin(8, m->tags.size()); ++i)
                ensureSize(name, m->tags.at(i).tag, true);
        }
    }
    saveCache();
    updateModelCards(name);
    if (name == m_selectedRemoteName) {
        updateTagList();
        updateFitDetail();
    }
    refreshFitsList(true);
    pumpTagQueue();
}

void ModelExplorer::ensureSize(const QString &name, const QString &tag, bool priority)
{
    RemoteTag *t = findTag(name, tag);
    if (!t || t->exactSize > 0 || t->sizeRequested)
        return;
    t->sizeRequested = true;
    t->sizeFailed = false;
    SizeReq req;
    req.name = name;
    req.tag = tag;
    if (priority)
        m_sizeQueue.push_front(req);
    else
        m_sizeQueue.append(req);
    if (name == m_selectedRemoteName)
        updateTagList();
    updateModelCards(name);
    pumpSizeQueue();
}

void ModelExplorer::pumpSizeQueue()
{
    while (m_sizeActive < 4 && !m_sizeQueue.isEmpty()) {
        const SizeReq sr = m_sizeQueue.takeFirst();
        const QString key = sr.name + QLatin1Char('\x1f') + sr.tag;
        if (m_sizeInFlight.contains(key))
            continue;
        RemoteTag *t = findTag(sr.name, sr.tag);
        if (!t || t->exactSize > 0)
            continue;
        m_sizeInFlight.insert(key);
        ++m_sizeActive;
        QString repo = sr.name;
        if (!repo.contains(QLatin1Char('/')))
            repo = QStringLiteral("library/") + repo;
        const QString url = QStringLiteral("https://registry.ollama.ai/v2/") + repo
                            + QStringLiteral("/manifests/")
                            + QString::fromLatin1(QUrl::toPercentEncoding(sr.tag));
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("Accept", "application/vnd.docker.distribution.manifest.v2+json");
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Camel/1.0"));
        req.setTransferTimeout(8000);
        QNetworkReply *reply = m_nam->get(req);
        armTimeout(reply, 8000);
        connect(reply, &QNetworkReply::finished, this, [this, reply, sr, key]() {
            reply->deleteLater();
            (void)key;
            handleManifestReply(reply, sr.name, sr.tag);
        });
    }
}

void ModelExplorer::handleManifestReply(QNetworkReply *reply, const QString &name, const QString &tag)
{
    --m_sizeActive;
    m_sizeInFlight.remove(name + QLatin1Char('\x1f') + tag);
    RemoteTag *t = findTag(name, tag);
    if (!t) {
        pumpSizeQueue();
        return;
    }
    qint64 total = 0;
    if (reply->error() == QNetworkReply::NoError) {
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject o = doc.object();
        total += static_cast<qint64>(o.value(QStringLiteral("config")).toObject()
                                         .value(QStringLiteral("size")).toVariant().toLongLong());
        for (const QJsonValue &v : o.value(QStringLiteral("layers")).toArray())
            total += static_cast<qint64>(v.toObject().value(QStringLiteral("size")).toVariant().toLongLong());
    }
    if (total > 0) {
        t->exactSize = total;
        t->sizeFailed = false;
    } else {
        t->sizeFailed = true;
    }
    saveCache();
    updateModelCards(name);
    if (name == m_selectedRemoteName) {
        updateTagList();
        updateFitDetail();
    }
    refreshFitsList(true);
    pumpSizeQueue();
}

void ModelExplorer::selectModel(const QString &name)
{
    m_selectedRemoteName = name;
    onFeedSelectionChanged();
}

// ---- Download (same flow as before) ------------------------------------

void ModelExplorer::downloadSelectedTag()
{
    if (!m_tagList)
        return;
    int row = m_tagList->currentRow();
    QListWidgetItem *item = (row >= 0) ? m_tagList->item(row) : nullptr;
    const QString tag = item ? item->data(Qt::UserRole).toString() : QString();
    if (row < 0 || tag.isEmpty()) {
        setStatus(QStringLiteral("Select a tag first"));
        return;
    }
    const RemoteModel *m = findModel(m_selectedRemoteName);
    if (!m)
        return;
    const QString ref = m_selectedRemoteName + QStringLiteral(":") + tag;
    setStatus(QStringLiteral("Checking registry..."));
    QString repo = m_selectedRemoteName;
    if (!repo.contains(QLatin1Char('/')))
        repo = QStringLiteral("library/") + repo;
    const QString url = QStringLiteral("https://registry.ollama.ai/v2/") + repo
                        + QStringLiteral("/manifests/")
                        + QString::fromLatin1(QUrl::toPercentEncoding(tag));
    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("Accept", "application/vnd.docker.distribution.manifest.v2+json");
    req.setTransferTimeout(10000);
    QNetworkReply *reply = m_nam->get(req);
    armTimeout(reply, 10000);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ref]() {
        reply->deleteLater();
        qint64 total = 0;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            const QJsonObject o = doc.object();
            total += static_cast<qint64>(o.value(QStringLiteral("config")).toObject()
                                             .value(QStringLiteral("size")).toVariant().toLongLong());
            for (const QJsonValue &v : o.value(QStringLiteral("layers")).toArray())
                total += static_cast<qint64>(v.toObject().value(QStringLiteral("size")).toVariant().toLongLong());
        }
        checkDiskAndConfirm(ref, total);
    });
}

void ModelExplorer::checkDiskAndConfirm(const QString &ref, qint64 size)
{
    qint64 free = freeDiskBytes();
    qint64 need = size + size / 10;
    qint64 ram = freeRamBytes();
    QString advisory;
    if (size > 0 && ram > 0 && size > ram) {
        advisory = QStringLiteral("This model may not fit fully in your RAM and could run slowly with a small context.");
    }
    if (size > 0 && free < need) {
        QMessageBox::warning(this, QStringLiteral("Not enough disk space"),
            QStringLiteral("Not enough disk space. Required: %1, Available: %2. Please free up space.")
                .arg(humanBytes(need), humanBytes(free)));
        setStatus(QStringLiteral("Blocked: insufficient disk space"));
        return;
    }
    QString msg = QStringLiteral("Download %1 (%2)?").arg(ref, humanBytes(size));
    if (!advisory.isEmpty()) msg += QStringLiteral("\n\n") + advisory;
    const auto reply = QMessageBox::question(this, QStringLiteral("Confirm download"), msg);
    if (reply != QMessageBox::Yes) return;
    startPull(ref, size);
}

void ModelExplorer::startPull(const QString &ref, qint64 sizeHint)
{
    m_cancelRequested = false;
    m_pullDone = 0;
    m_pullTotal = sizeHint;
    m_progress->setValue(0);
    m_progressLabel->setText(QStringLiteral("Starting..."));
    m_cancelBtn->setEnabled(true);

    QNetworkRequest req = QNetworkRequest(QUrl(m_host + QStringLiteral("/api/pull")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QJsonObject body;
    body.insert(QStringLiteral("model"), ref);
    body.insert(QStringLiteral("name"), ref);
    body.insert(QStringLiteral("stream"), true);
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson());
    m_pullReply = reply;
    connect(reply, &QNetworkReply::readyRead, this, &ModelExplorer::onPullProgress);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ref]() {
        m_cancelBtn->setEnabled(false);
        m_pullReply = nullptr;
        if (m_cancelRequested) {
            m_progressLabel->setText(QStringLiteral("Cancelled"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            m_progressLabel->setText(QStringLiteral("Error: ") + reply->errorString());
            return;
        }
        m_progress->setValue(100);
        m_progressLabel->setText(QStringLiteral("Done"));
        setStatus(QStringLiteral("Downloaded ") + ref);
        refreshLocal();
        emit modelsChanged();
    });
}

void ModelExplorer::onPullProgress()
{
    if (!m_pullReply) return;
    while (m_pullReply->canReadLine()) {
        QByteArray line = m_pullReply->readLine();
        if (line.trimmed().isEmpty()) continue;
        QJsonDocument doc = QJsonDocument::fromJson(line);
        QJsonObject o = doc.object();
        QString status = o.value(QStringLiteral("status")).toString();
        qint64 total = o.value(QStringLiteral("total")).toVariant().toLongLong();
        qint64 completed = o.value(QStringLiteral("completed")).toVariant().toLongLong();
        if (total > 0) m_pullTotal = total;
        if (completed > 0) m_pullDone = completed;
        if (m_pullTotal > 0) {
            int pct = int((double)m_pullDone / (double)m_pullTotal * 100.0);
            m_progress->setValue(pct);
        }
        QString lbl = status;
        if (m_pullTotal > 0) lbl += QStringLiteral("  ") + humanBytes(m_pullDone) + QStringLiteral("/") + humanBytes(m_pullTotal);
        m_progressLabel->setText(lbl);
    }
}

void ModelExplorer::cancelDownload()
{
    m_cancelRequested = true;
    if (m_pullReply) m_pullReply->abort();
}
