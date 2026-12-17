#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "apiclient.h"
#include "widgets.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <functional>
#include <QLabel>
#include <QPointer>
#include <QMainWindow>
#include <QMap>
#include <QProcess>
#include <QStringList>
#include <memory>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSlider;
class QSplitter;
class QSpinBox;
class ClampingSplitter;
class ClampingSplitterHandle;
class QStackedWidget;
class QTimer;
class QVBoxLayout;
class QPoint;
class SessionListDelegate;
class MonitorPage;

// One AI reply card. Owned by MainWindow::m_cards (unique_ptr).
struct AiCard {
    int backendIndex = -1;
    int userBackendIndex = -1;
    QString userPrompt;
    QPointer<QFrame> bubble = nullptr;
    QVBoxLayout *layout = nullptr;
    QLabel *header = nullptr;
    QLabel *thinking = nullptr;     // created only when thinking text arrives
    QVBoxLayout *bodyLayout = nullptr;
    QLabel *stats = nullptr;        // created only when stats arrive
    QLabel *errorLabel = nullptr;   // created only when an error arrives
    QLabel *loadingLabel = nullptr; // "Thinking... x.xs" while waiting
    QWidget *actions = nullptr;     // action button row (hidden while generating)
    QTimer *loadingTimer = nullptr;
    QElapsedTimer loadingElapsed;
    bool loadingActive = false;
    QList<QWidget *> bodyWidgets;   // Markdown QLabel or code QFrame, in order
    QList<int> bodyKinds;           // 0 = Markdown text label, 1 = code card
    QString text;
    QString thinkingText;
    QString statsText;
    QString errorText;
    QString modelName;
    bool finished = false;
};

// A bubble row tracked so its maximum width can follow the viewport width.
struct BubbleRef {
    int backendIndex = -1;
    QPointer<QFrame> frame = nullptr;
    QPointer<QLabel> body = nullptr;
    bool user = false;
};

struct SavedMessage {
    QString role;      // You | AI | System | Tool
    QString content;
    QString thinking;
    QJsonArray toolCalls;   // raw tool_calls array from the engine
    QString toolName;       // for Tool messages
    QString toolCallId;     // for Tool messages
    QString context;        // attached file context on a user message
    QStringList images;     // base64 images attached to a user message
    QJsonArray attachments; // metadata for chips (name, size, isImage, path)
    QString usage;          // engine usage string ("prompt completion tok/s")
    QString elapsed;        // engine elapsed string
};

struct SavedSession {
    QString id;
    QString name;
    QString createdAt; // ISO date-time
    QString updatedAt; // ISO date-time, newest first in the list
    int schemaVersion = 2;
    QList<SavedMessage> messages;
    // Settings snapshot for this chat.
    QString systemPrompt;
    QString model;
    QString backend;
    double temperature = 0.7;
    double topP = 0.9;
    int topK = 40;
    int contextTokens = 0;
    bool thinking = false;
    bool tools = false;
    bool writes = false;
    // Token stats reported by the engine.
    qint64 totalPromptTokens = 0;
    qint64 totalCompletionTokens = 0;
    int totalReplies = 0;
};

struct ChatSnapshot {
    QList<SavedMessage> messages;
    QString currentSavedId;
    QString viewingSavedId;
};

struct PendingAttachment {
    QString path;
    QString name;
    qint64 size = 0;
    bool isImage = false;
    QString text;
    QString base64;
    QString extension;
    QString error;
};

class MainWindow : public QMainWindow {
    friend class ClampingSplitter;
    friend class ClampingSplitterHandle;
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    friend class ClampingSplitter;
    friend class ClampingSplitterHandle;

    // Layout helpers (public for clamping splitter).
    void clampSplitters();
    void clampSplitter(QSplitter *splitter);
    int clampSplitterHandle(QSplitter *splitter, int index, int pos);
    void setConsoleHeightLocked(bool locked, int height = -1);

    // Test/automation helpers.
    void stageAttachmentFiles(const QStringList &paths);
    void deleteSavedSessionById(const QString &id);

