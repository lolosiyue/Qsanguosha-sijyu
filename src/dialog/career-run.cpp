#include "career-run.h"

#include "card.h"
#include "engine.h"
#include "physical-deck.h"
#include "work-scenario.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace {
constexpr qint64 MaxSaveBytes = 64 * 1024;

bool readDocument(const QString &path, QJsonObject *document)
{
    QFile file(path);
    if (!file.exists()) {
        *document = {};
        return true;
    }
    if (!file.open(QIODevice::ReadOnly) || file.size() > MaxSaveBytes)
        return false;
    const auto data = QJsonDocument::fromJson(file.read(MaxSaveBytes));
    if (!data.isObject() || data.object().isEmpty())
        return false;
    *document = data.object();
    return true;
}

QString cityName(int city)
{
    return QCoreApplication::translate("CareerRun", Career::cityDefinitions()[city].name);
}

QString personName(int person)
{
    return QCoreApplication::translate("CareerRun", Career::personDefinitions()[person].name);
}

QString generalName(int person)
{
    return QString::fromLatin1(Career::personDefinitions()[person].general);
}

Career::PersonId enemyInRoom(const Career::World &world, const Career::Battle &battle)
{
    return battle.enemy == world.hero ? Career::HuaXiong : battle.enemy;
}

Career::PersonId guestGeneral(const Career::World &world, Career::PersonId ally)
{
    using namespace Career;
    for (const auto id : { HuaXiong, GaoShun, LvBu, YuanShu, ZhangFei, GuanYu, ZhaoYun, LiuBei })
        if (id != world.hero && id != ally && !world.people[id].companion && Sanguosha->getGeneral(generalName(id)))
            return id;
    return PersonCount;
}

int commandDefenderDraw(const Career::World &world, const Career::Battle &battle)
{
    return battle.troops * 2 < world.cities[battle.target].troops ? 5 : 4;
}

QString factionName(int faction)
{
    switch (faction) {
    case Career::Liu: return personName(Career::LiuBei);
    case Career::Lu: return personName(Career::LvBu);
    case Career::Yuan: return personName(Career::YuanShu);
    case Career::Player: return CareerRun::tr("Your faction");
    default: return CareerRun::tr("Independent");
    }
}

QString dateAt(int turn)
{
    const int month = 6 + turn / 3;
    const QString period = turn % 3 == 0 ? CareerRun::tr("Early")
        : turn % 3 == 1 ? CareerRun::tr("Middle") : CareerRun::tr("Late");
    return CareerRun::tr("%1 / %2 / %3").arg(196 + month / 12).arg(month % 12 + 1).arg(period);
}

quint64 battleSeed(const QString &careerId, const Career::PendingBattle &pending)
{
    const QByteArray key = careerId.toUtf8() + ':' + QByteArray::number(pending.battleId)
        + ':' + QByteArray::number(pending.plan);
    const auto digest = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
    quint64 seed = 0;
    for (int index = 0; index < 8; ++index)
        seed = (seed << 8) | static_cast<unsigned char>(digest.at(index));
    return seed;
}
} // namespace

CareerRun::CareerRun(const QString &savePath, QObject *parent)
    : QObject(parent)
    , m_savePath(savePath)
{
}

void CareerRun::reload()
{
    if (m_activeBattle || (m_pendingResult && !m_saveChangedElsewhere))
        return;
    QJsonObject current;
    Career::World loaded;
    m_readable = readDocument(m_savePath, &current) && (current.isEmpty() || Career::decode(current, &loaded));
    if (!m_readable) {
        reportError(tr("Unable to read the career save."));
        return;
    }
    m_saved = current;
    m_world = loaded;
    m_pendingResult.reset();
    m_saveChangedElsewhere = false;
    m_error.clear();
    emit stateChanged();
}

