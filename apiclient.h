#ifndef APICLIENT_H
#define APICLIENT_H

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

class QNetworkReply;

// ApiClient: thin HTTP + NDJSON streaming wrapper for ollama-tui --api.
// All network work is async behind signals. The GUI thread never blocks.

struct PendingFile {
    QString path;
    QString action;   // write | edit | append | trash
    bool valid = false;
};

struct ChatStats {
    int in = 0;
    int out = 0;
    double tokS = 0.0;
    long long elapsedMs = 0;
};

// One model of a cloud backend (OpenRouter / OpenAI-compatible /models).
struct CloudModel {
    QString id;
    QString name;
    bool tools = false;
    bool thinking = false;
    bool vision = false;
    int context = 0; // context length in tokens, 0 = unknown
};

// Compatibility information for the Ollama daemon Camel talks to.
enum class OllamaCompatibilityStatus {
    Unknown,
    Compatible,
    Incompatible,
    Disconnected
};

struct OllamaVersionInfo {
    QString version;
    QString minimumVersion;
    OllamaCompatibilityStatus status = OllamaCompatibilityStatus::Unknown;
    QDateTime lastSuccessfulCheck;
    QString error;
};

class ApiClient : public QObject {
    Q_OBJECT
public:
    explicit ApiClient(const QString &baseUrl, QObject *parent = nullptr,
                       const QString &ollamaBaseUrl = QString());
    ~ApiClient() override;

    QString baseUrl() const { return m_baseUrl; }
    void setBaseUrl(const QString &url) { m_baseUrl = url; }
    QString ollamaBaseUrl() const { return m_ollamaBaseUrl; }
    void setOllamaBaseUrl(const QString &url);
    bool isGenerating() const { return m_chatReply != nullptr; }

signals:
    // GET /status reply.
    void statusReceived(const QJsonObject &status);
    // POST /config reply (a status object on the real engine).
    void configReceived(const QJsonObject &config);
    // GET /session reply.
    void sessionReceived(const QJsonObject &session);
    // POST /session/load reply (a status object).
    void sessionLoadReceived(const QJsonObject &status);
    // Simple acknowledgements from POST /new, /cancel, /approve.
    void newAckReceived();
    void cancelAckReceived();
    void approveAckReceived();

    // Streamed /chat events, one signal per parsed NDJSON line.
    void chatStarted();          // HTTP 200 stream opened
    void thinkingReceived(const QString &text);
    void tokenReceived(const QString &text);
    void pendingChangeReceived(const QList<PendingFile> &files);
    void statsReceived(const ChatStats &stats);
    void chatError(const QString &message);
    void chatDone();
    // The active /chat reply finished or was cancelled.
    void generationFinished();

    // Any request failed (network error, HTTP non-200, bad JSON).
    void requestFailed(const QString &context, const QString &message);

    // Ollama daemon helpers (used to fill the Model dropdown and toggles).
    void ollamaTagsReceived(const QStringList &models);
    void modelCapabilitiesReceived(const QString &model, const QStringList &capabilities);
    void ollamaPsReceived(const QJsonArray &models);

    // Cloud model list (GET <base>/models with the key from the environment
    // or the ollama-tui config file).
    void cloudModelsReceived(const QString &backend, const QList<CloudModel> &models);
    void cloudModelsFailed(const QString &backend, const QString &message);

    // Ollama daemon version (/api/version).
    void ollamaVersionReceived(const OllamaVersionInfo &info);
    void ollamaVersionReceived(const QString &version);
    void ollamaVersionFailed(const QString &message);

    // ollama-tui backend version (/api/version on kBaseUrl).
    void backendVersionReceived(int httpStatus, const QByteArray &data, const QString &error);

    // POST /command result. httpStatus == 404 means "not supported".
    void commandFinished(const QString &command, bool ok, int httpStatus, const QString &message);

public slots:
    void fetchStatus();
    void fetchSession();
    void sendChat(const QString &prompt, const QString &context = QString(),
                  const QStringList &images = QStringList(),
                  const QJsonArray &attachments = QJsonArray());
    void cancelGeneration();
    void postConfig(const QJsonObject &config);
    void postNewChat();
    void postSessionLoad(const QJsonArray &messages, const QJsonObject &settings);
    void postApprove(bool accept, const QStringList &paths);
    void postCommand(const QString &command);
    void fetchOllamaTags();
    void fetchModelCapabilities(const QString &model);
    void fetchOllamaPs();
    void fetchCloudModels(const QString &backend);
    void fetchOllamaVersion();
    void fetchBackendVersion();

private slots:
    void onChatReadyRead();
    void onChatFinished();

private:
    QUrl endpoint(const QString &path) const;
    QNetworkReply *postJson(const QString &path, const QJsonObject &body);
    QNetworkReply *getJson(const QString &path);
    void onPlainReplyFinished(QNetworkReply *reply, const QString &context);
    void feedNdjson(const QByteArray &data);
    void handleEvent(const QJsonObject &event);

    QNetworkAccessManager *m_nam = nullptr;
    QString m_baseUrl;
    QString m_ollamaBaseUrl;
    QByteArray m_buffer;            // partial NDJSON line buffer
    QNetworkReply *m_chatReply = nullptr;
    bool m_chatStarted = false;
};

#endif // APICLIENT_H