    // Ollama server version / compatibility.
    QString ollamaServerUrl() const { return m_ollamaServerUrl; }
    void setOllamaServerUrl(const QString &url);
    OllamaVersionInfo ollamaVersionInfo() const { return m_ollamaVersionInfo; }
    void setMinimumOllamaVersion(const QString &version);
    void refreshOllamaVersion();
    void refreshBackendVersion();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void onStatusReceived(const QJsonObject &status);
    void onConfigReceived(const QJsonObject &config);
    void onSessionReceived(const QJsonObject &session);
    void onSessionLoadReceived(const QJsonObject &status);
    void onNewAckReceived();
    void onCancelAckReceived();
    void onApproveAckReceived();
    void onRequestFailed(const QString &context, const QString &message);
    void onOllamaTagsReceived(const QStringList &models);
    void onModelCapabilitiesReceived(const QString &model, const QStringList &capabilities);
    void onOllamaPsReceived(const QJsonArray &models);
    void onCloudModelsReceived(const QString &backend, const QList<CloudModel> &models);
    void onCloudModelsFailed(const QString &backend, const QString &message);
    void onCommandFinished(const QString &command, bool ok, int httpStatus, const QString &message);
    void onOllamaVersionReceived(const OllamaVersionInfo &info);
    void onOllamaVersionFailed(const QString &message);
    void onBackendVersionReceived(int httpStatus, const QByteArray &data, const QString &error);
    void updateOllamaVersionStatus();
    void updateOllamaVersionLabel();

    void onChatStarted();
    void onTokenReceived(const QString &text);
    void onThinkingReceived(const QString &text);
    void onPendingChangeReceived(const QList<PendingFile> &files);
    void onStatsReceived(const ChatStats &stats);
    void onChatError(const QString &message);
    void onChatDone();
    void onGenerationFinished();

    void pollStatus();
    void sendCurrentMessage();
    void sendCurrentMessageWithData(const QString &prompt, const QString &context,
                                    const QStringList &images, const QJsonArray &attachments);
    void cancelCurrent();
    void startNewChat();
    void refreshStatus();
    void onBackendChanged(int index);
    void onModelChanged(int index);
    void onSaveApiKey();
    void onClearApiKey();
    void enterEditMode(const QString &text, QFrame *bubble = nullptr);
    void exitEditMode(bool apply);
    void applyEdit();
    void onChooseWorkingDirectory();
    void applyConfigFromUi();
    void saveSettingsFromUi();
    void resetSettingsToDefaults();
    void startReplay(const QStringList &prompts, const std::function<void()> &then);
    void pushSessionToEngine(const QList<SavedMessage> &messages, const QJsonObject &settings,
                             const std::function<void()> &then);
    void rewindEngineToMessages(const QList<SavedMessage> &messages, const std::function<void()> &then);
    void branchFromIndex(int index);
    void pushUndoSnapshot();
    void undoLastChange();
    void restoreChatSnapshot(const ChatSnapshot &snap);
    bool replayActive() const;
    void sendConsoleCommand();
    void approveSelected(bool acceptAll);
    void restartEngine();
    void terminalFallback();
    void showAbout();
    void attachFile();
    void removeAttachment(int index);
    void refreshAttachmentChips();
    void stageAttachments(const QJsonArray &attachments);
    void onSessionItemClicked(QListWidgetItem *item);

private:
    void buildUi();
    QWidget *buildActivityBar();
    QWidget *buildSidePanel();
    QWidget *buildChatColumn();
    void toggleSidebar();
    void setSidebarVisible(bool visible);
    void restoreLayout();
    void saveLayout();
    QWidget *buildConsolePanel();
    QFrame *buildChatsPage();
    QFrame *buildModelsPage();
    QFrame *buildSettingsPage();
    void selectSidePage(int index);
    void showMonitorPage();
    void toggleConsolePanel();