bool CareerRun::save(const Career::World &world)
{
    if (!m_readable || m_saveChangedElsewhere)
        return false;
    if (!QDir().mkpath(QFileInfo(m_savePath).absolutePath())) {
        reportError(tr("Unable to save the career."));
        return false;
    }
    QLockFile lock(m_savePath + QStringLiteral(".lock"));
    if (!lock.tryLock()) {
        reportError(tr("Unable to lock the career save."));
        return false;
    }
    QJsonObject current;
    if (!readDocument(m_savePath, &current)) {
        reportError(tr("Unable to read the career save."));
        return false;
    }
    const QJsonObject next = Career::encode(world);
    if (m_saved != current && next != current) {
        m_saveChangedElsewhere = true;
        reportError(tr("Another game window updated this career. Reopen the career page."));
        return false;
    }
    if (next != current) {
        const QByteArray bytes = QJsonDocument(next).toJson(QJsonDocument::Indented);
        QSaveFile file(m_savePath);
        if (bytes.size() > MaxSaveBytes || !file.open(QIODevice::WriteOnly)
            || file.write(bytes) != bytes.size() || !file.commit()) {
            reportError(tr("Unable to save the career."));
            return false;
        }
    }
    m_world = world;
    m_saved = next;
    m_error.clear();
    lock.unlock();
    emit stateChanged();
    return true;
}

void CareerRun::reportError(const QString &error)
{
    m_error = error;
    emit stateChanged();
}

void CareerRun::begin(int hero)
{
    if (!m_world.id.isEmpty() || (hero != Career::ZhaoYun && hero != Career::GuanYu && hero != Career::ZhangFei))
        return;
    if (!Sanguosha->getGeneral(generalName(hero))) {
        reportError(tr("The installed rules do not include %1.").arg(personName(hero)));
        return;
    }
    save(Career::start(QUuid::createUuid().toString(QUuid::WithoutBraces), Career::PersonId(hero)));
}

void CareerRun::takeAction(int action, int target)
{
    if (m_activeBattle || m_pendingResult || action < Career::Move || action > Career::ToGarrison)
        return;
    auto next = m_world;
    if (Career::act(next, Career::Action(action), target))
        save(next);
}

void CareerRun::acceptEscort()
{
    if (m_activeBattle || m_pendingResult)
        return;
    auto next = m_world;
    if (Career::acceptEscort(next))
        save(next);
}

void CareerRun::launchEscort()
{
    if (m_world.pending.battleId || m_activeBattle || m_pendingResult || !Career::canStartEscort(m_world))
        return;
    auto next = m_world;
    next.pending = { next.escort->id, Career::Escort };
    startBattle(std::move(next));
}

void CareerRun::duel(int personId)
{
    if (m_activeBattle || m_pendingResult || personId < 0 || personId >= Career::PersonCount)
        return;
    auto next = m_world;
    if (Career::beginDuel(next, Career::PersonId(personId)))
        startBattle(std::move(next));
}

std::optional<CareerRun::BattleBrief> CareerRun::battleBrief(const Career::World &world) const
{
    using namespace Career;
    const auto &locked = world.pending;
    if (!locked.battleId)
        return std::nullopt;
    if (locked.plan == Duel)
        return BattleBrief { Duel, world.city, PersonCount, locked.subject };
    if (locked.plan == Escort) {
        if (!canStartEscort(world) || world.escort->id != locked.battleId)
            return std::nullopt;
        const auto ally = world.escort->patron;
        return BattleBrief { Escort, world.escort->destination, ally, guestGeneral(world, ally) };
    }
    const auto *battle = findBattle(world, locked.battleId);
    if (!battle || !canFight(world, *battle, locked.plan))
        return std::nullopt;
    const auto local = defenderAt(world, *battle);
    if (locked.plan == Command) {
        const auto enemy = local == PersonCount ? guestGeneral(world, PersonCount) : local;
        return BattleBrief { Command, battle->target, PersonCount, enemy, commandDefenderDraw(world, *battle) };
    }
    auto enemy = enemyInRoom(world, *battle);
    if (enemy == local)
        enemy = guestGeneral(world, local);
    return BattleBrief { locked.plan, battle->target, local, enemy };
}

