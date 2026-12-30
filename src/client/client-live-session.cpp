#include "author-session.h"
#include "client-live-session.h"

#include "core/client-core.h"
#include "core/client-game-state-reducer.h"
#include "interaction-command-registry.h"
#include "interaction-reply-coordinator.h"
#include "protocol/session/session-payloads.h"
#include "protocol/session/managed-rewind-payloads.h"
#include "protocol/rules-bundle-identity.h"
#include "nativesocket.h"
#include "socket.h"

#include <QDateTime>
#include <QHostAddress>

using namespace QSanProtocol;

namespace {

// Only the GUI installs a prompt. Headless and injected sessions stay independent.
thread_local ClientLiveSession::LoginPrompt loginPrompt;

bool reject(QString *error, const QString &detail)
{
    if (error != nullptr)
        *error = detail;
    return false;
}

ProtocolMessage diagnosticMessage(const ProtocolMessage &message)
{
    QString privateField;
    if (message.command == S_COMMAND_GAME_OVER)
        privateField = QStringLiteral("personal_style");
    else if (message.command == S_COMMAND_SIGNUP)
        privateField = QStringLiteral("personal_style_binding");
    if (privateField.isEmpty())
        return message;
    QVariantMap payload = message.payload.toMap();
    auto removed = payload.remove(privateField);
    if (message.command == S_COMMAND_SIGNUP)
        removed += payload.remove(QStringLiteral("firebase_id_token"));
    if (!removed)
        return message;
    ProtocolMessage sanitized = message;
    sanitized.payload = payload;
    return sanitized;
}

} // namespace

ClientLiveSession::ClientLiveSession(ClientCore *core, QObject *parent)
    : QObject(parent), m_core(core)
{
    m_phaseTimer.setSingleShot(true);
}

void ClientLiveSession::setFirebaseLoginPrompt(LoginPrompt prompt)
{
    loginPrompt = std::move(prompt);
}

void ClientLiveSession::connectToServer(const ClientLiveSessionOptions &options,
                                        ClientSocket *injectedSocket)
{
    m_tokenProvider = {};
    m_canPrompt = !injectedSocket && bool(loginPrompt);
    m_options = options;
    beginConnection(options.reconnectRequested, injectedSocket);
}

void ClientLiveSession::reconnect()
{
    beginConnection(true);
}

void ClientLiveSession::detachSocket()
{
    if (!m_socket)
        return;
    m_socket->disconnect(this);
    if (auto *native = qobject_cast<NativeClientSocket *>(m_socket.data()))
        native->abort();
    else
        m_socket->disconnectFromHost();
    m_socket->deleteLater();
    m_socket = nullptr;
}