    // Chat rendering
    void addUserMessage(const QString &text, const QString &label = QStringLiteral("You"),
                        const QJsonArray &attachments = QJsonArray());
    void addSystemNote(const QString &text);
    AiCard *beginAiCard(bool finished = false);
    void rebuildAiBody(AiCard *card);
    void finishCurrentCard();
    void deleteCard(AiCard *card);
    void rebuildChatFromSession(const QJsonArray &messages);
    void populateChatFromMessages(const QList<SavedMessage> &messages);
    void scrollChatToBottom();
    void clearChatArea();
    void updateBubbleWidths();
    void updateScrollButtonVisibility();
    void updateComposerState();
    void setGeneratingUi(bool generating);
    void showBanner(const QString &text);
    void hideBanner();
    void updateContextMeter(const QJsonObject &status);
    void refreshContextMeter(bool resetReal = false);
    void scheduleContextUpdate();
    double localTranscriptTokens() const;
    double localStreamTokens() const;
    double localDraftTokens() const;
    void applyStatus(const QJsonObject &status);
    void updateComposerToggles();
    void updateModelCombo(const QStringList &models, const QString &current);
    void refreshModelListForBackend(bool forceRemote = false);
    void ensureModelForBackend();
    void applyCapsFromModelInfo(const CloudModel &info);
    void applyCapabilitiesFromStatus(const QJsonObject &status);
    void updateCapabilityBadges();
    void updateModelInfoLabels();
    void updateApiKeyUi();
    bool hasApiKey(const QString &backend) const;
    void writeApiKeyToConfig(const QString &backend, const QString &key, const QString &baseUrl);
    void loadSettingsFromStatus(const QJsonObject &status);
    void showSettingsFeedback(const QString &text, bool ok);
    QJsonObject buildSettingsBody() const;
    void updateSettingValueLabels();
    bool statusBool(const QJsonObject &obj, const QString &key, bool fallback) const;
    QString statusString(const QJsonObject &obj, const QStringList &keys) const;
    QStringList modelListFor(const QString &backend) const;
    QJsonObject readTuiConfig() const;

    // Saved sessions (side panel history)
    void loadSavedSessions();
    void persistSavedSessions() const;
    void sortSavedSessions();
    void updateSessionList();
    bool saveCurrentSessionFromMessages(const QJsonArray &messages);
    bool saveCurrentSessionFromList(const QList<SavedMessage> &list);
    QJsonObject currentSessionSettings() const;
    void applySessionSettings(const SavedSession &session);
    void loadSavedSession(const QString &id);
    void duplicateSavedSession(const QString &id);
    void deleteSavedSession(const QString &id);
    void updateSessionHover(const QPoint &viewportPos);
    void clearSessionHover();
    void performSessionAction(const QString &id, int button);
    QString autoSessionName(const QList<SavedMessage> &messages) const;

    // Console
    void logConsole(const QString &line, int kind = ConsoleView::Info);
    void logConsoleStatus(const QJsonObject &status);
    void printConsoleHelp();
    void handleLocalCommand(const QString &line);
    void printConsoleModels();
    QString formattedCost(double usd) const;

    // Engine process
    void startEngineProcess();
    void startStatusPolling();
    void stopStatusPolling();
    QString engineBinary() const;
    QString terminalBinary() const;

    // Approval panel
    void clearPendingPanel();
    void showPendingPanel(const QList<PendingFile> &files);

    ApiClient *m_client = nullptr;
    QProcess *m_engine = nullptr;   // long-lived `ollama-tui --api`, ours only
    QTimer *m_pollTimer = nullptr;
    bool m_waitingForEngine = false;
    bool m_engineSpawnedByUs = false;
    int m_pollAttempts = 0;

    QString m_backend = QStringLiteral("ollama");
    QString m_model;
    bool m_thinking = false;
    bool m_tools = false;
    bool m_writes = false;
    bool m_writesPreference = false;
    bool m_hasWritesPreference = false;
    bool m_supportsCompletion = true;
    bool m_supportsThinking = true; // true until the model metadata says no
    bool m_supportsTools = true;
    bool m_supportsVision = false;
    bool m_capsKnown = false;
    bool m_loadingSettings = false;
    bool m_generating = false;
    bool m_sending = false;         // /chat requested, waiting for stream start
    bool m_gotDone = false;         // done event seen for the active stream
    bool m_sessionLoaded = false;   // true after the first /session rebuild
    bool m_waitingForNewAck = false;
    bool m_engineReadyLogged = false;
    bool m_tagsFetched = false;
    bool m_restoringUnsaved = false;
    bool m_readingAttachments = false;
    QList<PendingAttachment> m_lastReadAttachments;
    bool m_modelFixPending = false;

