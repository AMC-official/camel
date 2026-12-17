#include "apiclient.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

namespace {
const QString kOllamaHost = QStringLiteral("http://127.0.0.1:11434");

// The settings file that ollama-tui writes (~/.config/ollama-tui/config.json).
// The API does not expose cloud keys or the custom OpenAI base URL, so Camel
// reads them from the same file the TUI uses.
QJsonObject readTuiConfig()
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

QString normalizeBase(const QString &raw)
{
    QString s = raw.trimmed();
    if (s.isEmpty())
        return s;
    if (!s.contains(QStringLiteral("://")))
        s = QStringLiteral("http://") + s;
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    const QUrl u(s);
    if (u.path().isEmpty() || u.path() == QStringLiteral("/"))
        s += QStringLiteral("/v1");
    return s;
}

// Capability guess for OpenAI model ids (its /models reply has no flags).
void applyOpenAiCaps(CloudModel &m)
{
    const QString id = m.id.toLower();
    auto bad = [&](const char *needle) { return id.contains(QLatin1String(needle)); };
    const bool nonChat = bad("embed") || bad("whisper") || bad("tts") || bad("dall-e")
                         || bad("moderation") || bad("transcribe") || bad("audio")
                         || bad("realtime") || bad("image") || bad("sora") || bad("search");
    m.tools = !nonChat;
    m.thinking = id.startsWith(QStringLiteral("o1")) || id.startsWith(QStringLiteral("o3"))
                 || id.startsWith(QStringLiteral("o4")) || id.startsWith(QStringLiteral("gpt-5"));
    m.vision = id.startsWith(QStringLiteral("gpt-4o")) || id.startsWith(QStringLiteral("gpt-4.1"))
               || id.startsWith(QStringLiteral("gpt-4-turbo")) || id.startsWith(QStringLiteral("gpt-5"))
               || id.startsWith(QStringLiteral("o1")) || id.startsWith(QStringLiteral("o3"))
               || id.startsWith(QStringLiteral("o4"));
}
} // namespace

ApiClient::ApiClient(const QString &baseUrl, QObject *parent, const QString &ollamaBaseUrl)
    : QObject(parent), m_baseUrl(baseUrl)
{
    m_nam = new QNetworkAccessManager(this);
    setOllamaBaseUrl(ollamaBaseUrl);
}

ApiClient::~ApiClient()
{
    if (m_chatReply) {
        m_chatReply->abort();
        m_chatReply->deleteLater();
        m_chatReply = nullptr;
    }
}

void ApiClient::setOllamaBaseUrl(const QString &url)
{
    QString s = url.trimmed();
    if (s.isEmpty()) {
        s = qEnvironmentVariable("OLLAMA_HOST");
        if (s.isEmpty())
            s = QStringLiteral("http://127.0.0.1:11434");
    }
    if (!s.contains(QStringLiteral("://")))
        s = QStringLiteral("http://") + s;
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    m_ollamaBaseUrl = s;
}

QUrl ApiClient::endpoint(const QString &path) const
{
    return QUrl(m_baseUrl + path);
}

QNetworkReply *ApiClient::getJson(const QString &path)
{
    QNetworkRequest req(endpoint(path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    return m_nam->get(req);
}

QNetworkReply *ApiClient::postJson(const QString &path, const QJsonObject &body)
{
    QNetworkRequest req(endpoint(path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/x-ndjson, application/json");
    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return m_nam->post(req, payload);
}

void ApiClient::fetchStatus()
{
    QNetworkReply *reply = getJson(QStringLiteral("/status"));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/status"));
    });
}

void ApiClient::fetchSession()
{
    QNetworkReply *reply = getJson(QStringLiteral("/session"));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/session"));
    });
}

void ApiClient::postConfig(const QJsonObject &config)
{
    QNetworkReply *reply = postJson(QStringLiteral("/config"), config);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/config"));
    });
}

void ApiClient::postNewChat()
{
    QNetworkReply *reply = postJson(QStringLiteral("/new"), QJsonObject{});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/new"));
    });
}

void ApiClient::postSessionLoad(const QJsonArray &messages, const QJsonObject &settings)
{
    QJsonObject body;
    body.insert(QStringLiteral("messages"), messages);
    body.insert(QStringLiteral("settings"), settings);
    QNetworkReply *reply = postJson(QStringLiteral("/session/load"), body);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/session/load"));
    });
}


