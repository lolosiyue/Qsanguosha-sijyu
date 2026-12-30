#include "career-world.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QSet>
#include <QUuid>

#include <algorithm>

namespace Career {
namespace {
constexpr int MaxTurns = 1000000;
constexpr int MaxGarrison = 300;
constexpr int MaxDirect = 120;
constexpr int MaxEvents = 32;
constexpr int OpeningAssaultTurn = 6;
constexpr int RosterTransfer = 5;
constexpr int FieldArmyReserve = 20;
constexpr int MaxActivityId = 1000000000;
constexpr int EscortFailureFriendship = 5;

const std::array<CityDefinition, CityCount> Cities {{
    { QT_TRANSLATE_NOOP("CareerRun", "Xiaopei"), 16, 32, { Pengcheng, Xiapi, Shouchun } },
    { QT_TRANSLATE_NOOP("CareerRun", "Pengcheng"), 39, 20, { Xiaopei, Xiapi, Langya } },
    { QT_TRANSLATE_NOOP("CareerRun", "Xiapi"), 53, 48, { Xiaopei, Pengcheng, Langya, Guangling } },
    { QT_TRANSLATE_NOOP("CareerRun", "Langya"), 85, 21, { Pengcheng, Xiapi } },
    { QT_TRANSLATE_NOOP("CareerRun", "Guangling"), 77, 75, { Xiapi, Shouchun } },
    { QT_TRANSLATE_NOOP("CareerRun", "Shouchun"), 32, 83, { Xiaopei, Guangling } },
}};

const std::array<PersonDefinition, PersonCount> People {{
    { "nos_liubei", QT_TRANSLATE_NOOP("CareerRun", "Liu Bei") },
    { "nos_zhaoyun", QT_TRANSLATE_NOOP("CareerRun", "Zhao Yun") },
    { "nos_guanyu", QT_TRANSLATE_NOOP("CareerRun", "Guan Yu") },
    { "nos_zhangfei", QT_TRANSLATE_NOOP("CareerRun", "Zhang Fei") },
    { "nos_lvbu", QT_TRANSLATE_NOOP("CareerRun", "Lu Bu") },
    { "gaoshun", QT_TRANSLATE_NOOP("CareerRun", "Gao Shun") },
    { "yuanshu", QT_TRANSLATE_NOOP("CareerRun", "Yuan Shu") },
    // The identity roster has no Ji Ling. Hua Xiong leads Yuan's army in this scenario.
    { "huaxiong", QT_TRANSLATE_NOOP("CareerRun", "Hua Xiong") },
}};

bool between(int value, int lower, int upper)
{
    return value >= lower && value < upper;
}

bool isHero(PersonId person)
{
    return person == ZhaoYun || person == GuanYu || person == ZhangFei;
}

PersonId ruler(const World &world, Faction faction)
{
    switch (faction) {
    case Liu: return LiuBei;
    case Lu: return LvBu;
    case Yuan: return YuanShu;
    case Player: return world.hero;
    default: return HuaXiong;
    }
}

PersonId general(const World &world, Faction faction)
{
    const PersonId officer = faction == Lu ? GaoShun : HuaXiong;
    return world.people[officer].faction == faction ? officer : ruler(world, faction);
}

bool fightingAt(const World &world, CityId city)
{
    return std::any_of(world.battles.cbegin(), world.battles.cend(),
        [city](const Battle &battle) { return battle.target == city; });
}

void log(World &world, EventType event, int first = 0, int second = 0)
{
    world.events.append({ event, world.turn, first, second });
    if (world.events.size() > MaxEvents)
        world.events.removeFirst();
}

void loseEscort(World &world, EventType event)
{
    const auto contract = *world.escort;
    world.escort.reset();
    auto &patron = world.people[contract.patron];
    patron.friendship = qMax(0, patron.friendship - EscortFailureFriendship);
    log(world, event, contract.destination);
}

void addTroops(City &city, int count)
{
    city.troops = qMin(MaxGarrison, city.troops + count);
}

CityId friendlyCity(const World &world, CityId origin, Faction faction)
{
    if (world.cities[origin].faction == faction)
        return origin;
    for (const auto city : Cities[origin].neighbours)
        if (world.cities[city].faction == faction)
            return city;
    for (int city = 0; city < CityCount; ++city)
        if (world.cities[city].faction == faction)
            return CityId(city);
    return CityCount;
}

void returnLoans(World &world, int survivingPercent, bool all = true)
{
    for (int index = 0; index < world.loans.size();) {
        const auto loan = world.loans.at(index);
        if (!all && loan.due > world.turn) {
            ++index;
            continue;
        }
        world.loans.removeAt(index);
        const int survivors = loan.troops * survivingPercent / 100;
        const CityId destination = friendlyCity(world, loan.source, loan.lender);
        if (destination == CityCount || survivors == 0)
            continue;
        const int before = world.cities[destination].troops;
        addTroops(world.cities[destination], survivors);
        log(world, LoanReturned, destination, world.cities[destination].troops - before);
    }
}

void displacePeople(World &world, CityId from, Faction faction)
{
    const CityId refuge = friendlyCity(world, from, faction);
    for (int person = 0; person < PersonCount; ++person) {
        auto &resident = world.people[person];
        if (person == world.hero || resident.companion || resident.city != from || resident.faction != faction)
            continue;
        if (refuge == CityCount) {
            resident.faction = Neutral;
        } else {
            resident.city = refuge;
            log(world, PersonMoved, person, refuge);
        }
    }
    if (refuge == CityCount && world.role == Officer && world.faction == faction) {
        world.role = Wanderer;
        world.faction = Neutral;
        log(world, LeftFaction, faction);
    }
    if (refuge == CityCount && world.role == Ruler && faction == Player) {
        world.role = Wanderer;
        world.faction = Neutral;
        log(world, LeftFaction, faction);
    }
}

void resolveAttack(World &world, const Battle &battle, bool held, int minimumOccupation = 8)
{
    City &target = world.cities[battle.target];
    const CityId retreat = friendlyCity(world, battle.source, battle.attacker);
    if (held) {
        target.troops = qMax(0, target.troops - battle.troops / 5);
        if (retreat != CityCount)
            addTroops(world.cities[retreat], battle.troops / 3);
        log(world, CityHeld, battle.target, target.faction);
        return;
    }
    const Faction former = target.faction;
    target.faction = battle.attacker;
    target.troops = qMax(minimumOccupation, battle.troops - target.troops / 2);
    log(world, CityFell, battle.target, battle.attacker);
    if (former != Neutral)
        displacePeople(world, battle.target, former);
}

void reinforce(World &world, Faction faction)
{
    for (const auto &battle : world.battles) {
        auto &target = world.cities[battle.target];
        if (target.faction != faction || target.troops >= battle.troops)
            continue;
        CityId source = CityCount;
        int best = 45;
        for (const auto neighbour : Cities[battle.target].neighbours) {
            const City &city = world.cities[neighbour];
            if (city.faction == faction && city.troops > best && !fightingAt(world, neighbour)) {
                source = neighbour;
                best = city.troops;
            }
        }
        if (source != CityCount) {
            const int troops = qMin(15, best - 35);
            world.cities[source].troops -= troops;
            addTroops(target, troops);
            log(world, Reinforced, source, battle.target);
            return;
        }
    }
}

void launchAttack(World &world, Faction faction)
{
    if (faction == Yuan && world.turn <= OpeningAssaultTurn)
        return;
    if (std::any_of(world.battles.cbegin(), world.battles.cend(),
            [faction](const Battle &battle) { return battle.attacker == faction; }))
        return;
    CityId source = CityCount;
    CityId target = CityCount;
    int best = 0;
    for (int city = 0; city < CityCount; ++city) {
        const City &origin = world.cities[city];
        if (origin.faction != faction || origin.troops < 54 || fightingAt(world, CityId(city)))
            continue;
        for (const auto neighbour : Cities[city].neighbours) {
            const City &destination = world.cities[neighbour];
            if (destination.faction == Neutral || destination.faction == faction || fightingAt(world, neighbour)
                || (world.turn <= OpeningAssaultTurn && neighbour == Xiaopei))
                continue;
            if (world.postures[faction] == Hold)
                continue;
            const int margin = qMin(80, origin.troops - FieldArmyReserve) - destination.troops;
            if (margin > best) {
                source = CityId(city);
                target = neighbour;
                best = margin;
            }
        }
    }
    if (source == CityCount)
        return;
    const int force = qMin(80, world.cities[source].troops - FieldArmyReserve);
    world.cities[source].troops -= force;
    const Faction defender = world.cities[target].faction;
    world.battles.append({ world.nextBattleId++, source, target, faction, defender,
        general(world, faction), force, world.turn + 3 });
    log(world, defender == Neutral ? Assault : Appeal, target, faction);
}

void executeOrder(World &world)
{
    const Order order = world.order;
    world.order = {};
    if (order.action == Wait)
        return;
    auto &origin = world.cities[order.source];
    auto &destination = world.cities[order.target];
    if (world.role != Ruler || origin.faction != Player || origin.troops < 2
        || (order.action == ReinforceCity && destination.faction != Player)
        || (order.action == AttackCity && (destination.faction == Player || fightingAt(world, order.target)))) {
        log(world, OrdersCancelled);
        return;
    }
    const int force = origin.troops / 2;
    origin.troops -= force;
    if (order.action == ReinforceCity) {
        addTroops(destination, force);
        log(world, Reinforced, order.source, order.target);
    } else if (destination.faction == Neutral && destination.troops == 0) {
        destination = { Player, force };
        log(world, CityFell, order.target, Player);
    } else {
        world.battles.append({ world.nextBattleId++, order.source, order.target, Player, destination.faction,
            world.hero, force, world.turn + 3 });
        log(world, Assault, order.target, Player);
    }
}

void movePeople(World &world)
{
    for (int id = 0; id < PersonCount; ++id) {
        auto &person = world.people[id];
        if (id == world.hero || person.companion || id == ruler(world, person.faction)
            || (world.turn + id) % 3 != 0 || fightingAt(world, person.city))
            continue;
        if (std::any_of(world.battles.cbegin(), world.battles.cend(), [id](const Battle &battle) {
                return battle.enemy == id;
            }))
            continue;
        for (const auto neighbour : Cities[person.city].neighbours) {
            if (world.cities[neighbour].faction != person.faction || fightingAt(world, neighbour))
                continue;
            person.city = neighbour;
            log(world, PersonMoved, id, neighbour);
            break;
        }
    }
}

void advance(World &world)
{
    ++world.turn;
    returnLoans(world, 100, false);
    executeOrder(world);
    for (auto &city : world.cities) {
        if (city.faction == Neutral)
            city.troops = qMax(0, city.troops - 5);
        else if (city.troops < 200)
            addTroops(city, 3);
    }
    auto &shouchun = world.cities[Shouchun];
    if (world.turn == OpeningAssaultTurn && shouchun.faction == Yuan && shouchun.troops >= 40
        && world.cities[Xiaopei].faction == Liu && !fightingAt(world, Xiaopei)) {
        shouchun.troops -= 40;
        world.battles.append({ world.nextBattleId++, Shouchun, Xiaopei, Yuan, Liu, HuaXiong,
            40, world.turn + 3 });
        log(world, Appeal, Xiaopei, Yuan);
    }
    for (const Faction faction : { Liu, Lu, Yuan })
        reinforce(world, faction);
    for (int index = 0; index < world.battles.size();) {
        const auto battle = world.battles.at(index);
        if (battle.due > world.turn) {
            ++index;
            continue;
        }
        world.battles.removeAt(index);
        resolveAttack(world, battle, world.cities[battle.target].troops >= battle.troops);
    }
    for (const Faction faction : { Liu, Lu, Yuan })
        launchAttack(world, faction);
    movePeople(world);
    if (world.escort) {
        const auto &contract = *world.escort;
        if (world.cities[contract.destination].faction != contract.receivingFaction)
            loseEscort(world, EscortDestinationLost);
        else if (contract.due <= world.turn)
            loseEscort(world, EscortExpired);
    }
}

QJsonArray row(std::initializer_list<int> columns)
{
    QJsonArray result;
    for (const int value : columns)
        result.append(value);
    return result;
}

struct Record {
    QJsonArray fields;
    int index = 0;
    bool valid = true;

