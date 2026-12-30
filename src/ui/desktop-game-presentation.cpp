#include "desktop-game-presentation.h"

#include "carditem.h"
#include "cardcontainer.h"
#include "choosetriggerorderbox.h"
#include "choosegeneralbox.h"
#include "client.h"
#include "client-core.h"
#include "client-live-session.h"
#include "clientplayer.h"
#include "dashboard.h"
#include "engine.h"
#include "game-control-panel.h"
#include "photo.h"
#include "qsanbutton.h"
#include "roomscene.h"
#include "skill.h"
#include "large-room-overview.h"
#include "settings.h"
#include "table-button-legend.h"
#include "input/input-mode-tracker.h"

#include <QAbstractButton>
#include <QApplication>
#include <QJsonDocument>
#include <QMainWindow>
#include <QTextDocumentFragment>
#include <QTextDocument>
#include <QTimer>
#include <QVariantMap>
#include <QKeyEvent>
#include <QPainter>
#include <QStatusBar>
#include <QScopedValueRollback>
#include <QtMath>
#include <algorithm>

void RoomScene::showGameStateSnapshot()
{
    if (!m_gamePresentation) m_gamePresentation = new DesktopGamePresentation(this);
    m_gamePresentation->showSnapshot();
}

void RoomScene::showGameControlPanel()
{
    if (!m_gamePresentation) m_gamePresentation = new DesktopGamePresentation(this);
    m_gamePresentation->showControls();
}