void ClientLiveSession::beginConnection(bool reconnectRequested,
                                        ClientSocket *injectedSocket)
{
    m_shuttingDown = false;
    m_failureEmitted = false;
    m_managedStartPending = false;
    m_reconnectAttempt = reconnectRequested;
    m_phaseTimer.stop();
    m_pendingRequests.clear();
    m_requestStartedAt.clear();
    m_submittedPersonalStyleBinding.clear();
    m_syncActive = false;
    m_syncId.clear();
    m_pendingPresentationEvents.clear();
    m_pendingFrontendMessages.clear();
    if (m_core != nullptr && m_core->hasActiveRequest())
        m_core->cancelActiveRequest(InteractionCancelReason::Disconnected);
    detachSocket();

    m_session.reset();
    const quint64 currentGeneration = m_session.generation();
    if (!reconnectRequested && m_core != nullptr)
        m_core->state()->reset();
    if (m_core != nullptr) {
        m_core->state()->setConnectionValue(QStringLiteral("host"), m_options.host);
        m_core->state()->setConnectionValue(QStringLiteral("port"), m_options.port);
        m_core->state()->setConnectionValue(QStringLiteral("state"),
            reconnectRequested ? QStringLiteral("reconnecting") : QStringLiteral("connecting"));
        m_core->state()->setConnectionValue(QStringLiteral("generation"),
            QString::number(currentGeneration));
    }

    ClientSocket *socket = injectedSocket != nullptr
        ? injectedSocket : static_cast<ClientSocket *>(new NativeClientSocket);
    socket->setParent(this);
    m_socket = socket;
    connect(socket, &ClientSocket::connected, this, [this, currentGeneration]() {
        if (currentGeneration != m_session.generation())
            return;
        if (m_core != nullptr)
            m_core->state()->setConnectionValue(QStringLiteral("state"), QStringLiteral("handshake"));
        emit connectionChanged(QStringLiteral("handshake"));
        emit transportConnected();
        startPhaseTimeout(QStringLiteral("handshake"), m_options.handshakeTimeoutMs);
    });
    connect(socket, &ClientSocket::message_got, this,
        [this, currentGeneration](const QByteArray &frame) {
            consumeFrame(frame, currentGeneration);
    });
    connect(socket, &ClientSocket::error_message, this,
        [this, currentGeneration](const QString &detail) {
            const NativeClientSocket *native
                = qobject_cast<const NativeClientSocket *>(m_socket.data());
            if (currentGeneration != m_session.generation() || m_shuttingDown
                || (native != nullptr
                    && native->lastError() == QAbstractSocket::RemoteHostClosedError))
                return;
            fail(3, QStringLiteral("network_error"),
                 detail.isEmpty() ? QStringLiteral("socket error") : detail);
        });
    connect(socket, &ClientSocket::disconnected, this, [this, currentGeneration]() {
        if (currentGeneration != m_session.generation())
            return;
        m_phaseTimer.stop();
        m_managedStartPending = false;
        m_syncActive = false;
        m_syncId.clear();
        m_pendingPresentationEvents.clear();
        m_pendingFrontendMessages.clear();
        if (m_core != nullptr) {
            m_core->state()->setConnectionValue(QStringLiteral("state"), QStringLiteral("disconnected"));
            if (m_core->hasActiveRequest())
                m_core->cancelActiveRequest(InteractionCancelReason::Disconnected);
        }
        emit connectionChanged(QStringLiteral("disconnected"));
        emit disconnected();
    });

    emit connectionChanged(reconnectRequested ? QStringLiteral("reconnecting")
                                              : QStringLiteral("connecting"));
    startPhaseTimeout(QStringLiteral("connect"), m_options.connectTimeoutMs);
    if (NativeClientSocket *native = qobject_cast<NativeClientSocket *>(socket))
        native->connectToHost(m_options.host, m_options.port);
    else
        socket->connectToHost();
}

