#ifndef QSAN_CAREER_WORLD_H
#define QSAN_CAREER_WORLD_H

#include <QJsonObject>
#include <QList>
#include <QString>

#include <array>
#include <optional>

namespace Career {

enum CityId { Xiaopei, Pengcheng, Xiapi, Langya, Guangling, Shouchun, CityCount };
enum PersonId { LiuBei, ZhaoYun, GuanYu, ZhangFei, LvBu, GaoShun, YuanShu, HuaXiong, PersonCount };
enum Faction { Neutral, Liu, Lu, Yuan, Player, FactionCount };
enum Role { Wanderer, Officer, Ruler };
enum Posture { Hold, Advance };
enum Plan { Guard, Strike, Command, Escort, Duel };
enum Action { Move, Visit, RequestTroops, Invite, EnterService, LeaveService, FoundFaction, Recruit, Wait,
    AttackCity, ReinforceCity, CancelOrder, FromGarrison, ToGarrison };
enum EventType { Appeal, Arrival, VisitFriend, LoanGranted, JoinParty, JoinedFaction, LeftFaction, FoundedFaction,
    Recruited, Waited, Reinforced, Assault, Victory, Defeat, CityHeld, CityFell, PersonMoved, LoanReturned,
    OrdersChanged, OrdersCancelled, TroopsTransferred, EscortAccepted, EscortDelivered, EscortFailed,
    EscortExpired, EscortDestinationLost, DuelWon, DuelLost };

constexpr int FoundingTroops = 5;
constexpr int EscortDuration = 3;
constexpr int EscortGarrisonReward = 15;
constexpr int EscortTroopReward = 5;
constexpr int EscortFriendshipReward = 10;
constexpr int DuelFriendshipReward = 15;

struct CityDefinition {
    const char *name;
    int x;
    int y;
    QList<CityId> neighbours;
};

struct PersonDefinition {
    const char *general;
    const char *name;
};

struct City {
    Faction faction = Neutral;
    int troops = 0;
};

struct Person {
    CityId city = Xiaopei;
    Faction faction = Neutral;
    int friendship = 0;
    bool companion = false;
};

struct Loan {
    CityId source = Xiaopei;
    Faction lender = Neutral;
    int troops = 0;
    int due = 0;
};

struct Battle {
    int id = 0;
    CityId source = Xiaopei;
    CityId target = Xiaopei;
    Faction attacker = Neutral;
    Faction defender = Neutral;
    PersonId enemy = HuaXiong;
    int troops = 0;
    int due = 0;
};

struct PendingBattle {
    int battleId = 0;
    Plan plan = Guard;
    PersonId subject = PersonCount;
    int preparedCard = -1;
};

struct EscortContract {
    int id = 0;
    CityId origin = Pengcheng;
    CityId destination = Xiapi;
    Faction receivingFaction = Neutral;
    PersonId patron = GaoShun;
    int due = 0;
};

struct Order {
    Action action = Wait;
    CityId source = Xiaopei;
    CityId target = Xiaopei;
};

struct Event {
    EventType type = Appeal;
    int turn = 0;
    int first = 0;
    int second = 0;
};

struct World {
    QString id;
    PersonId hero = ZhaoYun;
    CityId city = Xiaopei;
    Role role = Wanderer;
    Faction faction = Neutral;
    int direct = 0;
    int turn = 0;
    int nextBattleId = 1;
    int settledBattleId = 0;
    int nextActivityId = 1;
    bool preparedJink = false;
    std::array<City, CityCount> cities;
    std::array<Person, PersonCount> people;
    std::array<Posture, FactionCount> postures {};
    QList<Loan> loans;
    QList<Battle> battles;
    QList<Event> events;
    PendingBattle pending;
    Order order;
    std::optional<EscortContract> escort;
};

const std::array<CityDefinition, CityCount> &cityDefinitions();
const std::array<PersonDefinition, PersonCount> &personDefinitions();
World start(const QString &id, PersonId hero);
int loanTroops(const World &world);
int requiredTroops(const Battle &battle);
int availableLoan(const World &world);
bool canAct(const World &world, Action action, int target);
bool act(World &world, Action action, int target);
const Battle *findBattle(const World &world, int id);
PersonId defenderAt(const World &world, const Battle &battle);
bool canFight(const World &world, const Battle &battle, Plan plan);
std::optional<EscortContract> offerEscort(const World &world);
bool acceptEscort(World &world);
bool canStartEscort(const World &world);
bool canDuel(const World &world, PersonId person);
bool beginDuel(World &world, PersonId person);
bool settle(World &world, int battleId, bool won);
QJsonObject encode(const World &world);
bool decode(const QJsonObject &document, World *world);

} // namespace Career

#endif