namespace {
// ControllerRouter publishes the connected pad's names; the Xbox layout is the fallback.
QString padButton(const QObject *window, const QString &role)
{
    static const QHash<QString, QString> fallback{{"south", "A"}, {"west", "X"}, {"east", "B"}, {"north", "Y"},
                                                  {"shoulders", "LB / RB"}, {"menu", "Start"}};
    const QString name = window ? window->property("controllerButtons").toMap().value(role).toString() : QString();
    return name.isEmpty() ? fallback.value(role) : name;
}

// A focus outline only: gameplay selection continues to live in native items.
class TableKeyboardMarker final : public QGraphicsObject
{
public:
    QRectF boundingRect() const override { return boundingRectFor(); }
    void locate(const QRectF &rect) {
        if (m_rect == rect) return;
        prepareGeometryChange();
        m_rect = rect;
        update();
    }
    void setTvStyle(bool tv) {
        if (m_tv == tv) return;
        prepareGeometryChange();
        m_tv = tv;
        update();
    }
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override {
        if (m_tv) {
            paintTv(painter);
            return;
        }
        QPen pen(QApplication::palette().color(QPalette::Highlight), 3, Qt::DashLine);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(m_rect.adjusted(2, 2, -2, -2));
    }
private:
    // Big-picture ring: a solid outline outside the item plus a soft glow. Widths
    // are in item units, so the ring grows with the scene on 1080p and 4K.
    static constexpr qreal kTvOutset = 5;
    static constexpr qreal kTvGlow = 9;
    QRectF tvRect() const { return m_rect.adjusted(-kTvOutset, -kTvOutset, kTvOutset, kTvOutset); }
    QRectF boundingRectFor() const {
        return m_tv ? tvRect().adjusted(-kTvGlow, -kTvGlow, kTvGlow, kTvGlow) : m_rect;
    }
    void paintTv(QPainter *painter) {
        const QColor accent(255, 200, 61);
        const QRectF ring = tvRect();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setBrush(Qt::NoBrush);
        for (int i = 3; i >= 1; --i) {
            QColor glow = accent;
            glow.setAlpha(36 + (3 - i) * 28);
            painter->setPen(QPen(glow, 4 + i * 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->drawRoundedRect(ring, 8, 8);
        }
        painter->setPen(QPen(accent, 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->drawRoundedRect(ring, 8, 8);
        painter->setPen(QPen(QColor(255, 255, 255, 220), 1.5));
        painter->drawRoundedRect(ring.adjusted(3, 3, -3, -3), 6, 6);
    }
    QRectF m_rect;
    bool m_tv = false;
};

QString plain(const QString &text)
{
    return QTextDocumentFragment::fromHtml(text).toPlainText().simplified();
}

bool cardInteraction(InteractionType type)
{
    switch (type) {
    case InteractionType::PlayCard:
    case InteractionType::ResponseCard:
    case InteractionType::AskPeach:
    case InteractionType::Nullification:
    case InteractionType::ShowCard:
    case InteractionType::Pindian:
    case InteractionType::DiscardCard:
    case InteractionType::ExchangeCard:
    case InteractionType::ChoosePlayer:
    case InteractionType::SkillYiji:
        return true;
    default: return false;
    }
}
}

DesktopGamePresentation::DesktopGamePresentation(RoomScene *scene)
    : QObject(scene), m_scene(scene), m_client(ClientInstance)
{
    m_tvFocus = qsanBigPictureModeActive();
    if (auto *tracker = InputModeTracker::instance()) {
        connect(tracker, &InputModeTracker::modeChanged, this, [this](InputModeTracker::Mode mode) {
            if (mode != InputModeTracker::Mode::Gamepad) clearKeyboardCursor();
            scheduleRefresh();
        });
    }
    connect(scene, &QGraphicsScene::sceneRectChanged, this, [this]() { scheduleRefresh(); });
    qRegisterMetaType<GameViewState>();
    qRegisterMetaType<GameActionModel>();
    // Queue publication until the existing signal chain has finished updating
    // card eligibility, targets and buttons (including an atomic STATE_SYNC).
    // Scene::changed also fires for every animation frame. Only semantic draft
    // changes may rebuild actions; painting must never re-project all players.
    connect(scene, &RoomScene::presentationDraftChanged, this, [this]() { scheduleRefresh(); });
    connect(scene, &QGraphicsScene::selectionChanged, this, [this]() { scheduleRefresh(); });
    connect(scene->dashboard, &Dashboard::card_selected, this, [this]() { scheduleRefresh(); });
    for (QSanButton *button : {scene->ok_button, scene->cancel_button, scene->discard_button})
        connect(button, &QSanButton::enable_changed, this, [this]() { scheduleRefresh(); });
    connect(scene->m_guanxingBox, &GuanxingBox::draftChanged, this, [this]() { scheduleRefresh(); });
    connect(scene->card_container, &CardContainer::gongxinDraftChanged, this, [this]() { scheduleRefresh(); });
    connect(scene->m_chooseTriggerOrderBox, &ChooseTriggerOrderBox::draftChanged, this, [this]() { scheduleRefresh(); });
    connect(scene->m_chooseGeneralBox, &ChooseGeneralBox::draftChanged, this, [this]() { scheduleRefresh(); });
    connect(scene->dashboard, &Dashboard::dialogOptionSelectionChanged, this, [this]() { scheduleRefresh(); });
#ifdef Q_OS_ANDROID
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this]() {
        // Fence queued taps even if suspend/resume completes before publication.
        ++m_revision;
        scheduleRefresh();
    });
#endif
    if (!m_client) return;
    connect(m_client->getPromptDoc(), &QTextDocument::contentsChanged, this, [this]() { scheduleRefresh(); });
    connect(m_client, &Client::gamePresentationStateChanged, this,
        [this]() { m_stateDirty = true; scheduleRefresh(); refreshManagedRewindControls(); });
    connect(m_client, &Client::managedRewindStateChanged, this,
        [this]() { refreshManagedRewindControls(); });
    connect(m_client, &Client::status_changed, this, [this]() {
        clearKeyboardCursor();
        m_stateDirty = true;
        scheduleRefresh();
    });
    ClientCore *core = m_client->interactionCore();
    connect(core, &ClientCore::requestStarted, this, [this]() { clearKeyboardCursor(); scheduleRefresh(); });
    connect(core, &ClientCore::requestCancelled, this, [this]() { clearKeyboardCursor(); scheduleRefresh(); });
    connect(core, &ClientCore::responseAccepted, this, [this]() { clearKeyboardCursor(); scheduleRefresh(); });
    connect(core, &ClientCore::responseRejected, this, [this]() { scheduleRefresh(); });
    if (auto *session = m_client->liveSession()) {
        connect(session, &ClientLiveSession::stateChanged, this,
                [this]() { m_stateDirty = true; scheduleRefresh(); });
        connect(session, &ClientLiveSession::connectionChanged, this,
                [this]() { m_stateDirty = true; scheduleRefresh(); });
        connect(session, &ClientLiveSession::disconnected, this,
                [this]() { m_stateDirty = true; scheduleRefresh(); });
    }
}

DesktopGamePresentation::~DesktopGamePresentation()
{
    clearKeyboardCursor();
    // These are parented to the main window, whose lifetime exceeds RoomScene.
    delete m_panel;
    delete m_snapshot;
    delete m_keyboardMarker;
    delete m_legend;
}

void DesktopGamePresentation::clearKeyboardCursor()
{
    m_keyboardKind.clear();
    m_keyboardId.clear();
    if (m_keyboardMarker) m_keyboardMarker->hide();
    if (m_legend) m_legend->hide();
    // The parent QMainWindow may already be in QWidget destruction when its
    // RoomScene child is deleted. Never call its statusBar() factory then.
    if (auto *status = m_keyboardStatusBar.data()) {
        if (status->property("controllerHintStyled").toBool()) {
            status->setStyleSheet(status->property("controllerHintOriginalStyle").toString());
            status->setProperty("controllerHintStyled", false);
            status->setProperty("controllerHintOriginalStyle", QVariant());
            status->clearMessage();
        }
    }
}

QString DesktopGamePresentation::keyboardFocusLabel() const
{
    if (m_keyboardKind == QLatin1String("command")) {
        if (m_keyboardId == QLatin1String("confirm")) return tr("Confirm");
        if (m_keyboardId == QLatin1String("cancel")) return tr("Cancel");
        if (m_keyboardId == QLatin1String("finish")) return tr("End turn");
        if (m_keyboardId == QLatin1String("controller-inspect")) return tr("Details");
        if (m_keyboardId == QLatin1String("controller-menu")) return tr("Game menu");
        if (m_keyboardId == QLatin1String("controller-add-vote")) return tr("Add target vote");
        if (m_keyboardId == QLatin1String("controller-remove-vote")) return tr("Remove target vote");
    }
    for (const auto &entries : {m_model.cards, m_model.players, m_model.skills, m_model.actions})
        for (const auto &entry : entries) if (entry.id == m_keyboardId) return entry.label;
    return m_keyboardId;
}

void DesktopGamePresentation::updateKeyboardCursor()
{
    const auto *tracker = InputModeTracker::existing();
    const bool gamepad = tracker && tracker->mode() == InputModeTracker::Mode::Gamepad;
    if ((m_controllerNavigation || gamepad) && !m_keyboardKind.isEmpty() && m_scene->mainWindow()) {
        auto *status = m_scene->mainWindow()->statusBar();
        m_keyboardStatusBar = status;
        if (!status->property("controllerHintStyled").toBool()) {
            const QString original = status->styleSheet();
            status->setProperty("controllerHintOriginalStyle", original);
            status->setProperty("controllerHintStyled", true);
            status->setStyleSheet(original + QStringLiteral("\nQStatusBar { color: #ffffff; background-color: #222222; }"));
        }
        const QString label = keyboardFocusLabel();
        const QObject *window = m_scene->mainWindow();
        if (window->property("controllerButtons").toMap().value("remote").toBool())
            status->showMessage(tr("Remote focus: %1 — OK: select; Up/Down: groups and commands; Back: cancel").arg(label));
        else status->showMessage(tr("Controller focus: %1 — %2: select; %3: confirm; %4: back")
            .arg(label, padButton(window, "south"), padButton(window, "west"), padButton(window, "east")));
    }
    QGraphicsObject *item = nullptr;
    Dashboard *dashboard = m_scene->dashboard;
    if (m_keyboardKind == QLatin1String("card")) {
        if (m_keyboardId.startsWith(QLatin1String("equip:"))) {
            const int id = m_keyboardId.mid(6).toInt();
            for (auto *equip : dashboard->equipCardItems())
                if (equip && equip->getId() == id) item = equip;
        } else {
            for (CardItem *card : dashboard->getHandCards())
                if (QString::number(card->getId()) == m_keyboardId) item = card;
        }
    } else if (m_keyboardKind == QLatin1String("player")) {
        for (auto it = m_scene->item2player.cbegin(); it != m_scene->item2player.cend(); ++it)
            if (it.value() && it.value()->objectName() == m_keyboardId) item = it.key();
        // Large rooms retain invisible canonical Photos. Outline their native
        // visible projection, while intents still update the canonical draft.
        if (m_scene->m_largeRoomOverview && m_scene->m_largeRoomOverview->isVisible())
            item = m_scene->m_largeRoomOverview->keyboardTarget(m_keyboardId);
    } else if (m_keyboardKind == QLatin1String("skill")) {
        for (auto *button : m_scene->m_skillButtons)
            if (button->objectName() == m_keyboardId) item = button;
    } else if (m_keyboardKind == QLatin1String("option")) {
        item = dashboard->m_dialogOptionItemMap.value(m_keyboardId);
    } else if (m_keyboardKind == QLatin1String("command")) {
        if (m_keyboardId == QLatin1String("confirm")) item = m_scene->ok_button;
        else if (m_keyboardId == QLatin1String("cancel")) item = m_scene->cancel_button;
        else if (m_keyboardId == QLatin1String("finish")) item = m_scene->discard_button;
    }
    if (!item || !item->isVisible()) {
        if (m_keyboardMarker) m_keyboardMarker->hide();
        return;
    }
    if (!m_keyboardMarker) {
        auto *marker = new TableKeyboardMarker;
        marker->setAcceptedMouseButtons(Qt::NoButton);
        marker->setZValue(10000);
        m_scene->addItem(marker);
        m_keyboardMarker = marker;
    }
    // Follow the item's movement/scale (hand selection, target rows and reflow).
    // QPointer clears if that item's destruction also destroys the outline.
    m_keyboardMarker->setParentItem(item);
    static_cast<TableKeyboardMarker *>(m_keyboardMarker.data())->setTvStyle(m_tvFocus);
    static_cast<TableKeyboardMarker *>(m_keyboardMarker.data())->locate(item->boundingRect());
    m_keyboardMarker->show();
}

bool DesktopGamePresentation::handleTableKey(QKeyEvent *event)
{
    const int key = event->key();
    const bool tab = key == Qt::Key_Tab || key == Qt::Key_Backtab;
    if (event->modifiers() & (Qt::AltModifier | Qt::MetaModifier | Qt::ControlModifier)) {
        if (tab) clearKeyboardCursor(); // Leave native table traversal for normal widget focus.
        return false;
    }
    const bool arrow = key == Qt::Key_Left || key == Qt::Key_Right
        || key == Qt::Key_Up || key == Qt::Key_Down;
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    if (!tab && !arrow && !enter && key != Qt::Key_Space && key != Qt::Key_Escape
        && key != Qt::Key_F2 && key != Qt::Key_Plus && key != Qt::Key_Minus) return false;
    refresh();
    if (!m_model.supported || (!m_controllerNavigation && !cardInteraction(m_model.request.type)
        && m_model.request.type != InteractionType::SkillInvoke
        && m_model.request.type != InteractionType::LuckCard
        && m_model.request.type != InteractionType::Surrender)) return false;

    struct Group { QString kind; QList<GameActionEntry> entries; };
    QList<Group> groups;
    const auto append = [&groups](const QString &kind, const QList<GameActionEntry> &entries) {
        QList<GameActionEntry> enabled;
        for (const auto &entry : entries) if (entry.enabled) enabled << entry;
        if (!enabled.isEmpty()) groups.append({kind, enabled});
    };
    if (m_controllerNavigation || m_model.actionContext == QLatin1String("skill-dialog"))
        append(QStringLiteral("option"), m_model.actions);
    append(QStringLiteral("card"), m_model.cards);
    append(QStringLiteral("player"), m_model.players);
    append(QStringLiteral("skill"), m_model.skills);
    QList<GameActionEntry> commands;
    // Boolean prompts use the existing yes/no room buttons, not an unseen option draft.
    const bool booleanPrompt = (m_client->getStatus() & Client::ClientStatusBasicMask) == Client::AskForSkillInvoke;
    if (m_model.canConfirm || (booleanPrompt && m_scene->ok_button->isEnabled()))
        commands.append({QStringLiteral("confirm"), {}, true, false, {}});
    if (m_model.canCancel) commands.append({QStringLiteral("cancel"), {}, true, false, {}});
    if (m_model.canFinish) commands.append({QStringLiteral("finish"), {}, true, false, {}});
    if (m_controllerNavigation) {
        commands.append({QStringLiteral("controller-inspect"), tr("Details"), true, false, {}});
        commands.append({QStringLiteral("controller-menu"), tr("Game menu"), true, false, {}});
        for (const auto &entry : m_model.players) {
            if (entry.id != m_controllerPlayer || entry.maxVotes <= 1) continue;
            if (entry.enabled && entry.selectedVotes < entry.maxVotes)
                commands.append({QStringLiteral("controller-add-vote"), tr("Add target vote"), true, false, {}});
            if (entry.selectedVotes > 0)
                commands.append({QStringLiteral("controller-remove-vote"), tr("Remove target vote"), true, false, {}});
        }
    }
    append(QStringLiteral("command"), commands);
    if (groups.isEmpty()) { clearKeyboardCursor(); return tab || enter; }

    int groupIndex = -1, entryIndex = -1;
    for (int g = 0; g < groups.size(); ++g) {
        if (groups.at(g).kind != m_keyboardKind) continue;
        groupIndex = g;
        for (int i = 0; i < groups.at(g).entries.size(); ++i)
            if (groups.at(g).entries.at(i).id == m_keyboardId) entryIndex = i;
    }
    if (tab || key == Qt::Key_F2 || (arrow && !m_keyboardKind.isEmpty())) {
        const bool backward = key == Qt::Key_Backtab || key == Qt::Key_Left || key == Qt::Key_Up
            || (tab && event->modifiers().testFlag(Qt::ShiftModifier));
        const int direction = backward ? -1 : 1;
        if (key == Qt::Key_F2) {
            for (int i = 0; i < groups.size(); ++i)
                if (groups.at(i).kind == QLatin1String("skill")) { groupIndex = i; entryIndex = -1; break; }
        } else if (tab) {
            groupIndex = groupIndex < 0 ? (backward ? groups.size() - 1 : 0)
                : (groupIndex + direction + groups.size()) % groups.size();
            entryIndex = -1;
        }
        if (groupIndex < 0) groupIndex = 0;
        const auto &entries = groups.at(groupIndex).entries;
        // BP targets follow the visible seat ring, while Up/Down and shoulders
        // keep the existing group navigation (including commands and votes).
        if (m_tvFocus && m_controllerNavigation && !tab
            && (key == Qt::Key_Left || key == Qt::Key_Right)
            && groups.at(groupIndex).kind == QLatin1String("player") && entryIndex >= 0) {
            QList<QPair<qreal, QString>> ring;
            QList<QPair<QPointF, QString>> anchors;
            QPointF center;
            for (const auto &entry : entries) {
                QGraphicsObject *item = nullptr;
                if (m_scene->m_largeRoomOverview && m_scene->m_largeRoomOverview->isVisible())
                    item = m_scene->m_largeRoomOverview->keyboardTarget(entry.id);
                else for (auto it = m_scene->item2player.cbegin(); it != m_scene->item2player.cend(); ++it)
                    if (it.value() && it.value()->objectName() == entry.id) item = it.key();
                if (!item || !item->isVisible()) continue;
                const QPointF anchor = item->sceneBoundingRect().center();
                anchors.append({anchor, entry.id});
                center += anchor;
            }
            if (!anchors.isEmpty()) center /= anchors.size();
            // Ribbon seats share one row and so one angle from the centre; order them by x.
            const bool row = m_scene->responsiveLayout().seatPresentation == RoomLayoutEngine::SeatPresentation::Ribbon
                && !(m_scene->m_largeRoomOverview && m_scene->m_largeRoomOverview->isVisible());
            for (const auto &anchor : anchors) {
                const QPointF delta = anchor.first - center;
                ring.append({row ? anchor.first.x() : qAtan2(-delta.x(), delta.y()), anchor.second});
            }
            std::sort(ring.begin(), ring.end());
            for (int i = 0; i < ring.size(); ++i) {
                if (ring.at(i).second != m_keyboardId) continue;
                m_keyboardId = ring.at((i + direction + ring.size()) % ring.size()).second;
                m_controllerPlayer = m_keyboardId;
                updateKeyboardCursor();
                return true;
            }
        }
        entryIndex = entryIndex < 0 ? (backward ? entries.size() - 1 : 0)
            : (entryIndex + direction + entries.size()) % entries.size();
        m_keyboardKind = groups.at(groupIndex).kind;
        m_keyboardId = entries.at(entryIndex).id;
        if (m_keyboardKind == QLatin1String("player")) m_controllerPlayer = m_keyboardId;
        updateKeyboardCursor();
        return true;
    }
    const auto submit = [this](const QString &kind, const QString &id, bool selected) {
        applyIntent(kind, id, selected, m_model.sessionGeneration, m_model.presentationRevision, m_model.requestId);
    };
    if (key == Qt::Key_Escape) {
        if (m_model.canCancel) submit(QStringLiteral("cancel"), {}, false);
        clearKeyboardCursor();
        return true;
    }
    if (enter) {
        if (booleanPrompt) m_scene->doOkButton();
        else if (m_model.canConfirm) submit(QStringLiteral("confirm"), {}, true);
        return true;
    }
    if (groupIndex < 0 || entryIndex < 0)
        return !m_keyboardKind.isEmpty(); // A disabled/removed cursor must not become a legacy cancel.
    const auto entry = groups.at(groupIndex).entries.at(entryIndex);
    if (key == Qt::Key_Space) {
        if (m_keyboardKind == QLatin1String("command")) {
            if (entry.id == QLatin1String("controller-inspect")) showControllerDetails();
            else if (entry.id == QLatin1String("controller-menu")) m_scene->showControllerMenu();
            else if (entry.id == QLatin1String("controller-add-vote")) submit(QStringLiteral("player-add-vote"), m_controllerPlayer, true);
            else if (entry.id == QLatin1String("controller-remove-vote")) submit(QStringLiteral("player-remove-vote"), m_controllerPlayer, true);
            else if (booleanPrompt && entry.id == QLatin1String("confirm")) m_scene->doOkButton();
            else submit(entry.id, {}, true);
        } else {
            const bool skill = m_keyboardKind == QLatin1String("skill");
            submit(m_keyboardKind, entry.id, !entry.selected);
            if (skill) clearKeyboardCursor(); // Tab now starts with the skill's cost/options.
        }
        updateKeyboardCursor();
        return true;
    }
    if ((key == Qt::Key_Plus || key == Qt::Key_Minus) && m_keyboardKind == QLatin1String("player")) {
        submit(key == Qt::Key_Plus ? QStringLiteral("player-add-vote") : QStringLiteral("player-remove-vote"), entry.id, true);
        updateKeyboardCursor();
        return true;
    }
    return false;
}

GameActionModel DesktopGamePresentation::currentActions()
{
    // Merely querying actions during dispatch must not create a default that
    // the same press immediately activates before it has been painted.
    const QScopedValueRollback<bool> suppressAutoFocus(m_autoFocusSuppressed, true);
    refresh();
    return m_model;
}

void DesktopGamePresentation::showControllerDetails()
{
    QString description;
    if (m_keyboardKind == QLatin1String("card")) {
        for (const auto &entry : m_model.cards) {
            if (entry.id != m_keyboardId) continue;
            const QString id = entry.id.startsWith(QLatin1String("equip:")) ? entry.id.mid(6) : entry.id;
            bool known = false;
            const int cardId = id.toInt(&known);
            const Card *card = known && cardId >= 0 ? Sanguosha->getCard(cardId) : nullptr;
            if (card) description = entry.label + '\n' + plain(card->getDescription());
        }
    } else if (m_keyboardKind == QLatin1String("skill")) {
        for (auto *button : m_scene->m_skillButtons)
            if (button->objectName() == m_keyboardId) description = plain(button->toolTip());
    }
    if (description.isEmpty()) { showSnapshot(); return; }
    if (!m_snapshot) {
        m_snapshot = new GameTextSnapshotDialog(m_scene->mainWindow());
        connect(m_snapshot, &GameTextSnapshotDialog::refreshRequested, this, &DesktopGamePresentation::showSnapshot);
    }
    m_snapshot->showSnapshot(description);
}

bool DesktopGamePresentation::handleControllerAction(ControllerAction action)
{
    const QScopedValueRollback<bool> suppressAutoFocus(m_autoFocusSuppressed, true);
    refresh();
    if (!m_model.supported) return false;
    // The existing widget projection exposes pile movement as explicit buttons.
    // Every button remains reachable with D-pad + South/East.
    if (m_model.arrangingCards) { showControls(); return true; }
    if (action == ControllerAction::Inspect) { showControllerDetails(); return true; }
    if (action == ControllerAction::Recover) { clearKeyboardCursor(); action = ControllerAction::NextGroup; }
    int key = 0;
    switch (action) {
    case ControllerAction::Up: case ControllerAction::PreviousGroup: key = Qt::Key_Backtab; break;
    case ControllerAction::Down: case ControllerAction::NextGroup: key = Qt::Key_Tab; break;
    case ControllerAction::Left: key = Qt::Key_Left; break;
    case ControllerAction::Right: key = Qt::Key_Right; break;
    case ControllerAction::Activate: key = Qt::Key_Space; break;
    case ControllerAction::Submit: key = Qt::Key_Return; break;
    case ControllerAction::Back: key = Qt::Key_Escape; break;
    case ControllerAction::PreviousPage: key = Qt::Key_Left; break;
    case ControllerAction::NextPage: key = Qt::Key_Right; break;
    default: return false;
    }
    // Recover automatically when the previous request or a dynamic skill removed
    // the stable cursor. No activation can silently become a legacy hotkey.
    if (m_keyboardKind.isEmpty() && key != Qt::Key_Escape && key != Qt::Key_Return) {
        QKeyEvent recover(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        m_controllerNavigation = true;
        handleTableKey(&recover);
        m_controllerNavigation = false;
        return true; // First press establishes visible focus without advancing past it.
    }
    const int count = action == ControllerAction::PreviousPage || action == ControllerAction::NextPage ? 10 : 1;
    m_controllerNavigation = true;
    for (int i = 0; i < count; ++i) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        handleTableKey(&event);
    }
    m_controllerNavigation = false;
    return true;
}

void DesktopGamePresentation::updateFocusLayer()
{
    const auto *tracker = InputModeTracker::existing();
    const bool gamepad = tracker && tracker->mode() == InputModeTracker::Mode::Gamepad;
    const QObject *window = m_scene->mainWindow();
    const bool remote = window && window->property("controllerButtons").toMap().value("remote").toBool();
    const bool tableVisible = !QApplication::activeModalWidget() && !QApplication::activePopupWidget()
        && m_scene->mainWindow() && m_scene->mainWindow()->isVisible();
    if ((!m_model.supported && !remote) || !tableVisible || m_model.arrangingCards) {
        if (m_legend) m_legend->hide();
        if (m_keyboardMarker) m_keyboardMarker->hide();
        return;
    }
    if (!m_keyboardKind.isEmpty()) {
        const auto contains = [this](const QList<GameActionEntry> &entries) {
            return std::any_of(entries.cbegin(), entries.cend(), [this](const GameActionEntry &entry) {
                return entry.enabled && entry.id == m_keyboardId;
            });
        };
        const bool valid = m_keyboardKind == QLatin1String("card") ? contains(m_model.cards)
            : m_keyboardKind == QLatin1String("player") ? contains(m_model.players)
            : m_keyboardKind == QLatin1String("skill") ? contains(m_model.skills)
            : m_keyboardKind == QLatin1String("option") ? contains(m_model.actions)
            : m_keyboardKind == QLatin1String("command") && (
                (m_keyboardId == QLatin1String("confirm") && m_model.canConfirm)
                || (m_keyboardId == QLatin1String("cancel") && m_model.canCancel)
                || (m_keyboardId == QLatin1String("finish") && m_model.canFinish)
                || m_keyboardId.startsWith(QLatin1String("controller-")));
        if (!valid) clearKeyboardCursor();
    }
    if (gamepad && !m_autoFocusSuppressed && m_keyboardKind.isEmpty()
        && m_autoFocusRequest != m_model.requestId) {
        const auto choose = [this](const QString &kind, const QList<GameActionEntry> &entries) {
            for (const auto &entry : entries) {
                if (!entry.enabled) continue;
                m_keyboardKind = kind;
                m_keyboardId = entry.id;
                return true;
            }
            return false;
        };
        bool chosen = false;
        if (m_model.actionContext == QLatin1String("skill-dialog"))
            chosen = choose(QStringLiteral("option"), m_model.actions);
        if (!chosen) chosen = choose(QStringLiteral("card"), m_model.cards);
        if (!chosen) chosen = choose(QStringLiteral("player"), m_model.players);
        if (!chosen) chosen = choose(QStringLiteral("option"), m_model.actions);
        if (!chosen) chosen = choose(QStringLiteral("skill"), m_model.skills);
        if (!chosen && m_model.canConfirm) {
            m_keyboardKind = QStringLiteral("command");
            m_keyboardId = QStringLiteral("confirm");
        }
        if (!m_keyboardKind.isEmpty()) m_autoFocusRequest = m_model.requestId;
    }
    updateKeyboardCursor();
    // The TV legend belongs to BP only; native controller hints remain available.
    if (!m_tvFocus) {
        if (m_legend) m_legend->hide();
        return;
    }
    const bool keyboard = !remote && tracker && tracker->mode() == InputModeTracker::Mode::Keyboard;
    QList<TableButtonLegend::Entry> entries;
    if (remote) {
        // Every operation is in the existing command group; don't advertise pad
        // face/shoulder buttons that a five-way TV remote does not have.
        if (m_model.supported) {
            entries.append({QStringLiteral("← / →"), tr("Move")});
            entries.append({QStringLiteral("↑ / ↓"), tr("Cards / targets / skills / commands")});
            // Commands without a native table button still have a visible,
            // localized focus destination in the same table legend.
            entries.append({tr("OK"), m_keyboardKind == QLatin1String("command") ? keyboardFocusLabel() : tr("Select")});
            entries.append({tr("Back"), tr("Cancel")});
        } else {
            entries.append({QStringLiteral("↑ / OK"), tr("Game menu")});
        }
    } else {
    entries.append({keyboard ? QStringLiteral("← / →") : tr("D-pad"), tr("Move")});
    if (!m_model.cards.isEmpty() || !m_model.players.isEmpty() || !m_model.actions.isEmpty() || !m_model.skills.isEmpty())
        entries.append({keyboard ? QStringLiteral("Space") : padButton(window, "south"), tr("Select")});
    if (m_model.canConfirm)
        entries.append({keyboard ? QStringLiteral("Enter") : padButton(window, "west"), tr("Confirm")});
    if (m_model.canCancel)
        entries.append({keyboard ? QStringLiteral("Esc") : padButton(window, "east"), tr("Cancel")});
    if (!keyboard) entries.append({padButton(window, "north"), tr("Details")});
    entries.append({keyboard ? QStringLiteral("Tab") : padButton(window, "shoulders"), tr("Switch group")});
    if (!keyboard) entries.append({padButton(window, "menu"), tr("Game menu")});
    }
    if (!m_legend) {
        auto *legend = new TableButtonLegend;
        legend->setZValue(10001);
        m_scene->addItem(legend);
        m_legend = legend;
    }
    m_legend->setEntries(entries);
    const QRectF size = m_legend->boundingRect();
    const auto &layout = m_scene->responsiveLayout();
    if (layout.valid && layout.profile == RoomLayoutEngine::Profile::TenFoot
        && layout.hintRect.isValid()) {
        // Ten-foot rooms reserve a strip under the seat row for the legend; the
        // table (pile, prompt, centred boxes) is laid out below it, never under it.
        const QRectF strip = layout.hintRect;
        const qreal scale = qMin(qreal(1), qMax(qreal(0.1), qMin(
            (strip.width() - 16.0) / qMax(qreal(1), size.width()),
            strip.height() / qMax(qreal(1), size.height()))));
        m_legend->setScale(scale);
        m_legend->setPos(strip.center().x() - size.width() * scale / 2.0,
                         strip.center().y() - size.height() * scale / 2.0);
        m_legend->show();
        return;
    }
    const QRectF scene = m_scene->sceneRect();
    qreal bottom = scene.bottom() - 8;
    if (m_scene->dashboard && m_scene->dashboard->isVisible())
        bottom = qMin(bottom, m_scene->dashboard->sceneBoundingRect().top() - 24);
    // Long localized legends fit the current table width, including small windows.
    const qreal scale = qMin(qreal(1), qMax(qreal(0.1), (scene.width() - 16) / qMax(qreal(1), size.width())));
    m_legend->setScale(scale);
    m_legend->setPos(scene.center().x() - size.width() * scale / 2, bottom - size.height() * scale);
    m_legend->show();
}

void DesktopGamePresentation::setLiveConsumer(QObject *consumer, bool live)
{
    if (!consumer) return;
    if (live) {
        if (m_liveConsumers.contains(consumer)) return;
        const auto connection = connect(consumer, &QObject::destroyed, this, [this, consumer]() {
            m_liveConsumers.remove(consumer);
            if (m_liveConsumers.isEmpty()) m_forcePresentation = false;
        });
        m_liveConsumers.insert(consumer, connection);
        m_forcePresentation = true;
        requestRefresh();
        return;
    }
    const auto it = m_liveConsumers.find(consumer);
    if (it == m_liveConsumers.end()) return;
    disconnect(it.value());
    m_liveConsumers.erase(it);
    if (m_liveConsumers.isEmpty()) m_forcePresentation = false;
}

void DesktopGamePresentation::requestRefresh()
{
    m_viewDirty = true;
    if (!m_liveConsumers.isEmpty()) m_forcePresentation = true;
    scheduleRefresh();
}

void DesktopGamePresentation::submitIntent(const QString &kind, const QString &id, bool selected,
                                          quint64 generation, quint64 revision, quint64 requestId)
{
    QTimer::singleShot(0, this, [this, kind, id, selected, generation, revision, requestId]() {
        // A checkable widget may have toggled locally before an old press is
        // rejected. Publish the authoritative draft even if its revision is unchanged.
        if (!m_liveConsumers.isEmpty()) m_forcePresentation = true;
        applyIntent(kind, id, selected, generation, revision, requestId);
    });
}

void DesktopGamePresentation::syncBigPictureMode()
{
    m_tvFocus = qsanBigPictureModeActive();
    if (!m_tvFocus && m_legend) m_legend->hide();
    updateKeyboardCursor();
    refresh();
}

void DesktopGamePresentation::scheduleRefresh()
{
    const auto *tracker = InputModeTracker::existing();
    const bool focusLayer = m_tvFocus || (tracker && tracker->mode() == InputModeTracker::Mode::Gamepad);
    if ((m_liveConsumers.isEmpty() && (!m_panel || !m_panel->isVisible()) && !focusLayer) || m_refreshPending) return;
    m_refreshPending = true;
    QTimer::singleShot(0, this, [this]() {
        m_refreshPending = false;
        refresh();
    });
}

QString DesktopGamePresentation::playerLabel(const QString &name) const
{
    if (!m_client) return name;
    const auto data = m_client->interactionCore()->state()->player(name);
    const QString general = data.value(QStringLiteral("general")).toString();
    const QString screen = data.value(QStringLiteral("screen_name"), name).toString();
    return plain(general.isEmpty() ? screen : Sanguosha->translate(general) + QStringLiteral("（") + screen + QStringLiteral("）"));
}

QString DesktopGamePresentation::cardLabel(int id) const
{
    const Card *card = Sanguosha ? Sanguosha->getCard(id) : nullptr;
    if (!card) return tr("Unknown card");
    return plain(tr("%1, %2 %3, ID %4").arg(Sanguosha->translate(card->objectName()),
        Sanguosha->translate(card->getSuitString()), card->getNumberString()).arg(id));
}

QAbstractButton *DesktopGamePresentation::optionButton(const QString &id) const
{
    if (!m_scene->m_choiceDialog) return nullptr;
    const auto buttons = m_scene->m_choiceDialog->findChildren<QAbstractButton *>();
    for (QAbstractButton *button : buttons)
        if (button->objectName() == id) return button;
    return nullptr;
}

GameActionModel DesktopGamePresentation::actionModel() const
{
    GameActionModel model;
    if (!m_client || !m_scene->dashboard) {
        model.unsupportedReason = tr("No game connection is active.");
        return model;
    }
    ClientCore *core = m_client->interactionCore();
    auto *session = m_client->liveSession();
    model.sessionGeneration = session ? session->generation() : 0;
    model.requestId = core->activeRequestId();
#ifdef Q_OS_ANDROID
    if (QGuiApplication::applicationState() != Qt::ApplicationActive) {
        model.unsupportedReason = tr("Return to the game before taking an action.");
        return model;
    }
#endif
    if (m_client->getReplayer()) {
        model.unsupportedReason = tr("Replays only support viewing the game state.");
        return model;
    }
    if (!session || !session->isActive() || session->isStateSyncActive()) {
        model.unsupportedReason = tr("Connection or state synchronization is not complete.");
        return model;
    }
    if (!core->hasActiveRequest()) {
        model.unsupportedReason = tr("No action currently needs a response.");
        return model;
    }
    const auto &request = core->activeRequest();
    model.request = request;
    model.prompt = plain(m_client->getPromptDoc()->toPlainText());
    if (model.prompt.isEmpty()) model.prompt = plain(request.prompt);
    model.minSelection = request.minSelection();
    model.maxSelection = request.maxSelection();
    if (request.isExpired(core->now())) {
        model.unsupportedReason = tr("This action has timed out.");
        return model;
    }
    if (cardInteraction(request.type) && m_scene->m_presentedDialog != nullptr) {
        Dashboard *dashboard = m_scene->dashboard;
        model.actionContext = QStringLiteral("skill-dialog");
        model.supported = true;
        model.prompt += tr("\nSkill options: %1").arg(plain(Sanguosha->translate(m_scene->m_presentedDialog->objectName())));
        // These are the same options and selection that the graphics presenter
        // prepared; confirming still calls applyPresentedDialogOption().
        for (QGraphicsObject *item : dashboard->m_dialogOptionItems) {
            const QString id = dashboard->m_dialogOptionItemMap.key(item);
            const bool enabled = item->isEnabled() && m_scene->isPresentedDialogOptionEnabled(id);
            model.actions.append({id, plain(Sanguosha->translate(id)), enabled,
                dashboard->selectedDialogOption() == id, enabled ? QString() : tr("This skill option is currently unavailable")});
        }
        model.canConfirm = m_scene->ok_button->isEnabled()
            && m_scene->isPresentedDialogOptionEnabled(dashboard->selectedDialogOption());
        model.canCancel = m_scene->cancel_button->isEnabled(); // Cancel this local skill choice, not the request.
        if (std::none_of(model.actions.cbegin(), model.actions.cend(), [](const GameActionEntry &entry) { return entry.enabled; }))
            model.unsupportedReason = tr("This skill has no available options. Cancel the skill selection.");
        return model;
    }
    const int status = m_client->getStatus() & Client::ClientStatusBasicMask;
    if (const auto *gongxin = request.payloadAs<GongxinInteractionPayload>()) {
        CardContainer *box = m_scene->card_container;
        QList<int> actual;
        for (CardItem *item : box->getItems()) actual << item->getId();
        QList<int> expected = gongxin->visibleCards;
        std::sort(actual.begin(), actual.end());
        std::sort(expected.begin(), expected.end());
        if (status != Client::AskForGongxin || !box->isVisible() || !box->gongxinActive() || actual != expected) {
            model.unsupportedReason = tr("Gongxin cards are still synchronizing. Please wait.");
            return model;
        }
        model.supported = true;
        model.actionContext = QStringLiteral("gongxin");
        model.minSelection = 0;
        model.maxSelection = gongxin->allowHeartOperation ? 1 : 0;
        QStringList visibleLabels;
        for (CardItem *item : box->getItems()) {
            const int id = item->getId();
            // The request's disclosed set is the authority, never target->getHandcards().
            const QString label = id >= 0 ? cardLabel(id) : tr("Unknown card");
            visibleLabels << label;
            const bool enabled = id >= 0 && gongxin->allowHeartOperation
                && gongxin->selectableCards.contains(id) && item->isEnabled();
            const bool selected = enabled && box->selectedGongxinCard() == id;
            model.cards.append({id >= 0 ? QString::number(id) : QStringLiteral("unknown:%1").arg(model.cards.size()),
                label, enabled, selected, enabled ? QString() : tr("View only")});
            model.canConfirm |= selected;
        }
        // Empty Gongxin is an explicit acknowledgement/no-operation response,
        // distinct from a Cancel. Inspection must remain confirmable when mandatory.
        model.canConfirm |= box->selectedGongxinCard() < 0;
        model.canCancel = request.cancelable;
        model.prompt = tr("Gongxin: %1\nRevealed cards: %2\n%3")
            .arg(playerLabel(gongxin->targetPlayer), visibleLabels.join(QStringLiteral("、")),
                gongxin->allowHeartOperation ? tr("Select an available card and confirm. Confirm without a selection to take no action.")
                                            : tr("This request is view only. Confirm to finish viewing."));
        return model;
    }
    if (const auto *trigger = request.payloadAs<TriggerOrderInteractionPayload>()) {
        ChooseTriggerOrderBox *box = m_scene->m_chooseTriggerOrderBox;
        if (status != Client::AskForTriggerOrder || !box->isVisible()) {
            model.unsupportedReason = tr("Skill trigger order is still synchronizing. Please wait.");
            return model;
        }
        QStringList expected;
        for (const auto &option : trigger->options) expected << option.responseValue;
        const auto options = box->keyboardOptions();
        QStringList actual;
        for (const auto &option : options) {
            actual << option.id;
        }
        expected.removeDuplicates();
        actual.removeDuplicates();
        expected.sort();
        actual.sort();
        if (actual != expected) {
            model.unsupportedReason = tr("Skill trigger options do not match the current request. Please wait.");
            return model;
        }
        model.supported = true;
        model.actionContext = QStringLiteral("trigger-order");
        model.minSelection = model.maxSelection = 1;
        for (const auto &option : options) {
            model.actions.append({option.id, plain(option.label), option.enabled, option.selected, {}});
            model.canConfirm |= option.enabled && option.selected;
        }
        model.canCancel = request.cancelable && box->canCancelChoice();
        model.prompt = tr("Select the next skill to invoke, then confirm.")
            + (model.canCancel ? tr(" You may cancel this invocation.") : tr(" A selection is required; cancellation is not allowed."));
        if (model.actions.isEmpty() && !model.canCancel)
            model.unsupportedReason = tr("No trigger options are available. Waiting for a request update.");
        return model;
    }
    if (const auto *order = request.payloadAs<RearrangeCardsInteractionPayload>()) {
        GuanxingBox *box = m_scene->m_guanxingBox;
        if (request.type != InteractionType::SkillGuanxing || status != Client::AskForGuanxing
            || order->mirrored || !box->editable()) {
            model.unsupportedReason = tr("The current Guanxing piles cannot be edited.");
            return model;
        }
        const QList<int> top = box->topCards(), bottom = box->bottomCards();
        QList<int> actual = top + bottom, expected = order->cardIds;
        std::sort(actual.begin(), actual.end());
        std::sort(expected.begin(), expected.end());
        if (actual != expected) {
            model.unsupportedReason = tr("Guanxing piles are still synchronizing. Please wait.");
            return model;
        }
        model.supported = true;
        model.arrangingCards = true;
        model.actionContext = QStringLiteral("rearrangement");
        model.canMoveToTop = order->mode != RearrangementMode::DownOnly;
        model.canMoveToBottom = order->mode != RearrangementMode::UpOnly;
        for (int i = 0; i < top.size(); ++i)
            model.topCards.append({QString::number(top.at(i)), tr("%1. %2").arg(i + 1).arg(cardLabel(top.at(i))), true, false, {}});
        for (int i = 0; i < bottom.size(); ++i)
            model.bottomCards.append({QString::number(bottom.at(i)), tr("%1. %2").arg(i + 1).arg(cardLabel(bottom.at(i))), true, false, {}});
        model.canConfirm = m_scene->ok_button->isEnabled()
            && top.size() >= order->minTop && top.size() <= order->maxTop
            && bottom.size() >= order->minBottom && bottom.size() <= order->maxBottom
            && (model.canMoveToTop || top.isEmpty()) && (model.canMoveToBottom || bottom.isEmpty());
        model.prompt += tr("\nTop: %1 cards (%2–%3); bottom: %4 cards (%5–%6). Select a card and use the move buttons to arrange it.")
            .arg(top.size()).arg(order->minTop).arg(order->maxTop)
            .arg(bottom.size()).arg(order->minBottom).arg(order->maxBottom);
        if (!model.canConfirm) model.unsupportedReason = tr("Adjust the pile sizes to the allowed range before confirming.");
        return model;
    }
    if (const auto *options = request.payloadAs<OptionInteractionPayload>()) {
        if (request.type == InteractionType::ChooseGeneral && !options->generalCandidates.isEmpty()) {
            ChooseGeneralBox *box = m_scene->m_chooseGeneralBox;
            model.supported = status == Client::ExecDialog && box && box->isVisible();
            model.actionContext = QStringLiteral("hegemony-generals");
            if (!model.supported) return model;
            const QStringList selected = box->selectedGenerals();
            for (const QString &name : box->candidateNames()) {
                const int seat = selected.indexOf(name);
                const QString nameLabel = plain(Sanguosha->translate(name));
                const QString label = seat == 0 ? tr("Head: %1").arg(nameLabel)
                    : seat == 1 ? tr("Deputy: %1").arg(nameLabel) : nameLabel;
                model.actions.append({name, label, box->choiceEnabled(name), seat >= 0, {}});
            }
            if (box->freeChooseEnabled()) {
                model.actions.append({QStringLiteral("hegemony-free-head"), tr("Free choose head..."), true, false, {}});
                model.actions.append({QStringLiteral("hegemony-free-deputy"), tr("Free choose deputy..."),
                                      !selected.isEmpty(), false, {}});
            }
            model.canConfirm = box->canConfirm();
            model.canCancel = !selected.isEmpty(); // Clears the local draft, never declines this mandatory request.
            model.prompt = tr("Choose a head, then a deputy. Uncheck a general to reselect; Cancel clears the selection.");
            return model;
        }
        const bool booleanPrompt = status == Client::AskForSkillInvoke;
        const bool choiceVisible = status == Client::ExecDialog && m_scene->m_choiceDialog
            && m_scene->m_choiceDialog->isVisible();
        bool usable = booleanPrompt;
        for (const auto &option : options->options) {
            auto *button = optionButton(option.value);
            usable |= choiceVisible && button != nullptr;
            const bool enabled = option.enabled && (booleanPrompt || (choiceVisible && button && button->isEnabled()));
            const QString label = button ? plain(button->text()) : plain(
                option.value == QLatin1String("yes") ? tr("Yes") : option.value == QLatin1String("no")
                    ? tr("No") : Sanguosha->translate(option.label.isEmpty() ? option.value : option.label));
            model.actions.append({option.value, label, enabled, option.value == m_option,
                enabled ? QString() : tr("This option is currently unavailable")});
            model.canConfirm |= enabled && option.value == m_option;
        }
        model.supported = usable;
        model.canCancel = request.cancelable && (booleanPrompt
            ? m_scene->cancel_button->isEnabled() : choiceVisible);
        if (!usable) model.unsupportedReason = tr("This option requires a dedicated interface. Use the original window.");
        return model;
    }
    if (!cardInteraction(request.type)) {
        model.unsupportedReason = tr("This action (%1) requires a dedicated interface. Use the original window.")
            .arg(interactionTypeName(request.type));
        return model;
    }
    model.supported = true;
    Dashboard *dashboard = m_scene->dashboard;
    model.canConfirm = m_scene->ok_button->isEnabled();
    model.canCancel = m_scene->cancel_button->isEnabled()
        && (request.cancelable || status == Client::Playing);
    model.canFinish = request.type == InteractionType::PlayCard && m_scene->discard_button->isEnabled();
    if (const auto *distribution = request.payloadAs<YijiInteractionPayload>()) {
        if (status != Client::AskForYiji) {
            model.supported = false;
            model.unsupportedReason = tr("Distribution options are still synchronizing. Please wait.");
            return model;
        }
        const Card *pending = dashboard->pendingCard();
        const int count = pending ? pending->getSubcards().size() : 0;
        model.canConfirm = model.canConfirm && count >= distribution->minCards
            && count <= distribution->maxCards && m_scene->selected_targets.size() == 1;
        model.prompt += tr("\nDistribution: %1 selected, %2–%3 allowed, %4 remaining. Select one recipient and confirm.")
            .arg(count).arg(distribution->minCards).arg(distribution->maxCards).arg(distribution->remainingCount);
    }
    // Eligibility and the selection draft remain exactly the ones used by the
    // graphical table, including view-as, equip and expanded-pile candidates.
    QList<int> selectedCardOrder;
    for (const auto *pending : dashboard->pendings) selectedCardOrder << pending->getId();
    const auto orderedCardLabel = [&selectedCardOrder](int id, const QString &label) {
        const int index = selectedCardOrder.indexOf(id);
        return selectedCardOrder.size() > 1 && index >= 0
            ? tr("Selected #%1: %2").arg(index + 1).arg(label) : label;
    };
    if (request.type != InteractionType::ChoosePlayer) {
        for (CardItem *item : dashboard->getHandCards()) {
            if (item->getId() < 0) continue;
            const bool enabled = item->isEnabled() || item->isSelected();
            model.cards.append({QString::number(item->getId()), orderedCardLabel(item->getId(), cardLabel(item->getId())),
                enabled, item->isSelected(), enabled ? QString() : tr("This card cannot currently be selected")});
        }
        for (CardItem *item : dashboard->equipCardItems()) {
            if (!item) continue;
            const bool enabled = item->isMarkable() || item->isMarked();
            model.cards.append({QStringLiteral("equip:") + QString::number(item->getId()),
                orderedCardLabel(item->getId(), tr("Equipment: %1").arg(cardLabel(item->getId()))), enabled, item->isMarked(),
                enabled ? QString() : tr("This equipment cannot currently be selected")});
        }
    }
    for (PlayerCardContainer *item : m_scene->item2player.keys()) {
        const auto *player = m_scene->item2player.value(item);
        if (!player) continue;
        const bool enabled = item->isSelected()
            || (item->isEnabled() && item->flags().testFlag(QGraphicsItem::ItemIsSelectable));
        GameActionEntry entry{player->objectName(), playerLabel(player->objectName()),
            enabled, item->isSelected(), enabled ? QString() : tr("This player cannot currently be selected")};
        const int selectionIndex = m_scene->selected_targets.indexOf(player);
        if (selectionIndex >= 0 && m_scene->selected_targets.size() > 1)
            entry.label = tr("Selected #%1: %2").arg(selectionIndex + 1).arg(entry.label);
        // Dead Hulao players reuse getVotes() for their reform countdown.
        entry.selectedVotes = item->isSelected() ? qMax(item->getVotes(), 1) : 0;
        entry.maxVotes = item->maxVotes();
        if (dashboard->getSelected())
            entry.targetTip = m_scene->targetTipFor(player, enabled);
        model.players.append(entry);
    }
    // Stable seat order, independent of the QMap's graphics-object addresses.
    const QStringList seats = core->state()->playerNames();
    QHash<QString, int> seatIndex;
    for (int i = 0; i < seats.size(); ++i) seatIndex.insert(seats.at(i), i);
    std::stable_sort(model.players.begin(), model.players.end(), [&seatIndex](const GameActionEntry &a, const GameActionEntry &b) {
        return seatIndex.value(a.id, -1) < seatIndex.value(b.id, -1);
    });
    for (QSanSkillButton *button : m_scene->m_skillButtons) {
        if ((!button->getViewAsSkill() && !button->preshowEnabled()
            && !(button->getSkill() && button->getSkill()->inherits("AnytimeSkill")))
            || !button->isVisibleTo(m_scene->dashboard)) continue;
        const bool dialogNeeded = button->property("gamePresentationNeedsDialog").toBool()
            || button->getSkill()->getDialogInfo().isValid();
        const bool enabled = button->isEnabled();
        QString label = plain(Sanguosha->translate(button->getSkill()->objectName()));
        if (dialogNeeded) label += tr(" (options)");
        model.skills.append({button->objectName(), label, enabled, button->isDown(),
            enabled ? QString() : tr("This skill cannot currently be invoked")});
    }
    return model;
}

void DesktopGamePresentation::refresh()
{
    if (!m_client) return;
    // STATE_SYNC publishes only after the entire snapshot (including the legacy
    // view callbacks) has arrived. Keep dirty work pending until its end signal.
    if (m_client->isPresentationStateSyncActive()) return;
    const auto *session = m_client->liveSession();
    const quint64 generation = session ? session->generation() : 0;
    const quint64 request = m_client->interactionCore()->activeRequestId();
    if (request != m_draftRequest || generation != m_draftGeneration) {
        if (generation != m_draftGeneration) m_autoFocusRequest = 0;
        clearKeyboardCursor();
        m_option.clear();
        m_draftRequest = request;
        m_draftGeneration = generation;
        m_viewDirty = true;
    }
    GameActionModel next = actionModel();
    const QJsonObject actions = next.toJson();
    const QString prompt = next.prompt.isEmpty() ? plain(m_client->getPromptDoc()->toPlainText()) : next.prompt;
    const bool changed = actions != m_lastActions || prompt != m_lastPrompt || m_stateDirty || m_revision == 0;
    m_viewDirty = m_viewDirty || m_stateDirty;
    m_stateDirty = false;
    m_lastActions = actions;
    m_lastPrompt = prompt;
    if (changed) ++m_revision;
    next.presentationRevision = m_revision;
    m_model = next;
    // State changes can alter a tip without changing the current selection.
    // Project the same model to native portraits; omitted targets clear stale tips.
    QHash<QString, QString> targetTips;
    for (const GameActionEntry &entry : m_model.players) targetTips.insert(entry.id, entry.targetTip);
    for (Photo *photo : m_scene->photos)
        photo->setTargetTip(photo->getPlayer() ? targetTips.value(photo->getPlayer()->objectName()) : QString());
    if (m_panel && (changed || m_panel->isVisible())) m_panel->setModel(m_model);
    if (!m_liveConsumers.isEmpty()) {
        const auto *operating = m_scene->getDashboardPlayer();
        const QString operatingName = operating ? operating->objectName() : m_client->interactionCore()->state()->selfName();
        const bool rebuild = m_viewDirty || m_cachedView.operatingPlayer != operatingName;
        if (rebuild) {
            m_cachedView = viewState();
            m_viewDirty = false;
        }
        // Draft-only changes carry a fresh request fence and prompt, while the
        // recipient-scoped player/event projection remains reusable.
        m_cachedView.presentationRevision = m_revision;
        m_cachedView.requestId = request;
        m_cachedView.prompt = prompt;
        if (m_forcePresentation || rebuild || m_revision != m_lastPublishedRevision) {
            m_lastPublishedRevision = m_revision;
            m_forcePresentation = false;
            emit presentationChanged(m_cachedView, m_model);
        }
    }
    updateFocusLayer();
}

GameViewState DesktopGamePresentation::viewState() const
{
    if (!m_client) { GameViewState empty; empty.ready = false; return empty; }
    const ClientCore *core = m_client->interactionCore();
    GameViewFormatOptions options;
    const auto *operating = m_scene->getDashboardPlayer();
    options.operatingPlayer = operating ? operating->objectName() : core->state()->selfName();
    options.authorizedHandPlayers << core->state()->selfName();
    const ClientPlayer *recipient = m_client->getPlayer(core->state()->selfName());
    if (operating && recipient && recipient->canSeeHandcard(operating))
        options.authorizedHandPlayers << operating->objectName();
    options.translate = [](const QString &key) { return Sanguosha->translate(key); };
    options.cardLabel = [this](int id) { return cardLabel(id); };
    options.playerLabel = [this](const QString &id) { return playerLabel(id); };
    options.phaseLabel = [](const QString &phase) {
        // State uses enum names (NotActive/Play); the shared locale uses lowercase keys.
        const QString normalized = phase.toLower();
        if (normalized.isEmpty() || normalized == QLatin1String("phasenone")) return tr("None");
        const QString key = normalized == QLatin1String("notactive") ? QStringLiteral("tui_name_not_active")
            : normalized == QLatin1String("roundstart") ? QStringLiteral("tui_name_round_start")
            : QStringLiteral("tui_name_phase_") + normalized;
        const QString label = Sanguosha->translate(key);
        return plain(label == key ? phase : label);
    };
    options.distanceLabel = [this](const QString &from, const QString &to) {
        const auto *source = m_client->getPlayer(from);
        const auto *target = m_client->getPlayer(to);
        return source && target && source->isAlive() && target->isAlive()
            ? QString::number(source->distanceTo(target)) : QString();
    };
    const auto *session = m_client->liveSession();
    options.stateReady = !m_client->isPresentationStateSyncActive() && (!session || session->isActive());
    auto result = GameViewState::fromState(*core->state(), core->hasActiveRequest() ? &core->activeRequest() : nullptr,
        session ? session->generation() : 0, m_revision, options);
    // The desktop already expands translated prompts with skill-specific context.
    result.prompt = m_model.prompt.isEmpty() ? plain(m_client->getPromptDoc()->toPlainText()) : m_model.prompt;
    return result;
}

void DesktopGamePresentation::showSnapshot()
{
    m_stateDirty = true;
    refresh();
    if (!m_snapshot) {
        m_snapshot = new GameTextSnapshotDialog(m_scene->mainWindow());
        connect(m_snapshot, &GameTextSnapshotDialog::refreshRequested, this, &DesktopGamePresentation::showSnapshot);
    }
    const GameViewState view = viewState();
    QString text = view.ready ? view.toPlainText() : tr("Connection or state synchronization is not complete. Refresh later.");
    if (view.ready) {
        QStringList actions;
        for (const auto &action : m_model.actions) if (action.enabled) actions << action.label;
        for (const auto &skill : m_model.skills) if (skill.enabled) actions << skill.label;
        if (m_model.canConfirm) actions << tr("Confirm");
        if (m_model.canCancel) actions << tr("Cancel selection or response");
        if (m_model.canFinish) actions << tr("Finish play phase");
        text += tr("\nAvailable actions: %1").arg(actions.isEmpty() ? tr("None") : actions.join(QStringLiteral("、")));
        if (!m_model.unsupportedReason.isEmpty()) text += QLatin1Char('\n') + m_model.unsupportedReason;
        m_events.synchronize(*m_client->interactionCore()->state(), view.sessionGeneration);
        const auto recent = m_events.events();
        if (!recent.isEmpty()) {
            text += tr("\nRecent events:");
            for (int i = qMax(0, int(recent.size()) - 10); i < recent.size(); ++i)
                text += QLatin1Char('\n') + plain(recent.at(i).text);
        }
    }
    m_snapshot->showSnapshot(text);
}

void DesktopGamePresentation::showControls()
{
    if (!m_panel) {
        m_panel = new GameControlPanel(m_scene->mainWindow());
        connect(m_panel, &GameControlPanel::intentRequested, this, &DesktopGamePresentation::applyIntent,
                Qt::QueuedConnection);
        connect(m_panel, &GameControlPanel::managedRewindRequested, this, [this](const QString &operation) {
            if (!m_client)
                return;
            if (operation == QLatin1String("start"))
                m_client->requestManagedRewindGameStart();
            else if (operation == QLatin1String("cancel"))
                m_client->requestManagedRewindCancel();
            else
                m_client->requestManagedRewind(operation);
        });
    }
    refresh();
    m_panel->setModel(m_model);
    refreshManagedRewindControls();
    m_panel->openPanel();
}

void DesktopGamePresentation::refreshManagedRewindControls()
{
    if (!m_panel)
        return;
    if (!m_client || m_client->getReplayer()) {
        m_panel->setManagedRewindState(tr("Managed rewind is not available while viewing a replay."), false, false);
        return;
    }
    m_panel->setManagedRewindState(m_client->managedRewindStatusText(),
                                   m_client->canRequestManagedRewind(),
                                   m_client->canRequestManagedRewindCancel(),
                                   m_client->canStartManagedRewindGame());
}

void DesktopGamePresentation::applyIntent(const QString &kind, const QString &id, bool selected,
                                         quint64 generation, quint64 revision, quint64 requestId)
{
    if (!m_client || m_client->isPresentationStateSyncActive()) return;
    // Re-project immediately before dispatch. An input from an old UI frame may
    // never reach the legacy click handlers, which do not carry request identity.
    refresh();
    if (!m_model.supported || !m_model.isCurrentFor(generation, revision, requestId) || !m_client) return;
    const auto enabledEntry = [&id](const QList<GameActionEntry> &entries) {
        for (const auto &entry : entries) if (entry.id == id) return entry.enabled;
        return false;
    };
    Dashboard *dashboard = m_scene->dashboard;
    if (kind.startsWith(QLatin1String("order-")) && m_model.arrangingCards
        && (enabledEntry(m_model.topCards) || enabledEntry(m_model.bottomCards))) {
        GuanxingBox *box = m_scene->m_guanxingBox;
        const int cardId = id.toInt();
        const auto top = box->topCards(), bottom = box->bottomCards();
        const bool inBottom = bottom.contains(cardId);
        const int index = (inBottom ? bottom : top).indexOf(cardId);
        if (kind == QLatin1String("order-earlier")) box->moveCard(cardId, inBottom, index - 1);
        else if (kind == QLatin1String("order-later")) box->moveCard(cardId, inBottom, index + 1);
        else if (kind == QLatin1String("order-top") && inBottom && m_model.canMoveToTop)
            box->moveCard(cardId, false, top.size());
        else if (kind == QLatin1String("order-bottom") && !inBottom && m_model.canMoveToBottom)
            box->moveCard(cardId, true, bottom.size());
    } else if (kind == QLatin1String("option") && enabledEntry(m_model.actions)) {
        if (m_model.actionContext == QLatin1String("hegemony-generals")) {
            if (id == QLatin1String("hegemony-free-head")) m_scene->m_chooseGeneralBox->freeChoose(0);
            else if (id == QLatin1String("hegemony-free-deputy")) m_scene->m_chooseGeneralBox->freeChoose(1);
            else m_scene->m_chooseGeneralBox->selectGeneral(id, selected);
        } else if (m_model.actionContext == QLatin1String("skill-dialog")) {
            if ((dashboard->selectedDialogOption() == id) != selected) dashboard->_onDialogOptionClicked(id);
        } else if (m_model.actionContext == QLatin1String("trigger-order")) {
            m_scene->m_chooseTriggerOrderBox->selectChoice(id, selected);
        } else m_option = selected ? id : QString();
    } else if (kind == QLatin1String("card") && enabledEntry(m_model.cards)) {
        if (m_model.actionContext == QLatin1String("gongxin")) {
            m_scene->card_container->selectGongxinCard(id.toInt(), selected);
        } else if (id.startsWith(QLatin1String("equip:"))) {
            const int cardId = id.mid(6).toInt();
            for (CardItem *item : dashboard->equipCardItems()) {
                if (item && item->getId() == cardId && item->isMarked() != selected) item->mark(selected);
            }
        } else {
            for (CardItem *item : dashboard->getHandCards())
                if (item->getId() == id.toInt() && item->isSelected() != selected) {
                    item->clickItem();
                    item->goBack(true);
                    break;
                }
        }
    } else if (kind == QLatin1String("player") && enabledEntry(m_model.players)) {
        for (PlayerCardContainer *item : m_scene->item2player.keys())
            if (m_scene->item2player.value(item)->objectName() == id) item->setSelected(selected);
    } else if (kind == QLatin1String("player-add-vote")
               || kind == QLatin1String("player-remove-vote")) {
        const bool addVote = kind == QLatin1String("player-add-vote");
        for (PlayerCardContainer *item : m_scene->item2player.keys()) {
            const ClientPlayer *player = m_scene->item2player.value(item);
            if (!player || player->objectName() != id) continue;
            const GameActionEntry *entry = nullptr;
            for (const GameActionEntry &candidate : m_model.players)
                if (candidate.id == id) { entry = &candidate; break; }
            if (!entry) break;
            if ((addVote && entry->enabled && entry->selectedVotes < entry->maxVotes)
                || (!addVote && entry->selected && entry->selectedVotes > 0))
                item->changeVotes(addVote ? 1 : -1);
            break;
        }
    } else if (kind == QLatin1String("skill") && enabledEntry(m_model.skills)) {
        for (QSanSkillButton *button : m_scene->m_skillButtons)
            if (button->objectName() == id && button->isDown() != selected) { button->click(); break; }
    } else if (kind == QLatin1String("confirm") && m_model.canConfirm) {
        if (m_model.actionContext == QLatin1String("hegemony-generals")) m_scene->m_chooseGeneralBox->reply();
        else if (m_model.actionContext == QLatin1String("skill-dialog")) m_scene->doOkButton();
        else if (m_model.actionContext == QLatin1String("trigger-order"))
            m_scene->m_chooseTriggerOrderBox->submitChoice(m_scene->m_chooseTriggerOrderBox->selectedChoice());
        else if (m_model.actionContext == QLatin1String("gongxin"))
            m_scene->card_container->submitGongxin(m_scene->card_container->selectedGongxinCard());
        else if (!m_model.actions.isEmpty()) {
            if ((m_client->getStatus() & Client::ClientStatusBasicMask) == Client::AskForSkillInvoke) {
                if (m_option == QLatin1String("yes")) m_scene->doOkButton();
                else if (m_option == QLatin1String("no")) m_scene->doCancelButton();
            } else if (QAbstractButton *button = optionButton(m_option)) button->click();
        } else m_scene->doOkButton();
    } else if (kind == QLatin1String("cancel") && m_model.canCancel) {
        if (m_model.actionContext == QLatin1String("hegemony-generals")) m_scene->m_chooseGeneralBox->resetSelection();
        else if (m_model.actionContext == QLatin1String("trigger-order"))
            m_scene->m_chooseTriggerOrderBox->submitChoice(QStringLiteral("cancel"));
        else if (m_model.actionContext == QLatin1String("gongxin")) m_scene->card_container->submitGongxin();
        else m_scene->doCancelButton();
    }
    else if (kind == QLatin1String("finish") && m_model.canFinish) m_scene->doDiscardButton();
    refresh();
}