bool ClientLiveSession::consumeFrame(const QByteArray &frame, quint64 generation)
{
    if (generation != m_session.generation())
        return true;
    ProtocolMessage message;
    const ProtocolDecodeResult decoded = m_router.decode(frame, &message);
    if (!decoded.success) {
        fail(4, QStringLiteral("protocol_decode"), decoded.detail);
        return false;
    }
    QString error;
    if (!m_session.acceptIncoming(message, &error)) {
        fail(4, QStringLiteral("session_transition"), error);
        return false;
    }
    emit protocolMessageReceived(diagnosticMessage(message));

    if (message.command == S_COMMAND_CHECK_VERSION
        && message.type == ProtocolMessageType::Notification) {
        ServerHelloPayload hello;
        if (!ServerHelloPayload::parse(message.payload, &hello, &error)) {
            fail(4, QStringLiteral("server_hello"), error);
            return false;
        }
        if ((!m_options.expectedGameVersion.isEmpty()
                && hello.gameVersion != m_options.expectedGameVersion)
            || (!m_options.expectedModName.isEmpty()
                && hello.modName != m_options.expectedModName)
            || (m_options.expectedCardCount > 0
                && hello.cardCount != m_options.expectedCardCount)) {
            fail(5, QStringLiteral("content_version_mismatch"),
                 QStringLiteral("the server and client package differ"));
            return false;
        }
        if (!m_options.expectedRulesBundle.isEmpty()) {
            const QString mismatch = QSanRules::compatibilityError(
                hello.rulesBundle, m_options.expectedRulesBundle, true);
            if (!mismatch.isEmpty()) {
                fail(5, mismatch, QStringLiteral("the server rules do not match this client package"));
                return false;
            }
        }
        m_legacyHello = !message.payload.toMap().contains(QStringLiteral("firebase_auth_required"));
        m_sendFirebaseToken = hello.firebaseAuthRequired || (m_legacyHello && m_tokenProvider);
        if (hello.firebaseAuthRequired && !m_tokenProvider && m_canPrompt) {
            promptFirebaseLogin(hello.firebase);
            return true;
        }
        if (m_core != nullptr) {
            m_core->state()->setConnectionValue(QStringLiteral("game_version"), hello.gameVersion);
            m_core->state()->setConnectionValue(QStringLiteral("mod_name"), hello.modName);
            m_core->state()->setCardIdSpace(hello.cardCount);
        }
        emit stateChanged();
        emit frontendMessageReceived(message);
        if (m_options.automaticSignup) {
            if (!requestSignup(&error)) {
                fail(5, QStringLiteral("signup_send"), error);
                return false;
            }
        }
        return true;
    }

    if (message.command == S_COMMAND_SIGNUP
        && message.type == ProtocolMessageType::Reply) {
        SignupReplyPayload reply;
        if (!SignupReplyPayload::parse(message.payload, &reply, &error)) {
            fail(5, QStringLiteral("signup_reply"), error);
            return false;
        }
        if (!reply.accepted) {
            if (m_reconnectAttempt && m_options.fallbackToFreshSignup
                && reply.errorCode == QLatin1String("reconnect_target_missing")) {
                // The desktop checkbox historically means "reconnect if possible".
                // Start a fresh connection when the server has no seat to restore.
                beginConnection(false);
                return true;
            }
            if (m_legacyHello && !m_tokenProvider && m_canPrompt
                && reply.errorCode == QLatin1String("firebase_token_required")) {
                promptFirebaseLogin();
                return true;
            }
            if (reply.errorCode.startsWith(QStringLiteral("firebase_"))) {
                fail(5, reply.errorCode, reply.errorCode == QStringLiteral("firebase_subject_mismatch")
                    ? QStringLiteral("请使用原账号重新连接。")
                    : QStringLiteral("服务器未能验证登录凭证，请重新登录或联系管理员。"));
                return false;
            }
            fail(5, reply.errorCode.isEmpty() ? QStringLiteral("signup_rejected") : reply.errorCode,
                 reply.message);
            return false;
        }
        m_reconnectAttempt = reply.reconnected;
        if (m_core != nullptr) {
            m_core->state()->setSelfName(reply.playerId);
            m_core->state()->setConnectionValue(QStringLiteral("reconnected"), reply.reconnected);
            m_core->state()->setConnectionValue(QStringLiteral("room_id"), reply.roomId);
        }
        emit stateChanged();
        emit frontendMessageReceived(message);
        startPhaseTimeout(QStringLiteral("setup"), m_options.handshakeTimeoutMs);
        return true;
    }

    if (message.command == S_COMMAND_SETUP
        && message.type == ProtocolMessageType::Notification) {
        SetupPayload setup;
        if (!SetupPayload::parse(message.payload, &setup, &error)) {
            fail(4, QStringLiteral("setup_payload"), error);
            return false;
        }
        // A capacity-limited frontend must never send READY for an unsupported
        // room, including when reconnecting to an older server.
        if (m_options.maxPlayerCount > 0 && setup.playerCount > m_options.maxPlayerCount) {
            fail(5, QStringLiteral("frontend_player_limit"),
                 QStringLiteral("the room exceeds this frontend's player limit"));
            return false;
        }
        if (m_core != nullptr)
            m_core->state()->setSetup(message.payload.toMap());
        ProtocolMessage ready;
        if (!m_session.makeReadyNotification(&ready, &error) || !writeFrame(ready, &error)) {
            fail(4, QStringLiteral("ready_send"), error);
            return false;
        }
        m_phaseTimer.stop();
        if (m_core != nullptr) {
            m_core->state()->setConnectionValue(QStringLiteral("state"), QStringLiteral("active"));
            m_core->state()->setConnectionValue(QStringLiteral("ready"), true);
        }
        emit connectionChanged(QStringLiteral("active"));
        emit stateChanged();
        emit sessionActive(m_reconnectAttempt);
        emit frontendMessageReceived(message);
        return true;
    }

    return dispatchMessage(message);
}