QString CareerRun::battleTitle(const BattleBrief &brief) const
{
    switch (brief.plan) {
    case Career::Command: return tr("Lead the assault on %1").arg(cityName(brief.city));
    case Career::Escort: return tr("Escort supplies to %1").arg(cityName(brief.city));
    case Career::Duel: return tr("Spar with %1").arg(personName(brief.enemy));
    case Career::Strike: return tr("Break the siege of %1").arg(cityName(brief.city));
    case Career::Guard:
        return tr("Protect %1").arg(personName(brief.ally == Career::PersonCount ? m_world.hero : brief.ally));
    }
    return {};
}

bool CareerRun::createLaunch(Career::World &world, const BattleBrief &brief, bool lockOpening,
    ScenarioWork::WorkLaunch *launch)
{
    using namespace ScenarioWork;
    using namespace Career;
    auto &locked = world.pending;
    const Plan plan = locked.plan;
    const PersonId hero = world.hero;
    const PersonId enemy = brief.enemy;
    const PersonId ally = brief.ally;
    if (enemy == PersonCount) {
        reportError(tr("The installed rules cannot provide a distinct opposing general."));
        return false;
    }
    const auto hasGeneral = [this](PersonId person) {
        if (Sanguosha->getGeneral(generalName(person)))
            return true;
        reportError(tr("The installed rules do not include %1.").arg(personName(person)));
        return false;
    };
    if (!hasGeneral(hero) || !hasGeneral(enemy) || (ally != PersonCount && !hasGeneral(ally)))
        return false;

    const bool sparring = plan == Duel;
    const bool hasAlly = ally != PersonCount && ally != hero;
    const int allySeat = hasAlly ? 1 : 0;
    const auto seat = [](PersonId person, const QString &role, int draws, bool starts = false) {
        QMap<QString, QString> row { { "general", generalName(person) }, { "role", role }, { "draw", QString::number(draws) } };
        if (starts)
            row.insert(QStringLiteral("starter"), QStringLiteral("true"));
        return row;
    };

    LegacySceneDocument setup;
    const int heroDraw = plan == Strike ? 6 : 4;
    setup.players.append(seat(hero, hasAlly ? QStringLiteral("loyalist") : QStringLiteral("lord"),
        heroDraw, sparring || plan == Command));
    if (hasAlly)
        setup.players.append(seat(ally, QStringLiteral("lord"), 4, true));
    const int enemySeat = int(setup.players.size());
    setup.players.append(seat(enemy, QStringLiteral("rebel"), brief.enemyDraw, !hasAlly && !sparring && plan != Command));
    if (sparring) {
        // This is a stand-alone practice bout. Wounds never carry back into the career.
        for (auto &row : setup.players) {
            row.insert(QStringLiteral("hp"), QStringLiteral("4"));
            row.insert(QStringLiteral("maxhp"), QStringLiteral("4"));
        }
    } else {
        const auto *battle = findBattle(world, locked.battleId);
        const auto opposingFaction = plan == Escort ? Neutral : plan == Command ? battle->defender : battle->attacker;
        for (int id = 0; id < PersonCount; ++id) {
            const auto &companion = world.people[id];
            if (companion.companion && id != hero && id != enemy && id != ally
                && (plan == Escort || companion.faction != opposingFaction) && Sanguosha->getGeneral(generalName(id))) {
                setup.players.append(seat(PersonId(id), QStringLiteral("loyalist"), 4));
                break;
            }
        }
    }

    // A pending battle with no reserved card keeps its random opening on resume.
    const bool canPrepare = !sparring && world.preparedJink && lockOpening && locked.preparedCard < 0;
    if (canPrepare || locked.preparedCard >= 0) {
        const QString mode = QStringLiteral("%1p").arg(setup.players.size(), 2, 10, QLatin1Char('0'));
        const auto deck = QSanCards::eligiblePhysicalCards(*Sanguosha, mode, false, Sanguosha->getBanPackages());
        QList<int> copies;
        for (const int id : deck) {
            const auto *card = Sanguosha->getEngineCard(id);
            if (card && card->objectName() == QLatin1String("jink"))
                copies.append(id);
        }
        if (canPrepare && !copies.isEmpty())
            locked.preparedCard = copies.at(battleSeed(world.id, locked) % quint64(copies.size()));
        if (locked.preparedCard >= 0 && !copies.contains(locked.preparedCard)) {
            reportError(tr("The prepared Jink is unavailable in the current rules."));
            return false;
        }
    }
    if (locked.preparedCard >= 0) {
        setup.players[0].insert(QStringLiteral("hand"), QString::number(locked.preparedCard));
        setup.players[0].insert(QStringLiteral("draw"), QString::number(heroDraw - 1));
    }

    GoalDefinition goal;
    goal.mode = GoalMode::Objective;
    goal.failure.all = false;
    if (sparring) {
        goal.success.predicates.append({ PredicateType::Hp, enemySeat, PredicateOp::Le, 2, {} });
        goal.failure.predicates.append({ PredicateType::Hp, 0, PredicateOp::Le, 2, {} });
        goal.failure.predicates.append({ PredicateType::Turns, 0, PredicateOp::Ge, 4, {} });
    } else {
        goal.failure.predicates.append({ PredicateType::Dead, 0, PredicateOp::Eq, 0, {} });
        goal.success.predicates.append({ PredicateType::Dead, enemySeat, PredicateOp::Eq, 0, {} });
        if (plan == Guard || plan == Escort) {
            if (hasAlly)
                goal.failure.predicates.append({ PredicateType::Dead, allySeat, PredicateOp::Eq, 0, {} });
            goal.success.all = false;
            goal.success.predicates.append({ PredicateType::Turns, 0, PredicateOp::Ge, plan == Escort ? 2 : 3, {} });
        } else {
            goal.failure.predicates.append({ PredicateType::Turns, 0, PredicateOp::Ge, 8, {} });
        }
    }
    SceneDefinition scene;
    scene.id = QStringLiteral("career-battle");
    scene.title = battleTitle(brief);
    scene.setup = serializeLegacyScene(setup);
    scene.goals = { goal };
    scene.revision = computeSceneRevision(scene);
    launch->work.id = world.id;
    launch->work.title = scene.title;
    launch->work.rules = { { "secondGeneral", false } };
    launch->work.compatibility = QSanWorks::currentCompatibility();
    launch->work.scenes = { scene };
    constexpr const char *plans[] = { "guard", "strike", "command", "escort", "duel" };
    launch->entryId = QStringLiteral("battle-%1-%2").arg(locked.battleId).arg(QString::fromLatin1(plans[plan]));
    launch->work.entries = { { launch->entryId, scene.id, scene.revision, scene.title, {}, {} } };
    launch->work.revision = computeRevision(launch->work);
    launch->runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return true;
}

