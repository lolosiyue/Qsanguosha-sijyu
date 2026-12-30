#ifndef SKILL_RUNTIME_COORDINATOR_H
#define SKILL_RUNTIME_COORDINATOR_H

#include "skill.h"
#include "skill-execution-registry.h"
#include "skill-instance-utils.h"

#include <QSet>
#include <functional>

class Room;

class SkillRuntimeCoordinator
{
    friend class RoomManagedState;
public:
    explicit SkillRuntimeCoordinator(Room &room);
    static bool canReceiveSkillInstance(const Room &room, const ServerPlayer *receiver,
                                        const ServerPlayer *owner, const SkillInstance &instance);

    void attachSkillToPlayer(ServerPlayer *player, const QString &skillName);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const QString &skillName,
                                         const SkillInstanceRef &parentRef);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const QString &skillName,
                                         const SkillInstanceRef &parentRef, bool visible);
    bool detachAttachedSkill(const SkillInstanceRef &ref);
    void syncAttachedChildren(const QString &parent, const QString &child, bool lordOnly);
    void syncSharedLordSkills(const Skill *definition);
    SkillInstanceRef beginAcceptedViewAsEffect(ServerPlayer *player, const QString &skillName,
                                               const SkillContext &accepted);
    void endAcceptedViewAsEffect(const SkillInstanceRef &ref);
    bool isAcceptedViewAsEffect(const SkillInstanceRef &ref) const;

    int detachSkillFromPlayer(ServerPlayer *player, const QString &skillName,
                              bool isEquip, bool acquireOnly, bool eventAndLog);
    int discardSkillInstance(ServerPlayer *chooser, ServerPlayer *owner,
                             const QString &skillName, bool eventAndLog);
    void handleAcquireDetachSkills(ServerPlayer *player, const QStringList &skillNames,
                                   bool acquireOnly, bool getmark, bool eventAndLog);
    int acquireSkill(ServerPlayer *player, const Skill *skill, bool open,
                     bool getmark, bool eventAndLog);
    int acquireSkill(ServerPlayer *player, const QString &skillName, bool open,
                     bool getmark, bool eventAndLog);
    // Donor-compatible slot-aware acquisition.  The legacy overload above
    // remains head-bound; this path binds the root and related helpers before
    // publishing their instance upserts.
    int acquireSkillForSlot(ServerPlayer *player, const QString &skillName,
                            bool head, bool open, bool getmark,
                            bool eventAndLog);
    int acquireSkillUnbound(ServerPlayer *player, const QString &skillName,
                            bool open, bool getmark, bool eventAndLog);
    int acquireSkillFromEffect(ServerPlayer *player, const QString &skillName,
                               const SkillContext &accepted, bool open,
                               bool getmark, bool eventAndLog);
    int acquireSkillFromEffect(ServerPlayer *player, const QString &skillName,
                               const SkillContext &accepted, const std::function<void(int)> &committed,
                               bool open, bool getmark, bool eventAndLog);

    void notifySkillInstanceSnapshot(ServerPlayer *receiver);
    void notifySkillInstanceUpsert(ServerPlayer *owner, const SkillInstance &instance);
    void notifySkillInstanceRemove(ServerPlayer *owner, const SkillInstance &instance);
    void notifySkillInstanceAmount(ServerPlayer *owner, const SkillInstance &instance);
    void notifySkillInstanceCorrectState(ServerPlayer *owner, const SkillInstance &instance,
                                         const QString &operation,
                                         const QString &key = QString(),
                                         const QVariant &value = QVariant());
    void notifySkillInstanceState(ServerPlayer *owner, const SkillInstance &instance,
                                  const QString &operation,
                                  const QString &key = QString(),
                                  const QVariant &value = QVariant(), bool publicStateChanged = false);

    int getSkillInstanceAmount(const SkillInstanceRef &ref, bool *ok = nullptr) const;
    bool setSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, int amount,
                                const QString &reason);
    bool addSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, int delta,
                                const QString &reason);
    bool resetSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref,
                                  const QString &reason);
    bool setSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref,
                                      const QString &key, const QVariant &value);
    bool removeSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref,
                                         const QString &key);
    bool clearSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref);

    void addSkillInvalidity(ServerPlayer *target, const QString &skillName,
                            const QString &sourceName, const QString &reason,
                            int instanceId);
    void removeSkillInvalidity(ServerPlayer *target, const QString &skillName,
                               const QString &sourceName, const QString &reason,
                               int instanceId);
    void clearSkillInvalidityBySource(ServerPlayer *source);

    SkillInstanceRef resolveSkillInstanceRootRef(const SkillInstanceRef &ref,
                                                bool followFrozenSource = true) const;
    bool resolveCardSkillInstance(CardUseStruct &use);

    bool reserveActiveSkillUsage(const ViewAsSkillV2 *skill, const SkillContext &context);
    QVariantMap describeSkillUsage(ServerPlayer *owner, const SkillInstance &instance) const;
    void releaseActiveSkillUsage(const ViewAsSkillV2 *skill, const SkillContext &context);
    void commitActiveSkillUsage(const ViewAsSkillV2 *skill, const SkillContext &context);

    SkillExecutionRegistry::Guard beginSkillExecution(const QVariant &backingData);
    SkillExecutionRegistry::Guard beginSkillExecution(SkillContext &context,
                                                       const QVariant &backingData);
    SkillExecutionRegistry::Entry *findSkillExecution(qint64 executionID) const;
    SkillContext getSkillExecutionContext(qint64 executionID) const;
    void setSkillExecutionContext(qint64 executionID, const SkillContext &context);

private:
    int acquireSkillInternal(ServerPlayer *player, const QString &skillName,
                              bool head, bool open, bool getmark, bool eventAndLog,
                              const SkillContext *accepted, bool unbound = false,
                              const std::function<void(int)> &committed = {});
    int chooseSkillInstance(ServerPlayer *chooser, ServerPlayer *owner,
                            const QString &skillName, bool visibleOnly,
                            bool acquiredOnly);
    bool removeSkillInstanceFromPlayer(ServerPlayer *owner, const QString &skillName,
                                       int instanceId, bool isEquip, bool eventAndLog);

    struct AttachmentSync {
        QList<SkillInstanceRef> parents;
        QList<ServerPlayer *> seats;
        quint64 skills;
        quint64 links;
        quint64 life;
        quint64 names;
    };
    QMap<QPair<QString, QString>, AttachmentSync> m_attachmentSync;
    struct LordSkillSeats {
        quint64 generation = 0;
        QList<ServerPlayer *> seats;
        QList<int> candidates;
    };
    QHash<QString, LordSkillSeats> m_lordSkillSeats;
    Room &m_room;
    QMap<QString, SkillInstanceRef> m_acceptedViewAsEffects;
    QSet<QString> m_changingSkillAmounts;
    SkillInstanceUtils::UsageReservationLedger m_activeSkillUsageReservations;
};

#endif