bool ClientLiveSession::dispatchMessage(const ProtocolMessage &incoming)
{
    const ProtocolMessage message = AuthorSession::isActive() && incoming.command == S_COMMAND_GAME_OVER
        ? diagnosticMessage(incoming) : incoming;
    if (message.type == ProtocolMessageType::Request) {
        if (InteractionCommandRegistry::find(static_cast<CommandType>(message.command)) == nullptr) {
            fail(4, QStringLiteral("unsupported_interaction"),
                 QStringLiteral("unregistered production interaction %1").arg(message.command));
            return false;
        }
        emit interactionRequested(message);
        emit frontendMessageReceived(message);
        return true;
    }

    if (message.type == ProtocolMessageType::Reply) {
        const int expectedCommand = m_pendingRequests.take(message.replyTo);
        const qint64 startedAt = m_requestStartedAt.take(message.replyTo);
        if (message.replyTo == 0 || expectedCommand == 0 || expectedCommand != message.command) {
            fail(4, QStringLiteral("reply_correlation"),
                 QStringLiteral("unexpected application reply correlation"));
            return false;
        }
        CommandResultPayload result;
        QString error;
        if (!CommandResultPayload::parse(message.payload, &result, &error)) {
            fail(4, QStringLiteral("command_result"), error);
            return false;
        }
        if (message.command == S_COMMAND_NETWORK_DELAY_TEST && startedAt > 0) {
            m_core->state()->setConnectionValue(QStringLiteral("latency_ms"),
                qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - startedAt));
            emit stateChanged();
        }
        emit commandResult(message.command, result.success, result.message);
        emit frontendMessageReceived(message);
        return true;
    }

    if (message.type != ProtocolMessageType::Notification)
        return true;
    if (m_core == nullptr) {
        fail(4, QStringLiteral("state_reducer"),
             QStringLiteral("client state core is unavailable"));
        return false;
    }
    if (message.command == S_COMMAND_NETWORK_DELAY_TEST) {
        NetworkDelayPayload delay;
        QString error;
        if (!NetworkDelayPayload::parse(message.payload, &delay, &error)
            || !sendRequest(S_COMMAND_NETWORK_DELAY_TEST, delay.toVariant(), &error)) {
            fail(4, QStringLiteral("network_delay"), error);
            return false;
        }
    }
    ClientGameState *target = m_core->state();
    StateSyncPayload sync;
    if (message.command == S_COMMAND_STATE_SYNC) {
        QString error;
        if (!StateSyncPayload::parse(message.payload, &sync, &error)) {
            fail(4, QStringLiteral("state_sync"), error);
            return false;
        }
        if (sync.phase == QLatin1String("begin")) {
            if (m_syncActive) {
                fail(4, QStringLiteral("state_sync_overlap"),
                     QStringLiteral("a state snapshot is already active"));
                return false;
            }
            if (sync.managedTimelineRestore)
                m_core->cancelActiveRequest(InteractionCancelReason::Abandoned);
            m_pendingState = *target;
            m_pendingState.resetGameplayState();
            // Marshal introduces the other players, but does not echo our own
            // signup name. Rebuild that public identity inside the staged state.
            if (!m_pendingState.selfName().isEmpty() && !m_options.screenName.isEmpty())
                m_pendingState.setPlayerValue(m_pendingState.selfName(),
                    QStringLiteral("screen_name"), m_options.screenName);
            m_pendingPresentationEvents.clear();
            m_pendingFrontendMessages.clear();
            m_syncActive = true;
            m_syncId = sync.syncId;
            target = &m_pendingState;
        } else if (!m_syncActive || sync.syncId != m_syncId) {
            fail(4, QStringLiteral("state_sync_mismatch"),
                 QStringLiteral("STATE_SYNC end does not match begin"));
            return false;
        } else {
            target = &m_pendingState;
        }
    } else if (m_syncActive) {
        target = &m_pendingState;
    }

    const ClientStateReduction reduction = ClientGameStateReducer::applyNotification(
        target, message.command, message.payload);
    if (!reduction.success) {
        fail(4, QStringLiteral("state_reducer"), reduction.detail);
        return false;
    }
    if (message.command == S_COMMAND_MANAGED_REWIND_STATE) {
        RewindStatusPayload status;
        if (RewindStatusPayload::parse(message.payload, &status) && !status.busy)
            m_managedStartPending = false;
    }
    if (!reduction.eventText.isEmpty()) {
        if (m_syncActive)
            m_pendingPresentationEvents.append(
                PendingPresentationEvent{message.command, reduction.eventText, message.payload});
        else
            emit presentationEvent(message.command, reduction.eventText, message.payload);
    }
    if (m_syncActive)
        m_pendingFrontendMessages.append(message);
    if (message.command == S_COMMAND_STATE_SYNC && sync.phase == QLatin1String("end")) {
        *m_core->state() = m_pendingState;
        m_syncActive = false;
        m_managedStartPending = false;
        m_syncId.clear();
        const QList<PendingPresentationEvent> committedEvents = m_pendingPresentationEvents;
        m_pendingPresentationEvents.clear();
        const QList<ProtocolMessage> committedMessages = m_pendingFrontendMessages;
        m_pendingFrontendMessages.clear();
        emit stateChanged();
        for (const ProtocolMessage &committed : committedMessages)
            emit frontendMessageReceived(committed);
        for (const PendingPresentationEvent &event : committedEvents)
            emit presentationEvent(event.command, event.text, event.payload);
        return true;
    }
    if (!m_syncActive) {
        emit stateChanged();
        emit frontendMessageReceived(message);
    }
    return true;
}