void ApiClient::postApprove(bool accept, const QStringList &paths)
{
    QJsonObject body;
    body.insert(QStringLiteral("accept"), accept);
    QJsonArray arr;
    for (const QString &p : paths)
        arr.append(p);
    body.insert(QStringLiteral("paths"), arr);

    QNetworkReply *reply = postJson(QStringLiteral("/approve"), body);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/approve"));
    });
}

void ApiClient::postCommand(const QString &command)
{
    // The current api.go has no /command route. Try it first so a newer
    // engine can answer, then let the window map known :commands locally.
    QJsonObject body;
    body.insert(QStringLiteral("command"), command);
    QNetworkReply *reply = postJson(QStringLiteral("/command"), body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, command]() {
        const QByteArray data = reply->readAll().trimmed();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();

        if (httpStatus == 404) {
            emit commandFinished(command, false, 404, QStringLiteral("Command endpoint not available."));
            return;
        }
        if (httpStatus == 0 && netError) {
            emit commandFinished(command, false, 0, errText);
            return;
        }
        if (netError || httpStatus < 200 || httpStatus >= 300) {
            QString msg = QString::fromUtf8(data).trimmed();
            if (msg.isEmpty())
                msg = errText;
            if (msg.size() > 400)
                msg = msg.left(400) + QStringLiteral("...");
            emit commandFinished(command, false, httpStatus,
                                 QStringLiteral("HTTP %1: %2").arg(httpStatus).arg(msg));
            return;
        }

        QString text = QString::fromUtf8(data);
        QJsonParseError parseErr;
        const QJsonDocument doc = QJsonDocument::fromJson(data, &parseErr);
        if (parseErr.error == QJsonParseError::NoError && !doc.isNull()) {
            if (doc.isObject())
                text = QString::fromUtf8(QJsonDocument(doc.object()).toJson(QJsonDocument::Compact));
            else if (doc.isArray())
                text = QString::fromUtf8(QJsonDocument(doc.array()).toJson(QJsonDocument::Compact));
        }
        if (text.trimmed().isEmpty())
            text = QStringLiteral("(empty reply)");
        emit commandFinished(command, true, httpStatus, text.trimmed());
    });
}

void ApiClient::fetchOllamaTags()
{
    QNetworkRequest req(QUrl(m_ollamaBaseUrl + QStringLiteral("/api/tags")));
    req.setRawHeader("Accept", "application/json");
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray data = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();

        if (netError || httpStatus < 200 || httpStatus >= 300) {
            emit requestFailed(QStringLiteral("ollama-tags"), netError ? errText
                                                                       : QStringLiteral("HTTP %1").arg(httpStatus));
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        QStringList models;
        const QJsonArray arr = doc.object().value(QStringLiteral("models")).toArray();
        for (const QJsonValue &v : arr) {
            const QJsonObject m = v.toObject();
            QString name = m.value(QStringLiteral("name")).toString();
            if (name.isEmpty())
                name = m.value(QStringLiteral("model")).toString();
            if (!name.isEmpty() && !models.contains(name))
                models.append(name);
        }
        emit ollamaTagsReceived(models);
    });
}

void ApiClient::fetchModelCapabilities(const QString &model)
{
    QNetworkRequest req(QUrl(m_ollamaBaseUrl + QStringLiteral("/api/show")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QJsonObject body;
    body.insert(QStringLiteral("model"), model);
    body.insert(QStringLiteral("name"), model);
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, model]() {
        const QByteArray data = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();

        if (netError || httpStatus < 200 || httpStatus >= 300) {
            emit requestFailed(QStringLiteral("ollama-show"),
                               netError ? errText : QStringLiteral("HTTP %1").arg(httpStatus));
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        QStringList caps;
        const QJsonArray arr = doc.object().value(QStringLiteral("capabilities")).toArray();
        for (const QJsonValue &v : arr) {
            const QString c = v.toString();
            if (!c.isEmpty())
                caps.append(c);
        }
        emit modelCapabilitiesReceived(model, caps);
    });
}

void ApiClient::fetchOllamaPs()
{
    QNetworkRequest req(QUrl(m_ollamaBaseUrl + QStringLiteral("/api/ps")));
    req.setRawHeader("Accept", "application/json");
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray data = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();
        if (netError || httpStatus < 200 || httpStatus >= 300) {
            emit requestFailed(QStringLiteral("ollama-ps"),
                               netError ? errText : QStringLiteral("HTTP %1").arg(httpStatus));
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        emit ollamaPsReceived(doc.object().value(QStringLiteral("models")).toArray());
    });
}