    // ollama-tui backend version state.
    QString m_backendVersion;
    bool m_backendVersionChecked = false;
    bool m_backendVersionCompatible = true;
    QString m_backendVersionErrorText;

    // Ollama server version / compatibility state.
    QString m_ollamaServerUrl;
    OllamaVersionInfo m_ollamaVersionInfo;
    bool m_ollamaVersionPending = false;
    QTimer *m_ollamaVersionRetryTimer = nullptr;

    QString m_pendingPrompt;        // prompt waiting for chatStarted
    QString m_lastUserPrompt;       // last sent prompt, for regenerate
    QString m_capsCheckedModel;     // model whose /api/show capabilities we asked for
    QMap<QString, QStringList> m_modelsByBackend;       // from /status or /api/tags or /models
    QMap<QString, QList<CloudModel>> m_cloudModels;     // per backend
    QMap<QString, CloudModel> m_cloudModelIndex;        // key = backend + "|" + id

    // Saved sessions state
    QList<SavedSession> m_savedSessions;
    QList<PendingAttachment> m_pendingAttachments;
    QString m_currentSavedId;       // id of the live chat once saved ("" = unsaved)
    QString m_viewingSavedId;       // non-empty while a stored transcript is shown
    bool m_pendingSessionSave = false;
    QString m_pendingResumeId;      // chat to open after the current reply stops
    bool m_sessionLoadPending = false;
    std::function<void()> m_sessionLoadThen;

    // Settings feedback check
    bool m_settingsSavePending = false;
    QJsonObject m_pendingSettings;
    // Tracks which sampling fields the user explicitly changed.
    bool m_tempTouched = false;
    bool m_topPTouched = false;
    bool m_topKTouched = false;

    // Console state
    QStringList m_consoleHistory;
    int m_consoleHistoryPos = 0;
    QJsonObject m_lastStatus;
    QString m_consoleShowModel;
    bool m_consoleStatusPending = false;
    bool m_consoleModelsPending = false;
    bool m_consoleDumpPending = false;
    qint64 m_totalPrompt = 0;
    qint64 m_totalCompletion = 0;
    int m_totalReplies = 0;
    QString m_lastStatsLine;

    // Activity bar / side panel
    QWidget *m_sidePanel = nullptr;
    QWidget *m_chatArea = nullptr;
    bool m_sidebarVisible = true;
    int m_sidebarLastWidth = 236;
    bool m_consoleHeightLocked = false;
    bool m_clamping = false;
    QPushButton *m_sidebarToggleButton = nullptr;
    QPushButton *m_sidebarRailButton = nullptr;
    QPushButton *m_actChats = nullptr;
    QPushButton *m_actModels = nullptr;
    QPushButton *m_actMonitor = nullptr;
    QPushButton *m_actSettings = nullptr;
    QPushButton *m_actConsole = nullptr;
    QPushButton *m_actAbout = nullptr;
    QStackedWidget *m_sideStack = nullptr;
    MonitorPage *m_monitorPage = nullptr;

    // Chats page
    QListWidget *m_sessionList = nullptr;
    SessionListDelegate *m_sessionDelegate = nullptr;
    int m_sessionPressedButton = -1;
    QString m_sessionPressedId;
    QPushButton *m_newChatButton = nullptr;

    // Models page
    QComboBox *m_backendCombo = nullptr;
    QComboBox *m_modelCombo = nullptr;
    QPushButton *m_refreshModelsButton = nullptr;
    QWidget *m_apiKeySection = nullptr;
    QLabel *m_apiKeyStatusLabel = nullptr;
    QLineEdit *m_apiKeyEdit = nullptr;
    QLineEdit *m_apiKeyBaseEdit = nullptr;
    QPushButton *m_saveApiKeyButton = nullptr;
    QPushButton *m_clearApiKeyButton = nullptr;
    QLabel *m_modelBackendLabel = nullptr;
    QLabel *m_modelNameLabel = nullptr;
    QLabel *m_modelInfoLabel = nullptr;
    QLabel *m_capCompletion = nullptr;
    QLabel *m_capTools = nullptr;
    QLabel *m_capThinking = nullptr;
    QLabel *m_capVision = nullptr;