void ClientLiveSession::promptFirebaseLogin(const QSanProtocol::FirebaseClientConfig &config)
{
    if ((m_options.host != "localhost" && m_options.host != "127.0.0.1") || !m_options.port) {
        fail(5, QStringLiteral("firebase_transport"),
             QStringLiteral("请使用 127.0.0.1 或 localhost 连接本机服务器或加密隧道。"));
        return;
    }
    // Human input can outlast the server's signup window. Detach before
    // aborting so the probe's disconnect cannot tear down the GUI session.
    m_phaseTimer.stop();
    detachSocket();
    QPointer<ClientLiveSession> self(this);
    const auto generation = m_session.generation();
    const QString endpoint = m_options.host + ":" + QString::number(m_options.port);
    loginPrompt(endpoint, config, [self, generation](TokenProvider provider) {
        if (!self || self->m_shuttingDown || self->m_session.generation() != generation)
            return;
        if (!provider) {
            self->fail(5, QStringLiteral("firebase_cancelled"), QStringLiteral("已取消登录。"));
            return;
        }
        self->m_tokenProvider = std::move(provider);
        self->beginConnection(self->m_reconnectAttempt);
    });
}

bool ClientLiveSession::requestSignup(QString *error)
{
    if (!m_sendFirebaseToken || !m_tokenProvider)
        return sendSignup({}, error);

    const auto generation = m_session.generation();
    QPointer<ClientLiveSession> self(this);
    m_tokenProvider([self, generation](const QString &token) {
        if (!self || self->m_shuttingDown || self->m_failureEmitted
            || generation != self->m_session.generation() || !self->m_socket
            || !self->m_socket->isConnected())
            return;
        QString detail;
        if (token.isEmpty())
            self->fail(5, QStringLiteral("firebase_refresh"), QStringLiteral("登录已失效，请重新登录。"));
        else if (!self->sendSignup(token, &detail))
            self->fail(5, QStringLiteral("signup_send"), detail);
    });
    return true;
}