void ApiClient::fetchOllamaVersion()
{
    QNetworkRequest req(QUrl(m_ollamaBaseUrl + QStringLiteral("/api/version")));
    req.setRawHeader("Accept", "application/json");
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray data = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();

        if (netError || httpStatus < 200 || httpStatus >= 300) {
            const QString msg = netError ? errText : QStringLiteral("HTTP %1").arg(httpStatus);
            OllamaVersionInfo info;
            info.status = OllamaCompatibilityStatus::Disconnected;
            info.error = msg;
            emit ollamaVersionReceived(info);
            emit ollamaVersionReceived(QString());
            emit ollamaVersionFailed(msg);
            emit requestFailed(QStringLiteral("ollama-version"), msg);
            return;
        }

        QJsonParseError parseErr;
        const QJsonDocument doc = QJsonDocument::fromJson(data, &parseErr);
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
            const QString msg = QStringLiteral("Invalid JSON from Ollama server.");
            OllamaVersionInfo info;
            info.status = OllamaCompatibilityStatus::Unknown;
            info.error = msg;
            emit ollamaVersionReceived(info);
            emit ollamaVersionReceived(QString());
            emit ollamaVersionFailed(msg);
            emit requestFailed(QStringLiteral("ollama-version"), msg);
            return;
        }

        const QJsonObject obj = doc.object();
        const QString version = obj.value(QStringLiteral("version")).toString();
        if (version.trimmed().isEmpty()) {
            const QString msg = QStringLiteral("Missing Ollama version field.");
            OllamaVersionInfo info;
            info.status = OllamaCompatibilityStatus::Unknown;
            info.error = msg;
            emit ollamaVersionReceived(info);
            emit ollamaVersionReceived(QString());
            emit ollamaVersionFailed(msg);
            emit requestFailed(QStringLiteral("ollama-version"), msg);
            return;
        }

        OllamaVersionInfo info;
        info.version = version.trimmed();
        info.status = OllamaCompatibilityStatus::Compatible;
        info.lastSuccessfulCheck = QDateTime::currentDateTime();
        emit ollamaVersionReceived(info);
    });
}

void ApiClient::fetchBackendVersion()
{
    QNetworkReply *reply = getJson(QStringLiteral("/api/version"));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray data = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();

        if (netError) {
            emit backendVersionReceived(0, QByteArray(), errText);
            return;
        }
        emit backendVersionReceived(httpStatus, data, QString());
    });
}