    int read(int lower, int upper)
    {
        if (index >= fields.size()) {
            valid = false;
            return lower;
        }
        const int value = fields.at(index++).toInt(lower - 1);
        valid = valid && between(value, lower, upper);
        return between(value, lower, upper) ? value : lower;
    }
    bool complete() const { return valid && fields.size() == index; }
};
} // namespace

const std::array<CityDefinition, CityCount> &cityDefinitions()
{
    return Cities;
}

const std::array<PersonDefinition, PersonCount> &personDefinitions()
{
    return People;
}

World start(const QString &id, PersonId hero)
{
    World world;
    world.id = id;
    world.hero = hero;
    world.city = Pengcheng;
    world.direct = 10;
    world.cities = {{ { Liu, 60 }, { Lu, 25 }, { Lu, 60 },
        { Neutral, 0 }, { Yuan, 30 }, { Yuan, 100 } }};
    world.people = {{ { Xiaopei, Liu, 70 }, { Xiaopei, Liu, 50 }, { Xiaopei, Liu, 50 }, { Xiaopei, Liu, 50 },
        { Xiapi, Lu, 40 }, { Pengcheng, Lu, 40 }, { Shouchun, Yuan, 10 }, { Guangling, Yuan, 10 } }};
    world.people[hero] = { Pengcheng, Neutral, 0 };
    world.postures[Yuan] = Advance;
    world.postures[Lu] = Advance;
    return world;
}

int loanTroops(const World &world)
{
    int troops = 0;
    for (const auto &loan : world.loans)
        troops += loan.troops;
    return troops;
}

int requiredTroops(const Battle &battle)
{
    return (battle.troops * 4 + 4) / 5;
}

int availableLoan(const World &world)
{
    const City &city = world.cities[world.city];
    if (city.faction == Neutral || city.faction == Player || loanTroops(world) >= MaxDirect)
        return 0;
    if (city.faction != world.faction) {
        const bool hasContact = std::any_of(world.people.cbegin(), world.people.cend(), [&](const Person &person) {
            return person.city == world.city && person.faction == city.faction && person.friendship >= 60;
        });
        if (!hasContact)
            return 0;
    }
    return qMin(city.troops / 2, MaxDirect - loanTroops(world));
}

bool canAct(const World &world, Action action, int target)
{
    if (world.id.isEmpty() || world.pending.battleId || world.turn >= MaxTurns)
        return false;
    const City &city = world.cities[world.city];
    const bool personHere = between(target, 0, PersonCount) && target != world.hero
        && world.people[target].city == world.city;
    switch (action) {
    case Move: return between(target, 0, CityCount) && Cities[world.city].neighbours.contains(CityId(target));
    case Visit: return personHere;
    case RequestTroops: return availableLoan(world) > 0;
    case Invite: return personHere && world.people[target].friendship >= 60 && !world.people[target].companion
        && (world.people[target].faction == Neutral || target != ruler(world, world.people[target].faction));
    case EnterService: return personHere && world.role == Wanderer && world.people[target].faction != Neutral
        && target == ruler(world, world.people[target].faction)
        && city.faction == world.people[target].faction && world.people[target].friendship >= 35;
    case LeaveService: return world.role == Officer;
    case FoundFaction: return world.role == Wanderer && city.faction == Neutral && city.troops == 0
        && !fightingAt(world, world.city) && world.direct >= FoundingTroops;
    case Recruit: return world.direct < MaxDirect && (city.faction == Neutral || city.faction == world.faction)
        && !fightingAt(world, world.city);
    case Wait: return true;
    case AttackCity: case ReinforceCity:
        return world.role == Ruler && city.faction == Player && city.troops >= 2
            && between(target, 0, CityCount) && Cities[world.city].neighbours.contains(CityId(target))
            && (action == ReinforceCity ? world.cities[target].faction == Player
                : world.cities[target].faction != Player && !fightingAt(world, CityId(target)));
    case CancelOrder: return world.order.action != Wait;
    case FromGarrison: return world.role == Ruler && city.faction == Player && city.troops > 1 && world.direct < MaxDirect;
    case ToGarrison: return world.role == Ruler && city.faction == Player && city.troops < MaxGarrison && world.direct > 0;
    }
    return false;
}

bool act(World &world, Action action, int target)
{
    if (!canAct(world, action, target))
        return false;
    switch (action) {
    case Move:
        world.city = CityId(target);
        for (auto &person : world.people)
            if (person.companion)
                person.city = world.city;
        log(world, Arrival, world.city);
        break;
    case Visit:
        world.people[target].friendship = qMin(100, world.people[target].friendship + 20);
        log(world, VisitFriend, target, world.people[target].friendship);
        break;
    case RequestTroops: {
        auto &city = world.cities[world.city];
        const int recruits = availableLoan(world);
        city.troops -= recruits;
        world.loans.append({ world.city, city.faction, recruits, world.turn + 4 });
        log(world, LoanGranted, world.city, recruits);
        break;
    }
    case Invite:
        world.people[target].companion = true;
        log(world, JoinParty, target);
        break;
    case EnterService:
        world.role = Officer;
        world.faction = world.people[target].faction;
        log(world, JoinedFaction, world.faction);
        break;
    case LeaveService:
        log(world, LeftFaction, world.faction);
        world.role = Wanderer;
        world.faction = Neutral;
        returnLoans(world, 100);
        break;
    case FoundFaction:
        world.role = Ruler;
        world.faction = Player;
        world.cities[world.city] = { Player, world.direct };
        world.direct = 0;
        returnLoans(world, 100);
        log(world, FoundedFaction, world.city);
        break;
    case Recruit: {
        const int count = qMin(10, MaxDirect - world.direct);
        world.direct += count;
        log(world, Recruited, count);
        break;
    }
    case Wait:
        log(world, Waited);
        break;
    case AttackCity: case ReinforceCity:
        world.order = { action, world.city, CityId(target) };
        log(world, OrdersChanged, target, action);
        return true;
    case CancelOrder:
        world.order = {};
        log(world, OrdersCancelled);
        return true;
    case FromGarrison: {
        auto &city = world.cities[world.city];
        const int troops = qMin(RosterTransfer, qMin(city.troops - 1, MaxDirect - world.direct));
        city.troops -= troops;
        world.direct += troops;
        log(world, TroopsTransferred, troops, action);
        return true;
    }
    case ToGarrison: {
        auto &city = world.cities[world.city];
        const int troops = qMin(RosterTransfer, qMin(world.direct, MaxGarrison - city.troops));
        city.troops += troops;
        world.direct -= troops;
        log(world, TroopsTransferred, troops, action);
        return true;
    }
    }
    world.people[world.hero].city = world.city;
    world.people[world.hero].faction = world.faction;
    advance(world);
    // An autonomous conquest can end the player's appointment.
    world.people[world.hero].faction = world.faction;
    return true;
}

const Battle *findBattle(const World &world, int id)
{
    for (const auto &battle : world.battles)
        if (battle.id == id)
            return &battle;
    return nullptr;
}

PersonId defenderAt(const World &world, const Battle &battle)
{
    if (battle.defender == Neutral)
        return PersonCount;
    const auto commander = ruler(world, battle.defender);
    const auto isPresent = [&](PersonId id) {
        return world.people[id].city == battle.target && world.people[id].faction == battle.defender;
    };
    if (isPresent(commander))
        return commander;
    for (int index = 0; index < PersonCount; ++index)
        if (isPresent(PersonId(index)))
            return PersonId(index);
    return PersonCount;
}

bool canFight(const World &world, const Battle &battle, Plan plan)
{
    if (plan == Command) {
        return world.turn < MaxTurns && world.role == Ruler && battle.attacker == Player
            && (world.city == battle.source || world.city == battle.target);
    }
    if ((world.city != battle.target && !Cities[world.city].neighbours.contains(battle.target))
        || world.turn >= MaxTurns || battle.defender == Neutral)
        return false;
    const PersonId local = defenderAt(world, battle);
    if (world.faction != battle.defender && (local == PersonCount || world.people[local].friendship < 60))
        return false;
    return (plan == Guard && local != PersonCount) || (plan == Strike && battle.attacker != world.faction
        && world.direct + loanTroops(world) >= requiredTroops(battle));
}

std::optional<EscortContract> offerEscort(const World &world)
{
    if (world.id.isEmpty() || world.escort || world.pending.battleId || world.turn >= MaxTurns
        || world.nextActivityId >= MaxActivityId)
        return std::nullopt;
    const auto origin = world.city;
    const auto faction = world.cities[origin].faction;
    if (faction == Neutral)
        return std::nullopt;
    const auto &roads = Cities[origin].neighbours;
    auto destination = std::find_if(roads.cbegin(), roads.cend(), [&](CityId city) {
        return world.cities[city].faction == faction;
    });
    if (destination == roads.cend()) {
        destination = std::find_if(roads.cbegin(), roads.cend(), [&](CityId city) {
            return world.cities[city].faction != Neutral;
        });
    }
    if (destination == roads.cend())
        return std::nullopt;
    PersonId patron = PersonCount;
    for (int index = 0; index < PersonCount; ++index) {
        const auto &person = world.people[index];
        if (index != world.hero && person.city == origin && person.faction == faction) {
            patron = PersonId(index);
            break;
        }
    }
    if (patron == PersonCount)
        patron = ruler(world, faction);
    if (patron == world.hero) {
        for (int index = 0; index < PersonCount; ++index) {
            if (index != world.hero && (world.people[index].city == origin || world.people[index].city == *destination)) {
                patron = PersonId(index);
                break;
            }
        }
    }
    if (patron == world.hero)
        return std::nullopt;
    return EscortContract { world.nextActivityId, origin, *destination, world.cities[*destination].faction,
        patron, world.turn + EscortDuration };
}

bool acceptEscort(World &world)
{
    auto contract = offerEscort(world);
    if (!contract)
        return false;
    ++world.nextActivityId;
    world.escort = contract;
    log(world, EscortAccepted, contract->origin, contract->destination);
    return true;
}

bool canStartEscort(const World &world)
{
    return world.escort && world.turn < MaxTurns && world.city == world.escort->destination
        && world.turn < world.escort->due && world.cities[world.city].faction == world.escort->receivingFaction;
}

bool canDuel(const World &world, PersonId person)
{
    return !world.id.isEmpty() && !world.pending.battleId && world.turn < MaxTurns
        && world.nextActivityId < MaxActivityId && between(person, 0, PersonCount)
        && person != world.hero && world.people[person].city == world.city;
}

bool beginDuel(World &world, PersonId person)
{
    if (!canDuel(world, person))
        return false;
    world.pending = { world.nextActivityId++, Duel, person };
    return true;
}

bool settle(World &world, int battleId, bool won)
{
    if (battleId <= 0 || world.pending.battleId != battleId)
        return false;
    const auto pending = world.pending;
    const Plan plan = pending.plan;
    if (plan == Duel || plan == Escort) {
        if (plan == Duel && (pending.subject == PersonCount || world.people[pending.subject].city != world.city))
            return false;
        if (plan == Escort && (!canStartEscort(world) || world.escort->id != battleId))
            return false;
        world.pending = {};
        if (plan == Duel) {
            if (won) {
                auto &person = world.people[pending.subject];
                person.friendship = qMin(100, person.friendship + DuelFriendshipReward);
                world.preparedJink = true;
            }
            log(world, won ? DuelWon : DuelLost, pending.subject);
        } else {
            if (pending.preparedCard >= 0)
                world.preparedJink = false;
            if (won) {
                const auto contract = *world.escort;
                world.escort.reset();
                addTroops(world.cities[contract.destination], EscortGarrisonReward);
                world.direct = qMin(MaxDirect, world.direct + EscortTroopReward);
                auto &patron = world.people[contract.patron];
                patron.friendship = qMin(100, patron.friendship + EscortFriendshipReward);
                log(world, EscortDelivered, contract.destination);
            } else {
                loseEscort(world, EscortFailed);
            }
        }
        advance(world);
        world.people[world.hero].faction = world.faction;
        return true;
    }
    if (world.settledBattleId == battleId)
        return false;
    const auto *active = findBattle(world, battleId);
    if (!active)
        return false;
    const Battle battle = *active;
    const PersonId local = defenderAt(world, battle);
    for (int index = 0; index < world.battles.size(); ++index)
        if (world.battles[index].id == battleId) {
            world.battles.removeAt(index);
            break;
        }
    world.pending = {};
    world.settledBattleId = battleId;
    if (pending.preparedCard >= 0)
        world.preparedJink = false;
    log(world, won ? Victory : Defeat, battle.target, plan);
    if (won && plan == Guard && local != PersonCount && local != world.hero) {
        if (world.city == battle.target) {
            const auto &roads = Cities[battle.target].neighbours;
            const auto refuge = std::find_if(roads.cbegin(), roads.cend(), [&](CityId city) {
                return world.cities[city].faction != battle.attacker && !fightingAt(world, city);
            });
            if (refuge != roads.cend())
                world.city = *refuge;
        }
        for (auto &person : world.people)
            if (person.companion)
                person.city = world.city;
        auto &friendPerson = world.people[local];
        friendPerson.city = world.city;
        friendPerson.companion = true;
        log(world, JoinParty, local);
    }
    const bool held = plan == Command ? !won : plan == Strike ? won : world.cities[battle.target].troops >= battle.troops;
    resolveAttack(world, battle, held, plan == Command ? 1 : 8);
    if (plan != Command) {
        world.direct = world.direct * (won ? 80 : 50) / 100;
        returnLoans(world, won ? 80 : 50);
    }
    advance(world);
    world.people[world.hero].city = world.city;
    world.people[world.hero].faction = world.faction;
    return true;
}

QJsonObject encode(const World &world)
{
    QJsonArray cities, people, postures, loans, battles, events;
    for (const auto &city : world.cities)
        cities.append(row({ city.faction, city.troops }));
    for (const auto &person : world.people)
        people.append(row({ person.city, person.faction, person.friendship, person.companion }));
    for (const Posture posture : world.postures)
        postures.append(posture);
    for (const auto &loan : world.loans)
        loans.append(row({ loan.source, loan.lender, loan.troops, loan.due }));
    for (const auto &battle : world.battles)
        battles.append(row({ battle.id, battle.source, battle.target, battle.attacker, battle.defender,
            battle.enemy, battle.troops, battle.due }));
    for (const auto &event : world.events)
        events.append(row({ event.type, event.turn, event.first, event.second }));
    QJsonValue escort = QJsonValue::Null;
    if (world.escort) {
        const auto &mission = *world.escort;
        escort = row({ mission.id, mission.origin, mission.destination, mission.receivingFaction, mission.patron, mission.due });
    }
    return { { "version", 2 }, { "id", world.id }, { "hero", world.hero }, { "city", world.city },
        { "role", world.role }, { "faction", world.faction }, { "direct", world.direct }, { "turn", world.turn },
        { "nextBattle", world.nextBattleId }, { "settledBattle", world.settledBattleId },
        { "cities", cities }, { "people", people }, { "postures", postures }, { "loans", loans },
        { "battles", battles }, { "events", events },
        { "nextActivity", world.nextActivityId }, { "preparedJink", world.preparedJink }, { "escort", escort },
        { "pending", row({ world.pending.battleId, world.pending.plan, world.pending.subject, world.pending.preparedCard }) },
        { "order", row({ world.order.action, world.order.source, world.order.target }) } };
}

bool decode(const QJsonObject &document, World *world)
{
    const auto cities = document.value("cities").toArray();
    const auto people = document.value("people").toArray();
    const auto postures = document.value("postures").toArray();
    const int version = document.value("version").toInt();
    if ((version != 1 && version != 2) || cities.size() != CityCount
        || people.size() != PersonCount || postures.size() != FactionCount
        || !document.value("loans").isArray() || !document.value("battles").isArray() || !document.value("events").isArray())
        return false;
    World next;
    next.id = document.value("id").toString();
    if (QUuid(next.id).isNull())
        return false;
    Record basic { { document.value("hero"), document.value("city"), document.value("role"), document.value("faction"),
        document.value("direct"), document.value("turn"), document.value("nextBattle"), document.value("settledBattle") } };
    next.hero = PersonId(basic.read(0, PersonCount));
    next.city = CityId(basic.read(0, CityCount));
    next.role = Role(basic.read(Wanderer, Ruler + 1));
    next.faction = Faction(basic.read(Neutral, FactionCount));
    next.direct = basic.read(0, MaxDirect + 1);
    next.turn = basic.read(0, MaxTurns + 1);
    next.nextBattleId = basic.read(1, (MaxTurns + 1) * FactionCount);
    next.settledBattleId = basic.read(0, next.nextBattleId);
    if (!basic.complete() || !isHero(next.hero)
        || (next.role == Wanderer && next.faction != Neutral)
        || (next.role == Officer && !between(next.faction, Liu, Player))
        || (next.role == Ruler && next.faction != Player))
        return false;

    for (int index = 0; index < CityCount; ++index) {
        Record record { cities.at(index).toArray() };
        auto &city = next.cities[index];
        city.faction = Faction(record.read(Neutral, FactionCount));
        city.troops = record.read(0, MaxGarrison + 1);
        if (!record.complete())
            return false;
    }
    for (int index = 0; index < PersonCount; ++index) {
        Record record { people.at(index).toArray() };
        auto &person = next.people[index];
        person.city = CityId(record.read(0, CityCount));
        person.faction = Faction(record.read(Neutral, FactionCount));
        person.friendship = record.read(0, 101);
        person.companion = record.read(0, 2) != 0;
        if (!record.complete() || (person.companion && (person.city != next.city || index == next.hero)))
            return false;
    }
    for (int index = 0; index < FactionCount; ++index) {
        const int value = postures.at(index).toInt(-1);
        if (!between(value, Hold, Advance + 1))
            return false;
        next.postures[index] = Posture(value);
    }
    QSet<int> dueDates;
    const auto loans = document.value("loans").toArray();
    for (const auto item : loans) {
        Record record { item.toArray() };
        const auto source = CityId(record.read(0, CityCount));
        const auto lender = Faction(record.read(Liu, Player));
        const int troops = record.read(1, MaxDirect + 1);
        const int due = record.read(next.turn + 1, next.turn + 4);
        if (!record.complete() || dueDates.contains(due))
            return false;
        dueDates.insert(due);
        next.loans.append({ source, lender, troops, due });
    }
    if (loanTroops(next) > MaxDirect)
        return false;
    QSet<int> battleIds, battleTargets;
    const auto battles = document.value("battles").toArray();
    for (const auto item : battles) {
        Record record { item.toArray() };
        Battle battle;
        battle.id = record.read(1, next.nextBattleId);
        battle.source = CityId(record.read(0, CityCount));
        battle.target = CityId(record.read(0, CityCount));
        battle.attacker = Faction(record.read(Liu, FactionCount));
        battle.defender = Faction(record.read(Neutral, FactionCount));
        battle.enemy = PersonId(record.read(0, PersonCount));
        battle.troops = record.read(1, MaxGarrison + 1);
        battle.due = record.read(next.turn + 1, next.turn + 5);
        if (!record.complete() || battle.id == next.settledBattleId || battleIds.contains(battle.id)
            || battleTargets.contains(battle.target) || !Cities[battle.source].neighbours.contains(battle.target)
            || battle.attacker == battle.defender || next.cities[battle.target].faction != battle.defender)
            return false;
        battleIds.insert(battle.id);
        battleTargets.insert(battle.target);
        next.battles.append(battle);
    }
    const auto events = document.value("events").toArray();
    if (events.size() > MaxEvents)
        return false;
    for (const auto item : events) {
        Record record { item.toArray() };
        const auto event = EventType(record.read(Appeal, version < 2 ? TroopsTransferred + 1 : DuelLost + 1));
        const int turn = record.read(0, next.turn + 1);
        const int first = record.read(0, MaxGarrison + 1);
        const int second = record.read(0, MaxGarrison + 1);
        bool validFields = true;
        switch (event) {
        case Appeal: case CityHeld: case CityFell: case Assault:
            validFields = between(first, 0, CityCount) && between(second, 0, FactionCount);
            break;
        case Victory: case Defeat:
            validFields = between(first, 0, CityCount) && between(second, Guard, version < 2 ? Strike + 1 : Command + 1);
            break;
        case Arrival: case FoundedFaction: case LoanGranted: case LoanReturned:
            validFields = between(first, 0, CityCount);
            break;
        case VisitFriend: case JoinParty:
            validFields = between(first, 0, PersonCount) && second <= 100;
            break;
        case PersonMoved:
            validFields = between(first, 0, PersonCount) && between(second, 0, CityCount);
            break;
        case JoinedFaction: case LeftFaction:
            validFields = between(first, Liu, FactionCount);
            break;
        case Reinforced:
            validFields = between(first, 0, CityCount) && between(second, 0, CityCount);
            break;
        case OrdersChanged:
            validFields = between(first, 0, CityCount) && (second == AttackCity || second == ReinforceCity);
            break;
        case TroopsTransferred:
            validFields = between(first, 1, RosterTransfer + 1) && (second == FromGarrison || second == ToGarrison);
            break;
        case Recruited: case Waited: case OrdersCancelled:
            break;
        case EscortAccepted:
            validFields = between(first, 0, CityCount) && between(second, 0, CityCount)
                && Cities[first].neighbours.contains(CityId(second));
            break;
        case EscortDelivered: case EscortFailed: case EscortExpired: case EscortDestinationLost:
            validFields = between(first, 0, CityCount);
            break;
        case DuelWon: case DuelLost:
            validFields = between(first, 0, PersonCount) && first != next.hero;
            break;
        }
        if (!record.complete() || !validFields)
            return false;
        next.events.append({ event, turn, first, second });
    }
    if (version >= 2) {
        const auto reserve = document.value("preparedJink");
        next.nextActivityId = document.value("nextActivity").toInt();
        if (!reserve.isBool() || !between(next.nextActivityId, 1, MaxActivityId + 1))
            return false;
        next.preparedJink = reserve.toBool();
        const auto value = document.value("escort");
        if (!value.isNull()) {
            Record mission { value.toArray() };
            EscortContract contract;
            contract.id = mission.read(1, next.nextActivityId);
            contract.origin = CityId(mission.read(0, CityCount));
            contract.destination = CityId(mission.read(0, CityCount));
            contract.receivingFaction = Faction(mission.read(Liu, FactionCount));
            contract.patron = PersonId(mission.read(0, PersonCount));
            contract.due = mission.read(next.turn + 1, next.turn + EscortDuration + 1);
            if (!mission.complete() || !Cities[contract.origin].neighbours.contains(contract.destination)
                || contract.patron == next.hero || next.cities[contract.destination].faction != contract.receivingFaction)
                return false;
            next.escort = contract;
        }
    }
    Record pending { document.value("pending").toArray() };
    next.pending.battleId = pending.read(0, qMax(next.nextBattleId, next.nextActivityId));
    next.pending.plan = Plan(pending.read(Guard, version < 2 ? Strike + 1 : Duel + 1));
    if (version >= 2) {
        next.pending.subject = PersonId(pending.read(0, PersonCount + 1));
        next.pending.preparedCard = pending.read(-1, 1000000);
    }
    if (!pending.complete())
        return false;
    const auto &locked = next.pending;
    if (locked.battleId == 0) {
        if (locked.plan != Guard || locked.subject != PersonCount || locked.preparedCard != -1)
            return false;
    } else if (locked.plan == Duel) {
        World unlocked = next;
        unlocked.pending = {};
        if (locked.battleId != next.nextActivityId - 1 || !canDuel(unlocked, locked.subject) || locked.preparedCard != -1)
            return false;
    } else {
        if (locked.subject != PersonCount || (locked.preparedCard >= 0 && !next.preparedJink))
            return false;
        if (locked.plan == Escort) {
            if (!canStartEscort(next) || next.escort->id != locked.battleId)
                return false;
        } else {
            const auto *battle = findBattle(next, locked.battleId);
            if (!battle || !canFight(next, *battle, locked.plan))
                return false;
        }
    }
    Record order { document.value("order").toArray() };
    next.order.action = Action(order.read(Wait, ReinforceCity + 1));
    next.order.source = CityId(order.read(0, CityCount));
    next.order.target = CityId(order.read(0, CityCount));
    if (!order.complete() || (next.order.action != Wait && (next.role != Ruler
            || !Cities[next.order.source].neighbours.contains(next.order.target))))
        return false;
    *world = next;
    return true;
}

} // namespace Career
