#ifndef SKILL_RECEIPT_H
#define SKILL_RECEIPT_H

#include "skill.h"
#include <QPointer>

namespace SkillReceipt {

// A turn receipt can be projected into dynamic player properties many times
// while the engine evaluates targets. Keep one stamp per independent projection.
// Capture before the walk and publish only after completing it. Any property
// writes during the walk force another pass on the next query.
class TurnProjectionStamp
{
public:
    TurnProjectionStamp() = default;
    TurnProjectionStamp(const Room *room, qint64 turn, const QVariantList &receipts);
    bool operator==(const TurnProjectionStamp &other) const;

private:
    QPointer<const QObject> room;
    QList<ServerPlayer *> players;
    QVariantList receipts;
    qint64 turn = 0;
    quint64 names = 0;
    quint64 properties = 0;
};

// The two overloads keep the existing player property and player tag counters.
int nextDispatch(Room *room, ServerPlayer *recipient, const QString &name);
int nextDispatch(ServerPlayer *recipient, const QString &tag);

SkillInstanceRef sourceRef(const QVariantMap &receipt);
QVariantMap create(Room *room, ServerPlayer *recipient, const QString &name, const SkillContext &ctx, int amount);
QVariantMap merge(QVariantList &receipts, Room *room, ServerPlayer *recipient, const QString &name,
                  const SkillContext &ctx, int amount);

QVariantList forPlayer(const Player *recipient, const QString &name);
void addToPlayer(Room *room, ServerPlayer *recipient, const QString &name, const SkillContext &ctx, int amount);
void clearPlayer(Room *room, ServerPlayer *recipient, const QString &name);

QString useKey(Room *room, const QString &name);
void clearUse(Room *room, const QVariant &data, const QString &name);

SkillContext toTriggerContext(const QString &definition, TriggerEvent event, ServerPlayer *player,
                               QVariant &data, const QVariantMap &receipt);
bool containsForPlayer(const SkillContext &ctx, const QString &name);
void collectForPlayer(const QString &definition, const QString &name, TriggerEvent event,
                      ServerPlayer *player, QVariant &data, QList<SkillContext> &contexts);

}

#endif