void ApiClient::fetchCloudModels(const QString &backend)
{
    const QString b = backend.toLower();
    if (b != QStringLiteral("openrouter") && b != QStringLiteral("openai"))
        return;

    const QJsonObject cfg = readTuiConfig();
    QString base;
    QString key;
    if (b == QStringLiteral("openrouter")) {
        base = QStringLiteral("https://openrouter.ai/api/v1");
        key = qEnvironmentVariable("OPENROUTER_API_KEY");
        if (key.isEmpty())
            key = cfg.value(QStringLiteral("openrouter_key")).toString();
    } else {
        const QString custom = qEnvironmentVariable("OPENAI_BASE_URL");
        const QString cfgBase = cfg.value(QStringLiteral("openai_base_url")).toString();
        base = normalizeBase(!custom.isEmpty() ? custom : cfgBase);
        key = qEnvironmentVariable("OPENAI_API_KEY");
        if (key.isEmpty())
            key = cfg.value(QStringLiteral("openai_key")).toString();
        if (base.isEmpty()) {
            base = QStringLiteral("https://api.openai.com/v1");
            if (key.isEmpty()) {
                // No key and no custom server: show the common models so the
                // dropdown is still usable. The engine will report auth errors
                // on /chat until a key is set.
                QList<CloudModel> fallback;
                const QStringList ids = {QStringLiteral("gpt-4o"), QStringLiteral("gpt-4o-mini"),
                                         QStringLiteral("gpt-4.1"), QStringLiteral("gpt-4.1-mini"),
                                         QStringLiteral("o3"), QStringLiteral("o3-mini"),
                                         QStringLiteral("o4-mini")};
                for (const QString &id : ids) {
                    CloudModel m;
                    m.id = id;
                    m.name = id;
                    applyOpenAiCaps(m);
                    fallback.append(m);
                }
                emit cloudModelsReceived(b, fallback);
                return;
            }
        }
    }

    QNetworkRequest req(QUrl(base + QStringLiteral("/models")));
    req.setRawHeader("Accept", "application/json");
    if (!key.isEmpty())
        req.setRawHeader("Authorization", (QStringLiteral("Bearer ") + key).toUtf8());
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, b]() {
        const QByteArray data = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool netError = reply->error() != QNetworkReply::NoError;
        const QString errText = reply->errorString();
        reply->deleteLater();
        if (netError || httpStatus < 200 || httpStatus >= 300) {
            QString msg = netError ? errText : QStringLiteral("HTTP %1").arg(httpStatus);
            const QString body = QString::fromUtf8(data).trimmed();
            if (!body.isEmpty())
                msg += QStringLiteral(" — ") + body.left(200);
            emit cloudModelsFailed(b, msg);
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(data);
        const QJsonArray arr = doc.object().value(QStringLiteral("data")).toArray();
        QList<CloudModel> models;
        QStringList seen;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            CloudModel m;
            m.id = o.value(QStringLiteral("id")).toString();
            if (m.id.isEmpty())
                continue;
            if (seen.contains(m.id))
                continue;
            seen.append(m.id);
            const QString name = o.value(QStringLiteral("name")).toString();
            m.name = name.isEmpty() ? m.id : name;

            if (b == QStringLiteral("openrouter")) {
                m.context = o.value(QStringLiteral("context_length")).toInt(0);
                const QJsonObject arch = o.value(QStringLiteral("architecture")).toObject();
                const QString modality = arch.value(QStringLiteral("modality")).toString();
                for (const QJsonValue &iv : arch.value(QStringLiteral("input_modalities")).toArray()) {
                    if (iv.toString().contains(QStringLiteral("image"), Qt::CaseInsensitive))
                        m.vision = true;
                }
                if (modality.contains(QStringLiteral("image"), Qt::CaseInsensitive))
                    m.vision = true;
                for (const QJsonValue &pv : o.value(QStringLiteral("supported_parameters")).toArray()) {
                    const QString p = pv.toString().toLower();
                    if (p == QStringLiteral("tools"))
                        m.tools = true;
                    if (p == QStringLiteral("reasoning") || p == QStringLiteral("include_reasoning"))
                        m.thinking = true;
                }
            } else {
                applyOpenAiCaps(m);
            }
            models.append(m);
        }
        emit cloudModelsReceived(b, models);
    });
}

void ApiClient::onPlainReplyFinished(QNetworkReply *reply, const QString &context)
{
    const QByteArray data = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool netError = reply->error() != QNetworkReply::NoError;
    const QString errText = reply->errorString();
    reply->deleteLater();

    if (netError || httpStatus < 200 || httpStatus >= 300) {
        QString msg = netError ? errText
                               : QStringLiteral("HTTP %1").arg(httpStatus);
        const QString bodyText = QString::fromUtf8(data).trimmed();
        if (!bodyText.isEmpty())
            msg += QStringLiteral(" — ") + bodyText.left(300);
        emit requestFailed(context, msg);
        return;
    }

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        emit requestFailed(context, QStringLiteral("Invalid JSON from engine."));
        return;
    }

    const QJsonObject obj = doc.object();
    if (context == QStringLiteral("/session")) {
        emit sessionReceived(obj);
    } else if (context == QStringLiteral("/session/load")) {
        emit sessionLoadReceived(obj);
    } else if (context == QStringLiteral("/config")) {
        // The real api.go returns the new status object here.
        emit configReceived(obj);
    } else if (context == QStringLiteral("/new")) {
        emit newAckReceived();
    } else if (context == QStringLiteral("/cancel")) {
        emit cancelAckReceived();
    } else if (context == QStringLiteral("/approve")) {
        emit approveAckReceived();
    } else {
        emit statusReceived(obj);
    }
}