void CareerRun::startBattle(Career::World world)
{
    const auto brief = battleBrief(world);
    ScenarioWork::WorkLaunch launch;
    if (brief && createLaunch(world, *brief, true, &launch) && save(world))
        launchBattle(launch, *brief);
}

void CareerRun::launchBattle(const ScenarioWork::WorkLaunch &launch, const BattleBrief &brief)
{
    m_battleBrief = brief;
    m_activeBattle = launch;
    m_error.clear();
    emit stateChanged();
    emit battleRequested(launch, battleSeed(m_world.id, m_world.pending));
}

void CareerRun::fight(int battleId, int plan)
{
    if (m_world.pending.battleId || m_activeBattle || m_pendingResult || plan < Career::Guard || plan > Career::Command)
        return;
    auto next = m_world;
    next.pending = { battleId, Career::Plan(plan) };
    startBattle(std::move(next));
}

void CareerRun::resumeBattle()
{
    if (!m_readable || m_saveChangedElsewhere || m_activeBattle || m_pendingResult)
        return;
    auto world = m_world;
    const auto brief = battleBrief(world);
    ScenarioWork::WorkLaunch launch;
    if (brief && createLaunch(world, *brief, false, &launch))
        launchBattle(launch, *brief);
}

void CareerRun::cancelBattle()
{
    if (m_activeBattle || m_pendingResult || !m_world.pending.battleId)
        return;
    auto next = m_world;
    next.pending = {};
    save(next);
}