bool ClientLiveSession::sendSignup(const QString &token, QString *error)
{
    SignupRequestPayload signup;
    signup.reconnectRequested = m_reconnectAttempt;
    signup.screenName = AuthorSession::isActive() ? AuthorSession::signupIdentity() : m_options.screenName;
    signup.avatar = m_options.avatar;
    if (!AuthorSession::isActive() && m_socket && QHostAddress(m_socket->peerAddress()).isLoopback())
        signup.personalStyleBinding = m_options.personalStyleBinding;
    signup.firebaseIdToken = token;
    // Only a sealed identity is admission metadata. The desktop Engine's
    // error stub is omitted so native TCP keeps legacy signup; WebSocket
    // still fails closed because that transport requires a bundle.
    if (QSanRules::validate(m_options.localRulesBundle)) {
        signup.hasRulesBundle = true;
        signup.rulesBundle = m_options.localRulesBundle;
    }
    if (m_options.maxPlayerCount > 0) {
        signup.hasMaxPlayers = true;
        signup.maxPlayers = m_options.maxPlayerCount;
    }
    ProtocolMessage request;
    if (!m_session.makeSignupRequest(signup, &request, error)
        || !writeFrame(request, error)) {
        return false;
    }
    m_submittedPersonalStyleBinding = signup.personalStyleBinding;
    startPhaseTimeout(QStringLiteral("signup"), m_options.handshakeTimeoutMs);
    return true;
}

bool ClientLiveSession::canStartManagedGame() const
{
    if (!isActive() || !m_core || m_syncActive || m_managedStartPending)
        return false;
    const ClientGameState &state = *m_core->state();
    RewindStatusPayload status;
    if (!RewindStatusPayload::parse(state.latestPayload(S_COMMAND_MANAGED_REWIND_STATE), &status)
        || status.profile != QLatin1String("restricted_trust_02p") || !status.authorized
        || !status.startAllowed || status.busy || status.rootGameId.isEmpty() || status.worldId.isEmpty()
        || status.token.isEmpty() || state.gameValue(QStringLiteral("started")).toBool()
        || state.playerNames().size() != 2)
        return false;
    return !state.selfName().isEmpty()
        && state.playerValue(state.selfName(), QStringLiteral("owner")).toBool();
}

bool ClientLiveSession::requestManagedGameStart(QString *error)
{
    if (!canStartManagedGame())
        return reject(error, QStringLiteral("Only the waiting restricted room owner with two seats may start"));
    ReadyPayload ready;
    ready.managedGameStart = true;
    m_managedStartPending = true;
    if (!sendControl(S_COMMAND_READY, ready.toVariant(), error)) {
        m_managedStartPending = false;
        return false;
    }
    emit stateChanged();
    return true;
}

bool ClientLiveSession::sendControl(CommandType command, const QVariant &payload, QString *error)
{
    ProtocolMessage message;
    message.type = ProtocolMessageType::Notification;
    message.source = ProtocolEndpoint::Client;
    message.destination = ProtocolEndpoint::Room;
    message.command = command;
    message.hasPayload = payload.isValid() && !payload.isNull();
    message.payload = payload;
    return sendPrepared(&message, true, error);
}

bool ClientLiveSession::sendRequest(CommandType command, const QVariant &payload, QString *error)
{
    ProtocolMessage message;
    message.type = ProtocolMessageType::Request;
    message.source = ProtocolEndpoint::Client;
    message.destination = ProtocolEndpoint::Room;
    message.command = command;
    message.hasPayload = payload.isValid() && !payload.isNull();
    message.payload = payload;
    if (!sendPrepared(&message, true, error))
        return false;
    m_pendingRequests.insert(message.messageId, command);
    m_requestStartedAt.insert(message.messageId, QDateTime::currentMSecsSinceEpoch());
    return true;
}

bool ClientLiveSession::sendReply(CommandType command, const QVariant &payload,
                                  quint64 replyTo, QString *error)
{
    if (replyTo == 0)
        return reject(error, QStringLiteral("reply correlation id is required"));
    ProtocolMessage message;
    message.type = ProtocolMessageType::Reply;
    message.source = ProtocolEndpoint::Client;
    message.destination = ProtocolEndpoint::Room;
    message.command = command;
    message.replyTo = replyTo;
    message.hasPayload = payload.isValid() && !payload.isNull();
    message.payload = payload;
    return sendPrepared(&message, true, error);
}

