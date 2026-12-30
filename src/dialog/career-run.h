#ifndef QSAN_CAREER_RUN_H
#define QSAN_CAREER_RUN_H

#include "career-world.h"
#include "scenario-work.h"

#include <QObject>
#include <QVariantMap>

#include <optional>

class CareerRun final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)

public:
    explicit CareerRun(const QString &savePath, QObject *parent = nullptr);
    QVariantMap state() const;
    void reload();
    bool recordBattleResult(const ScenarioWork::StageRunResult &result);
    void battleClosed(const QString &error = {});
    bool canRetryBattleResult() const;
    QString battleSummary(const ScenarioWork::StageRunResult &result) const;

    Q_INVOKABLE void begin(int hero);
    Q_INVOKABLE void takeAction(int action, int target = 0);
    Q_INVOKABLE void acceptEscort();
    Q_INVOKABLE void launchEscort();
    Q_INVOKABLE void duel(int personId);
    Q_INVOKABLE void fight(int battleId, int plan);
    Q_INVOKABLE void resumeBattle();
    Q_INVOKABLE void cancelBattle();
    Q_INVOKABLE bool retryBattleResult();

signals:
    void stateChanged();
    void battleRequested(const ScenarioWork::WorkLaunch &launch, quint64 seed);

private:
    struct BattleBrief {
        Career::Plan plan;
        Career::CityId city;
        Career::PersonId ally;
        Career::PersonId enemy;
        int enemyDraw = 4;
    };

    bool save(const Career::World &world);
    void reportError(const QString &error);
    std::optional<BattleBrief> battleBrief(const Career::World &world) const;
    QString battleTitle(const BattleBrief &brief) const;
    bool createLaunch(Career::World &world, const BattleBrief &brief, bool lockOpening, ScenarioWork::WorkLaunch *launch);
    void startBattle(Career::World world);
    void launchBattle(const ScenarioWork::WorkLaunch &launch, const BattleBrief &brief);
    QString eventText(const Career::Event &event) const;

    const QString m_savePath;
    Career::World m_world;
    QJsonObject m_saved;
    QString m_error;
    bool m_readable = true;
    bool m_saveChangedElsewhere = false;
    std::optional<ScenarioWork::WorkLaunch> m_activeBattle;
    std::optional<ScenarioWork::StageRunResult> m_pendingResult;
    std::optional<BattleBrief> m_battleBrief;
};

#endif