bool CareerRun::recordBattleResult(const ScenarioWork::StageRunResult &result)
{
    if (!m_activeBattle || !m_world.pending.battleId || m_pendingResult
        || result.runId != m_activeBattle->runId || result.workId != m_activeBattle->work.id
        || result.revision != m_activeBattle->work.revision || result.entryId != m_activeBattle->entryId)
        return false;
    if (result.aborted)
        return true;
    m_pendingResult = result;
    return retryBattleResult();
}

bool CareerRun::canRetryBattleResult() const
{
    return m_pendingResult.has_value() && !m_saveChangedElsewhere;
}

QString CareerRun::battleSummary(const ScenarioWork::StageRunResult &result) const
{
    if (result.aborted)
        return tr("The battle was interrupted. You can resume it from the strategic map.");
    if (!m_battleBrief)
        return {};
    const auto &battle = *m_battleBrief;
    const QString city = cityName(battle.city);
    if (battle.plan == Career::Escort) {
        return result.success ? tr("You escorted the supplies safely to %1 and earned the reward.").arg(city)
            : tr("The supplies for %1 were lost. The contract is closed.").arg(city);
    }
    if (battle.plan == Career::Duel) {
        return result.success ? tr("You won the spar with %1 and prepared a Jink.").arg(personName(battle.enemy))
            : tr("The spar with %1 ended in defeat. Both generals return safely.").arg(personName(battle.enemy));
    }
    if (battle.plan == Career::Command) {
        return result.success ? tr("Your dispatched army took %1.").arg(city)
            : tr("The assault on %1 failed. Your dispatched army retreated.").arg(city);
    }
    if (battle.plan == Career::Strike) {
        return result.success ? tr("You defeated %1 and lifted the siege of %2.").arg(personName(battle.enemy), city)
            : tr("You could not defeat %1 and lift the siege of %2.").arg(personName(battle.enemy), city);
    }
    if (battle.ally == m_world.hero || battle.ally == Career::PersonCount)
        return result.success ? tr("You held your position at %1.").arg(city)
            : tr("You could not hold your position at %1.").arg(city);
    return result.success ? tr("%1 escaped from %2 and joined your party.").arg(personName(battle.ally), city)
        : tr("You could not evacuate %1 from %2.").arg(personName(battle.ally), city);
}

bool CareerRun::retryBattleResult()
{
    if (!canRetryBattleResult())
        return false;
    auto next = m_world;
    if (!Career::settle(next, next.pending.battleId, m_pendingResult->success) || !save(next))
        return false;
    m_pendingResult.reset();
    emit stateChanged();
    return true;
}

void CareerRun::battleClosed(const QString &error)
{
    m_activeBattle.reset();
    m_battleBrief.reset();
    if (!error.isEmpty() && !m_pendingResult)
        m_error = error;
    emit stateChanged();
}