bool ClientLiveSession::submitInteractionResponse(InteractionResponse response, QString *error)
{
    if (m_core == nullptr || !m_core->hasActiveRequest())
        return reject(error, QStringLiteral("there is no active interaction"));
    const InteractionCommandDescriptor *descriptor = InteractionCommandRegistry::find(
        m_core->activeRequest().type);
    if (descriptor == nullptr)
        return reject(error, QStringLiteral("active interaction has no reply encoder"));

    bool sent = false;
    const bool accepted = InteractionReplyCoordinator::submit(m_core,
        descriptor->replyEncoder, std::move(response),
        [this, &sent, error](const InteractionWireReply &reply) {
            ProtocolMessage message;
            message.type = ProtocolMessageType::Reply;
            message.source = ProtocolEndpoint::Client;
            message.destination = ProtocolEndpoint::Room;
            message.command = reply.command;
            message.replyTo = reply.replyTo;
            message.hasPayload = reply.payload.isValid() && !reply.payload.isNull();
            message.payload = reply.payload;
            sent = sendPrepared(&message, true, error);
        });
    return accepted && sent;
}

bool ClientLiveSession::sendPrepared(ProtocolMessage *message, bool applicationMessage,
                                     QString *error)
{
    if (message == nullptr)
        return reject(error, QStringLiteral("protocol message output is null"));
    if (m_socket == nullptr || !m_socket->isConnected())
        return reject(error, QStringLiteral("socket is not connected"));
    if (applicationMessage && !m_session.prepareApplicationMessage(message, error))
        return false;
    return writeFrame(*message, error);
}

bool ClientLiveSession::writeFrame(const ProtocolMessage &message, QString *error)
{
    const QByteArray frame = m_router.encode(message, error);
    if (frame.isEmpty())
        return false;
    if (frame.contains('\n') || frame.contains('\r'))
        return reject(error, QStringLiteral("encoded protocol frame contains a delimiter"));
    if (m_socket == nullptr || !m_socket->isConnected())
        return reject(error, QStringLiteral("socket write failed"));
    m_socket->send(frame);
    emit protocolMessageSent(diagnosticMessage(message));
    return true;
}

void ClientLiveSession::startPhaseTimeout(const QString &phase, int timeoutMs)
{
    m_phaseTimer.stop();
    QObject::disconnect(&m_phaseTimer, nullptr, this, nullptr);
    const quint64 currentGeneration = m_session.generation();
    connect(&m_phaseTimer, &QTimer::timeout, this, [this, currentGeneration, phase]() {
        if (currentGeneration == m_session.generation())
            fail(phase == QLatin1String("connect") ? 3 : 4,
                 QStringLiteral("timeout"), phase + QStringLiteral(" timed out"));
    });
    m_phaseTimer.start(qMax(1, timeoutMs));
}

void ClientLiveSession::disconnectGracefully()
{
    m_shuttingDown = true;
    m_phaseTimer.stop();
    m_pendingRequests.clear();
    m_requestStartedAt.clear();
    m_pendingPresentationEvents.clear();
    m_pendingFrontendMessages.clear();
    if (m_core != nullptr && m_core->hasActiveRequest())
        m_core->cancelActiveRequest(InteractionCancelReason::Disconnected);
    if (m_socket != nullptr)
        m_socket->disconnectFromHost();
}

bool ClientLiveSession::isActive() const
{
    return m_session.phase() == ClientSessionPhase::Active
        && m_socket != nullptr && m_socket->isConnected();
}

quint64 ClientLiveSession::generation() const
{
    return m_session.generation();
}

void ClientLiveSession::fail(int exitCode, const QString &code, const QString &detail)
{
    if (m_failureEmitted)
        return;
    m_failureEmitted = true;
    m_phaseTimer.stop();
    m_pendingRequests.clear();
    m_requestStartedAt.clear();
    m_pendingPresentationEvents.clear();
    m_pendingFrontendMessages.clear();
    m_session.fail();
    if (m_core != nullptr)
        m_core->state()->setConnectionValue(QStringLiteral("state"), QStringLiteral("failed"));
    emit fatalError(exitCode, code, detail);
    if (NativeClientSocket *native = qobject_cast<NativeClientSocket *>(m_socket.data()))
        native->abort();
    else if (m_socket != nullptr)
        m_socket->disconnectFromHost();
}