void ApiClient::sendChat(const QString &prompt, const QString &context,
                        const QStringList &images, const QJsonArray &attachments)
{
    if (m_chatReply)
        return; // one stream at a time; caller decides on cancel

    m_buffer.clear();
    m_chatStarted = false;
    QJsonObject body;
    body.insert(QStringLiteral("prompt"), prompt);
    if (!context.isEmpty())
        body.insert(QStringLiteral("context"), context);
    if (!images.isEmpty()) {
        QJsonArray arr;
        for (const QString &img : images)
            arr.append(img);
        body.insert(QStringLiteral("images"), arr);
    }
    if (!attachments.isEmpty())
        body.insert(QStringLiteral("attachments"), attachments);

    QNetworkRequest req(endpoint(QStringLiteral("/chat")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/x-ndjson");
    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);

    m_chatReply = m_nam->post(req, payload);
    connect(m_chatReply, &QNetworkReply::readyRead, this, &ApiClient::onChatReadyRead);
    connect(m_chatReply, &QNetworkReply::finished, this, &ApiClient::onChatFinished);
}

void ApiClient::cancelGeneration()
{
    if (m_chatReply) {
        m_chatReply->abort();
    }
    QNetworkReply *reply = postJson(QStringLiteral("/cancel"), QJsonObject{});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onPlainReplyFinished(reply, QStringLiteral("/cancel"));
    });
}

void ApiClient::onChatReadyRead()
{
    if (!m_chatReply)
        return;
    if (!m_chatStarted) {
        const int httpStatus = m_chatReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (httpStatus >= 200 && httpStatus < 300) {
            m_chatStarted = true;
            emit chatStarted();
        }
    }
    feedNdjson(m_chatReply->readAll());
}

void ApiClient::feedNdjson(const QByteArray &data)
{
    m_buffer.append(data);
    while (true) {
        const qsizetype nl = m_buffer.indexOf('\n');
        if (nl < 0)
            break; // partial line: wait for more bytes
        QByteArray line = m_buffer.left(nl).trimmed();
        m_buffer.remove(0, nl + 1);
        if (line.isEmpty())
            continue;

        QJsonParseError parseErr;
        const QJsonDocument doc = QJsonDocument::fromJson(line, &parseErr);
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
            // Tolerate one malformed NDJSON line; keep the stream alive.
            continue;
        }
        handleEvent(doc.object());
    }
}

void ApiClient::handleEvent(const QJsonObject &event)
{
    const QString type = event.value(QStringLiteral("type")).toString();

    if (type == QStringLiteral("token")) {
        emit tokenReceived(event.value(QStringLiteral("text")).toString());
    } else if (type == QStringLiteral("thinking")) {
        emit thinkingReceived(event.value(QStringLiteral("text")).toString());
    } else if (type == QStringLiteral("pending_change")) {
        QList<PendingFile> files;
        const QJsonArray arr = event.value(QStringLiteral("files")).toArray();
        for (const QJsonValue &v : arr) {
            const QJsonObject f = v.toObject();
            PendingFile pf;
            pf.path = f.value(QStringLiteral("path")).toString();
            pf.action = f.value(QStringLiteral("action")).toString();
            pf.valid = f.value(QStringLiteral("valid")).toBool(false);
            files.append(pf);
        }
        emit pendingChangeReceived(files);
    } else if (type == QStringLiteral("stats")) {
        ChatStats s;
        s.in = event.value(QStringLiteral("in")).toInt();
        s.out = event.value(QStringLiteral("out")).toInt();
        s.tokS = event.value(QStringLiteral("tok_s")).toDouble();
        s.elapsedMs = event.value(QStringLiteral("elapsed_ms")).toVariant().toLongLong();
        emit statsReceived(s);
    } else if (type == QStringLiteral("error")) {
        emit chatError(event.value(QStringLiteral("message")).toString());
    } else if (type == QStringLiteral("done")) {
        emit chatDone();
    }
}

void ApiClient::onChatFinished()
{
    QNetworkReply *reply = m_chatReply;
    m_chatReply = nullptr;
    if (!reply)
        return;

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool aborted = reply->error() == QNetworkReply::OperationCanceledError;
    const bool netError = reply->error() != QNetworkReply::NoError && !aborted;
    const QString errText = reply->errorString();
    const QByteArray rest = reply->isOpen() ? reply->readAll() : QByteArray();
    reply->deleteLater();

    if (!m_buffer.trimmed().isEmpty() || !rest.trimmed().isEmpty()) {
        // Last line arrived without a trailing newline: parse what is left.
        feedNdjson(rest + QByteArray("\n"));
    }

    if (!m_chatStarted && !aborted && !netError && httpStatus >= 200 && httpStatus < 300) {
        m_chatStarted = true;
        emit chatStarted();
    }

    if (netError && !m_chatStarted) {
        // /chat rejected before streaming started (for example HTTP 409).
        emit chatError(QStringLiteral("Connection lost: ") + errText);
    } else if (netError) {
        emit chatError(QStringLiteral("Connection lost: ") + errText);
    }
    emit generationFinished();
}