QString CareerRun::eventText(const Career::Event &event) const
{
    using namespace Career;
    switch (event.type) {
    case Appeal: return tr("%1 is under attack from %2.").arg(cityName(event.first), factionName(event.second));
    case Arrival: return tr("You arrived in %1.").arg(cityName(event.first));
    case VisitFriend: return tr("You visited %1. Friendship rose to %2.").arg(personName(event.first)).arg(event.second);
    case LoanGranted: return tr("%1 lent you %2 troops.").arg(cityName(event.first)).arg(event.second);
    case JoinParty: return tr("%1 is travelling with you.").arg(personName(event.first));
    case JoinedFaction: return tr("You entered the service of %1.").arg(factionName(event.first));
    case LeftFaction: return tr("You left the service of %1.").arg(factionName(event.first));
    case FoundedFaction: return tr("You founded your faction in %1.").arg(cityName(event.first));
    case Recruited: return tr("You recruited %1 troops.").arg(event.first);
    case Waited: return tr("You waited a ten-day period.");
    case Reinforced: return tr("%1 sent troops to reinforce %2.").arg(cityName(event.first), cityName(event.second));
    case Assault: return tr("%2 marched on %1.").arg(cityName(event.first), factionName(event.second));
    case Victory:
        if (event.second == Command)
            return tr("Your dispatched army took %1.").arg(cityName(event.first));
        return event.second == Guard ? tr("Your friend escaped the battle for %1.").arg(cityName(event.first))
            : tr("You broke the siege of %1.").arg(cityName(event.first));
    case Defeat: return tr("You lost the battle for %1 and continued your journey.").arg(cityName(event.first));
    case CityHeld: return tr("%2 held %1.").arg(cityName(event.first), factionName(event.second));
    case CityFell: return tr("%2 took %1.").arg(cityName(event.first), factionName(event.second));
    case PersonMoved: return tr("%1 travelled to %2.").arg(personName(event.first), cityName(event.second));
    case LoanReturned: return tr("%2 troops returned to %1.").arg(cityName(event.first)).arg(event.second);
    case OrdersChanged: return event.second == AttackCity ? tr("You ordered an attack on %1.").arg(cityName(event.first))
        : tr("You ordered reinforcements for %1.").arg(cityName(event.first));
    case OrdersCancelled: return tr("The pending order was cancelled.");
    case TroopsTransferred: return event.second == FromGarrison ? tr("%1 city troops joined your command.").arg(event.first)
        : tr("%1 of your troops joined the city garrison.").arg(event.first);
    case EscortAccepted: return tr("You took a contract to escort supplies from %1 to %2.").arg(cityName(event.first), cityName(event.second));
    case EscortDelivered: return tr("You escorted the supplies safely to %1 and earned the reward.").arg(cityName(event.first));
    case EscortFailed: return tr("The supplies for %1 were lost. The contract is closed.").arg(cityName(event.first));
    case EscortExpired: return tr("The escort contract for %1 expired.").arg(cityName(event.first));
    case EscortDestinationLost: return tr("%1 changed hands. The escort contract is closed.").arg(cityName(event.first));
    case DuelWon: return tr("You won the spar with %1 and prepared a Jink.").arg(personName(event.first));
    case DuelLost: return tr("The spar with %1 ended in defeat. Both generals return safely.").arg(personName(event.first));
    }
    return {};
}

