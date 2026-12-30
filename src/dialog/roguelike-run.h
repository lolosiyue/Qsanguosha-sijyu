#ifndef QSAN_ROGUELIKE_RUN_H
#define QSAN_ROGUELIKE_RUN_H

#include "roguelike-upgrades.h"
#include "scenario-work.h"

#include <QMap>
#include <QObject>
#include <QVariantMap>
#include <optional>

class RoguelikeRun final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)

public:
    explicit RoguelikeRun(const QString &savePath, QObject *parent = nullptr);
    QVariantMap state() const;
    bool usesExpeditionBattleSkills() const { return m_run.version >= 5; }

    Q_INVOKABLE void newRun();
    Q_INVOKABLE void chooseHero(const QString &id);
    Q_INVOKABLE void chooseRoute(const QString &id);
    Q_INVOKABLE void resumeBattle();
    Q_INVOKABLE void chooseReward(const QString &id);
    Q_INVOKABLE void rerollReward(const QString &id);
    Q_INVOKABLE void abandonRun();
    Q_INVOKABLE QVariantList skillAugmentPreview(const QString &upgradeId) const;

    void reload();
    bool recordBattleResult(const ScenarioWork::StageRunResult &result);
    bool retryBattleResult();
    bool canRetryBattleResult() const { return m_pendingResult.has_value() && !m_saveChangedElsewhere; }
    void battleClosed(const QString &error = {});

signals:
    void stateChanged();
    void battleRequested(const ScenarioWork::WorkLaunch &launch, quint64 seed);

private:
    enum class Phase { Idle, Hero, Camp, Route, Battle, Reward, Victory, Defeat };
    static constexpr int CurrentVersion = 7;

    struct Run {
        int version = CurrentVersion;
        Phase phase = Phase::Idle;
        quint64 seed = 0;
        int stage = 1;
        QString hero;
        int hp = 0;
        int maxHp = 0;
        int legacyBonusDraw = 0;
        QStringList legacySkills;
        QStringList heroOffers;
        QStringList rewardOffers;
        QMap<int, QString> rerolledOffers;
        QStringList upgrades;
        bool eliteSupply = false;
        bool pendingVictory = false;
        std::optional<QSanExpedition::Opening> opening;
        QString route;
        QJsonObject compatibility;
        QString id;
    };

    struct Route {
        QString id;
        QString enemy;
        int hp;
    };

    static QString phaseName(Phase phase);
    static QJsonObject encode(const Run &run);
    static bool decode(const QJsonObject &saved, Run *run);
    static QStringList drawHeroOffers(quint64 seed, int version);
    static QStringList eligibleActionRewards(const Run &run);
    static QStringList drawUpgradeOffers(const Run &run);
    static Run withUpgrade(const Run &run, const QSanExpedition::Upgrade &upgrade);
    static QStringList battleSkills(const Run &run);
    static QStringList sceneSkillGrants(const Run &run);
    static int bonusDraw(const Run &run);
    static int bonusArmor(const Run &run);
    static int victories(const Run &run);
    static QSanExpedition::OpeningProjection projectedOpening(const Run &run, bool difficultRoute);
    static bool upgradeEligible(const Run &run, const QSanExpedition::Upgrade &upgrade, const QList<int> &pool);
    bool canRerollRewardAt(int slot) const;
    bool save(const Run &next);
    void reportError(const QString &error);
    QList<Route> routes() const;
    QStringList legacyRewardIds() const;
    QVariantMap describeLegacyReward(const QString &id) const;
    QVariantMap describeUpgrade(const QString &id, const QList<int> &pool) const;
    QString describeUpgradeOpening(const QSanExpedition::Upgrade &upgrade) const;
    QString inactiveOpeningReason(QSanExpedition::Effect effect, bool difficultRoute,
        const QSanExpedition::OpeningProjection &opening) const;
    QVariantMap describeHero(const QString &id) const;
    QString describeOpening(const QSanExpedition::OpeningProjection &opening) const;
    void preparePendingRewards();
    void startBattle();

    QString m_savePath;
    Run m_run;
    // Snapshot compared under a process lock to prevent a second GUI from replacing this run.
    QJsonObject m_saved;
    QString m_error;
    bool m_saveReadable = true;
    bool m_saveChangedElsewhere = false;
    std::optional<ScenarioWork::WorkLaunch> m_activeBattle;
    std::optional<ScenarioWork::StageRunResult> m_pendingResult;
};

#endif