    // Settings page
    QLabel *m_ctxSessionLabel = nullptr;
    QLabel *m_ctxUsageLabel = nullptr;
    QPlainTextEdit *m_systemEdit = nullptr;
    QSlider *m_tempSlider = nullptr;
    QSlider *m_topPSlider = nullptr;
    QSlider *m_topKSlider = nullptr;
    QLabel *m_tempValue = nullptr;
    QLabel *m_topPValue = nullptr;
    QLabel *m_topKValue = nullptr;
    QLineEdit *m_contextEdit = nullptr;
    QPushButton *m_saveSettingsButton = nullptr;
    QPushButton *m_resetSettingsButton = nullptr;
    QLabel *m_settingsFeedback = nullptr;
    QLabel *m_workingDirLabel = nullptr;
    QPushButton *m_chooseDirButton = nullptr;

    // Header / live context meter
    QLabel *m_breadcrumbLabel = nullptr;
    QLabel *m_contextLabel = nullptr;
    QProgressBar *m_contextBar = nullptr;
    QTimer *m_ctxDraftTimer = nullptr;
    double m_ctxLimit = 0.0;
    double m_ctxRealUsed = 0.0;
    double m_ctxRealBaseline = 0.0;
    bool m_ctxHasReal = false;
    QPushButton *m_refreshButton = nullptr;
    QLabel *m_ollamaVersionLabel = nullptr;

    // Chat area
    QScrollArea *m_scroll = nullptr;
    QTimer *m_streamFlushTimer = nullptr;
    QString m_streamPendingText;
    QPushButton *m_bottomButton = nullptr;
    QFrame *m_editBar = nullptr;
    bool m_editMode = false;
    bool m_suppressUserBubble = false;
    bool m_stickToBottom = true;
    int m_backendMsgCount = 0;
    bool m_replayMode = false;
    bool m_pendingReplayStart = false;
    bool m_pendingReplaySync = false;
    bool m_replayAbort = false;
    bool m_restoringUndo = false;
    ChatSnapshot m_replaySnapshot;
    QStringList m_replayPrompts;
    int m_replayIndex = 0;
    std::function<void()> m_replayThen;
    QList<SavedMessage> m_chatMessages;
    QList<ChatSnapshot> m_undoStack;
    QPointer<QFrame> m_editingBubble;
    QWidget *m_chatContainer = nullptr;
    QVBoxLayout *m_chatLayout = nullptr;
    AiCard *m_currentCard = nullptr;
    std::vector<std::unique_ptr<AiCard>> m_cards; // owns every AiCard; freed on clear
    QList<BubbleRef> m_bubbles;

    // Composer
    QFrame *m_composer = nullptr;
    QLabel *m_composerHint = nullptr;
    QPlainTextEdit *m_input = nullptr;
    QPushButton *m_attachButton = nullptr;
    QPushButton *m_sendButton = nullptr;
    QScrollArea *m_attachmentBar = nullptr;
    QWidget *m_attachmentStrip = nullptr;
    QHBoxLayout *m_attachmentLayout = nullptr;
    QPushButton *m_thinkingToggle = nullptr;
    QPushButton *m_toolsToggle = nullptr;
    QPushButton *m_writesToggle = nullptr;
    QFrame *m_viewingBar = nullptr;
    QLabel *m_viewingLabel = nullptr;
    QPushButton *m_viewingNewChatButton = nullptr;

    // Banner
    QFrame *m_banner = nullptr;
    QLabel *m_bannerLabel = nullptr;

    // Console panel
    QFrame *m_consolePanel = nullptr;
    ClampingSplitter *m_centerSplitter = nullptr;
    ClampingSplitter *m_lowerSplitter = nullptr;
    ClampingSplitter *m_sideSplitter = nullptr;
    ConsoleView *m_console = nullptr;
    QLineEdit *m_consoleInput = nullptr;
    QPushButton *m_clearConsoleButton = nullptr;
    QPushButton *m_collapseConsoleButton = nullptr;

    // Approval panel (console panel)
    QWidget *m_approvalPanel = nullptr;
    QVBoxLayout *m_approvalLayout = nullptr;
    QList<PendingFile> m_pendingFiles;
    QList<QCheckBox *> m_pendingChecks;
};

#endif // MAINWINDOW_H