QVariantMap CareerRun::state() const
{
    using namespace Career;
    const bool playable = m_readable && !m_saveChangedElsewhere;
    QVariantMap result { { "error", m_error }, { "playable", playable },
        { "started", !m_world.id.isEmpty() }, { "activeBattle", m_activeBattle.has_value() },
        { "pendingBattle", m_world.pending.battleId != 0 }, { "retryResult", canRetryBattleResult() } };
    if (m_world.id.isEmpty()) {
        QVariantList heroes;
        for (const PersonId id : { ZhaoYun, GuanYu, ZhangFei })
            if (Sanguosha->getGeneral(generalName(id)))
                heroes.append(QVariantMap { { "id", id }, { "name", personName(id) } });
        result.insert("heroes", heroes);
        return result;
    }
    const auto &world = m_world;
    const bool hasControl = playable && !m_activeBattle && !m_pendingResult && !world.pending.battleId;
    const int borrowed = loanTroops(world);
    result.insert("location", world.city);
    result.insert("date", dateAt(world.turn));
    result.insert("hero", personName(world.hero));
    result.insert("role", world.role == Ruler ? tr("Ruler") : world.role == Officer ? tr("Officer") : tr("Wanderer"));
    result.insert("faction", factionName(world.faction));
    result.insert("direct", world.direct);
    result.insert("borrowed", borrowed);
    result.insert("reserveCard", world.preparedJink
        ? tr("A prepared Jink replaces one random opening card in your next formal battle with a legal Jink. "
             "If none is available, the preparation is kept.") : QString());
    result.insert("duelObjective",
        tr("Both generals start with 4 HP. Reduce the opponent to 2 HP or less before you reach 2 HP or finish four turns. "
           "Victory earns %1 friendship and prepares one Jink for your next formal battle with a legal Jink.")
            .arg(DuelFriendshipReward));
    if (const auto pending = battleBrief(world)) {
        result.insert("pendingTitle", battleTitle(*pending));
        result.insert("pendingCity", cityName(pending->city));
    }
    const auto contract = world.escort ? world.escort : offerEscort(world);
    QVariantMap escort {
        { "available", contract.has_value() }, { "active", world.escort.has_value() },
        { "canAccept", hasControl && contract.has_value() && !world.escort },
        { "canStart", hasControl && canStartEscort(world) },
        { "objective", tr("At the destination, protect the supply bearer for two of your turns or defeat the ambusher. "
                          "You and the supply bearer must survive.") }
    };
    if (contract) {
        escort.insert("origin", cityName(contract->origin));
        escort.insert("destination", cityName(contract->destination));
        escort.insert("remaining", contract->due - world.turn);
        escort.insert("reward", tr("Delivery adds %1 city troops, %2 troops under your command and %3 friendship with %4.")
            .arg(EscortGarrisonReward).arg(EscortTroopReward).arg(EscortFriendshipReward).arg(personName(contract->patron)));
    }
    for (auto event = world.events.crbegin(); event != world.events.crend(); ++event) {
        if (event->type >= EscortDelivered && event->type <= EscortDestinationLost) {
            escort.insert("result", eventText(*event));
            break;
        }
    }
    result.insert("escort", escort);
    if (world.order.action != Wait) {
        const QString name = cityName(world.order.target);
        result.insert("order", world.order.action == AttackCity ? tr("Pending attack on %1").arg(name)
            : tr("Pending reinforcements for %1").arg(name));
    }

    QVariantList cities;
    for (int index = 0; index < CityCount; ++index) {
        const auto &definition = cityDefinitions()[index];
        QVariantList roads, residents;
        for (const auto neighbour : definition.neighbours)
            if (neighbour > index)
                roads.append(int(neighbour));
        for (int id = 0; id < PersonCount; ++id)
            if (world.people[id].city == index && id != world.hero)
                residents.append(personName(id));
        QVariantList orders;
        for (const Action action : { AttackCity, ReinforceCity })
            if (hasControl && canAct(world, action, index))
                orders.append(QVariantMap { { "action", action }, { "target", index }, { "enabled", true },
                    { "label", action == AttackCity ? tr("Order attack") : tr("Order reinforcements") } });
        cities.append(QVariantMap { { "id", index }, { "name", cityName(index) },
            { "x", definition.x }, { "y", definition.y }, { "roads", roads },
            { "faction", world.cities[index].faction }, { "owner", factionName(world.cities[index].faction) },
            { "garrison", world.cities[index].troops }, { "residents", residents },
            { "siege", std::any_of(world.battles.cbegin(), world.battles.cend(),
                [index](const Battle &battle) { return battle.target == index; }) },
            { "canMove", hasControl && canAct(world, Move, index) }, { "moveAction", Move }, { "orders", orders } });
    }
    result.insert("cities", cities);

    QVariantList actions;
    auto option = [&](Action action, int target, const QString &label, bool showUnavailable = false) {
        const bool available = hasControl && canAct(world, action, target);
        if (available || showUnavailable)
            actions.append(QVariantMap { { "action", action }, { "target", target },
                { "label", label }, { "enabled", available } });
    };
    if (world.pending.battleId == 0) {
        option(Wait, 0, tr("Wait one period"));
        const int loan = availableLoan(world);
        option(RequestTroops, 0, tr("Request %1 troops").arg(loan), loan > 0);
        option(Recruit, 0, tr("Recruit your own troops"));
        option(FoundFaction, 0, tr("Found a faction (%1 troops)").arg(FoundingTroops),
            world.role == Wanderer && world.cities[world.city].faction == Neutral);
        option(LeaveService, 0, tr("Leave service"));
        option(CancelOrder, 0, tr("Cancel order"));
        option(FromGarrison, 0, tr("Transfer to your command"));
        option(ToGarrison, 0, tr("Transfer to the garrison"));
    }
    result.insert("actions", actions);

    QVariantList people;
    QStringList companions;
    for (int id = 0; id < PersonCount; ++id) {
        const auto &person = world.people[id];
        if (person.companion)
            companions.append(personName(id));
        if (person.city != world.city || id == world.hero)
            continue;
        actions.clear();
        option(Visit, id, tr("Visit"));
        option(Invite, id, tr("Invite to travel"));
        option(EnterService, id, tr("Enter service"));
        people.append(QVariantMap { { "id", id }, { "name", personName(id) }, { "friendship", person.friendship },
            { "canDuel", hasControl && canDuel(world, PersonId(id)) },
            { "faction", factionName(person.faction) }, { "actions", actions } });
    }
    result.insert("people", people);
    result.insert("companions", companions);

    QVariantList loans;
    for (const auto &loan : world.loans)
        loans.append(tr("%1 · %2 troops · due in %3").arg(cityName(loan.source)).arg(loan.troops).arg(loan.due - world.turn));
    result.insert("loans", loans);

    QVariantList battles;
    for (const auto &battle : world.battles) {
        const bool canGuard = canFight(world, battle, Guard);
        const bool canStrike = canFight(world, battle, Strike);
        const PersonId local = defenderAt(world, battle);
        const bool showCommand = world.role == Ruler && battle.attacker == Career::Player;
        QString commandObjective;
        if (showCommand) {
            const QString defender = local == PersonCount ? tr("the garrison's representative") : personName(local);
            commandObjective = tr("Join from %1 or %2. Defeat %3 within eight of your turns. "
                                  "Victory takes the city with the army already dispatched.")
                .arg(cityName(battle.source), cityName(battle.target), defender);
            commandObjective += QLatin1Char(' ') + tr("Dispatched troops: %1. Defending garrison: %2.")
                .arg(battle.troops).arg(world.cities[battle.target].troops);
            if (commandDefenderDraw(world, battle) == 5)
                commandObjective += QLatin1Char(' ') + tr("The defender starts with one additional card.");
        }
        battles.append(QVariantMap { { "id", battle.id }, { "city", cityName(battle.target) },
            { "attacker", factionName(battle.attacker) }, { "enemy", personName(battle.enemy) },
            { "friend", local == PersonCount ? QString() : personName(local) }, { "strength", battle.troops },
            { "required", requiredTroops(battle) }, { "remaining", battle.due - world.turn },
            { "canGuard", hasControl && canGuard }, { "canStrike", hasControl && canStrike },
            { "showGuard", canGuard },
            { "showCommand", showCommand }, { "canCommand", hasControl && canFight(world, battle, Command) },
            { "commandPlan", Command }, { "commandObjective", commandObjective },
            { "showPlans", canGuard || canStrike }, { "guardPlan", Guard }, { "strikePlan", Strike } });
    }
    result.insert("battles", battles);

    QVariantList events;
    for (auto event = world.events.crbegin(); event != world.events.crend(); ++event)
        events.append(QVariantMap { { "date", dateAt(event->turn) }, { "text", eventText(*event) } });
    result.insert("events", events);
    return result;
}
