#pragma once

#include "homecardmodel.h"

#include <QAbstractListModel>
#include <QHash>
#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

class HomeGeneralModel final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY filterChanged)
    Q_PROPERTY(bool loaded READ isLoaded NOTIFY filterChanged)

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        DisplayNameRole,
        CompanionsRole,
        CompanionLabelRole,
        NicknameRole,
        KingdomRole,
        KingdomsRole,
        GenderRole,
        GenderDisplayRole,
        KingdomDisplayRole,
        MaxHpRole,
        StartHpRole,
        PackageRole,
        PackageNameRole,
        HiddenRole,
        LordRole
    };

    struct Row {
        QString name;
        QString displayName;
        QString companions;
        QString companionLabel;
        QString nickname;
        QString kingdom;
        QString kingdoms;
        QString gender;
        QString genderDisplay;
        QString kingdomDisplay;
        QString package;
        QString packageName;
        int maxHp = 0;
        int startHp = 0;
        bool hidden = false;
        bool lord = false;
    };

    explicit HomeGeneralModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    bool isLoaded() const;
    void ensureLoaded();
    void applyFilter(const QVariantMap &filters);

    Q_INVOKABLE bool containsName(const QString &name) const;
    Q_INVOKABLE QString nameAt(int row) const;
    Q_INVOKABLE int indexOfName(const QString &name) const;

signals:
    void filterChanged();

private:
    QVector<Row> m_all;
    QVector<int> m_shown;
    bool m_loaded = false;
};

class HomeController final : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(bool updateAvailable
               READ updateAvailable
               NOTIFY updateAvailableChanged)
    Q_PROPERTY(QUrl backgroundImage READ backgroundImage NOTIFY backgroundChanged)
    Q_PROPERTY(QUrl portraitBackgroundImage READ portraitBackgroundImage NOTIFY backgroundChanged)
    Q_PROPERTY(QUrl characterImage READ characterImage NOTIFY characterImageChanged)
    Q_PROPERTY(QString homeCharacter READ homeCharacter NOTIFY characterImageChanged)
    Q_PROPERTY(QUrl logoImage READ logoImage CONSTANT)
    Q_PROPERTY(bool hasVideoSupport READ hasVideoSupport CONSTANT)
    // User setting for the video background; when off, no QML Video component is created at all.
    Q_PROPERTY(bool videoBackgroundEnabled READ videoBackgroundEnabled CONSTANT)
    // Structured result for the video background. QML writes its verdict here as soon
    // as it has one; --multimedia-smoke reads this map instead of judging success by "console error or not".
    Q_PROPERTY(QVariantMap videoStatus READ videoStatus NOTIFY videoStatusChanged)
    Q_PROPERTY(bool isDarkTheme READ isDarkTheme NOTIFY themeChanged)
    Q_PROPERTY(QString playerName READ playerName NOTIFY playerInfoChanged)
    Q_PROPERTY(QUrl playerAvatar READ playerAvatar NOTIFY playerInfoChanged)
    Q_PROPERTY(QString currentGameModeName READ currentGameModeName NOTIFY gameModeChanged)
    Q_PROPERTY(QString currentPage READ currentPage NOTIFY currentPageChanged)
    Q_PROPERTY(HomeGeneralModel *generalModel READ generalModel CONSTANT)
    Q_PROPERTY(HomeCardModel *cardModel READ cardModel CONSTANT)
    Q_PROPERTY(int artRevision READ artRevision NOTIFY artRevisionChanged)
    Q_PROPERTY(qreal uiScale READ uiScale NOTIFY visualSettingsChanged)
    Q_PROPERTY(QString visualMode READ visualMode NOTIFY visualSettingsChanged)
    Q_PROPERTY(bool tvMode READ tvMode NOTIFY tvModeChanged)
    // While the boot splash shows, HomeScene warms its catalog pages and holds its
    // entrance until this turns false.
    Q_PROPERTY(bool bootSplashActive READ bootSplashActive NOTIFY bootSplashActiveChanged)

public:
    explicit HomeController(QObject *parent = nullptr);

    QString version() const;
    bool updateAvailable() const;
    QUrl backgroundImage() const;
    QUrl portraitBackgroundImage() const;
    QUrl characterImage() const;
    QString homeCharacter() const;
    Q_INVOKABLE bool setHomeCharacter(const QString &generalName);
    Q_INVOKABLE void clearHomeCharacter();
    QUrl logoImage() const;
    bool hasVideoSupport() const;
    bool videoBackgroundEnabled() const;
    QVariantMap videoStatus() const;
    // Final state of the video background as reported by QML. reason uses the
    // MultimediaSmokeReport string set (ok / not_requested / disabled / asset_missing / backend_unavailable /
    // codec_unsupported / playback_error / fallback_ok).
    Q_INVOKABLE void reportVideoStatus(const QString &reason, const QString &error);
    // Called once the static background has actually taken over. Deliberately separate from reportVideoStatus():
    // the original failure reason must not be overwritten by "fallback_ok", or CI cannot tell missing assets from unsupported codecs.
    Q_INVOKABLE void confirmVideoFallback();
    Q_INVOKABLE bool localFileExists(const QUrl &url) const;

    QString playerName() const;
    QUrl playerAvatar() const;
    QString currentGameModeName() const;

    bool isDarkTheme() const;
    Q_INVOKABLE void toggleTheme();

    QString currentPage() const;
    HomeGeneralModel *generalModel();
    HomeCardModel *cardModel();

    Q_INVOKABLE void quickJoin();
    Q_INVOKABLE void joinGame();
    Q_INVOKABLE void startServer();
    Q_PROPERTY(bool authorContentAvailable READ authorContentAvailable CONSTANT)
    bool authorContentAvailable() const;
    Q_INVOKABLE void openAuthorContent();
    Q_INVOKABLE void openScenarioWorks();
    Q_PROPERTY(bool scenarioWorksAvailable READ scenarioWorksAvailable CONSTANT)
    bool scenarioWorksAvailable() const;
    // MainWindow shows the works page after preparing the shared work library.
    void openScenarioWorksPage();
    Q_PROPERTY(bool roguelikeAvailable READ roguelikeAvailable CONSTANT)
    bool roguelikeAvailable() const;
    Q_INVOKABLE void openRoguelike();
    void openRoguelikePage();
    Q_INVOKABLE void openCareer();
    Q_INVOKABLE void openCharacterGrowth();
    void openCareerPage();

    Q_INVOKABLE void openHome();
    Q_INVOKABLE void openGenerals();
    Q_INVOKABLE void openCards();
    Q_INVOKABLE void openReplays();
    Q_INVOKABLE void openSettings();
    Q_INVOKABLE void openAbout();
    Q_INVOKABLE void checkUpdates();
    Q_PROPERTY(bool contentManagerAvailable READ contentManagerAvailable CONSTANT)
    bool contentManagerAvailable() const;
    Q_INVOKABLE void openContentManager();

    // Replays page: manages the replay files directly inside the record directory.
    Q_INVOKABLE QString recordFolder() const;
    Q_INVOKABLE QVariantList replayFiles() const;
    Q_INVOKABLE QVariantMap replayDetails(const QString &path) const;
    Q_INVOKABLE void playReplay(const QString &path);
    // Opens the legacy file dialog for a replay outside the record directory.
    Q_INVOKABLE void browseReplay();
    Q_INVOKABLE void openRecordFolder() const;
    // Each returns the resulting path, or an empty string on failure.
    Q_INVOKABLE QString convertReplay(const QString &path) const;
    Q_INVOKABLE QString renameReplay(const QString &path, const QString &name) const;
    Q_INVOKABLE bool deleteReplay(const QString &path) const;

    Q_INVOKABLE QString translate(const QString &key) const;
    Q_INVOKABLE QString qtTranslate(const QString &context, const QString &source) const;
    Q_INVOKABLE QString kingdomColor(const QString &kingdom) const;
    Q_INVOKABLE QVariantList kingdoms() const;
    Q_INVOKABLE QUrl kingdomIcon(const QString &kingdom) const;

    Q_INVOKABLE QVariantList generals() const;
    Q_INVOKABLE QVariantList generalPackages() const;
    Q_INVOKABLE QVariantMap generalDetails(const QString &generalName) const;
    Q_INVOKABLE QUrl generalCardImage(const QString &generalName) const;
    Q_INVOKABLE QUrl generalFullImage(const QString &generalName) const;
    Q_INVOKABLE QUrl magatamaImage(int index) const;
    Q_INVOKABLE QUrl hujiaImage() const;
    Q_INVOKABLE QUrl lordIcon() const;
    Q_INVOKABLE QUrl navButtonImage(const QString &name) const;
    // Optional local artwork in qml/home/art/ (not in the repository); empty when absent.
    Q_INVOKABLE QUrl homeArtImage(const QString &name) const;
    Q_INVOKABLE qreal generalOverlayLuma(const QString &generalName) const;
    Q_INVOKABLE void playAudio(const QString &path) const;
    Q_INVOKABLE void playCardAudio(int cardId, const QString &variant) const;
    Q_INVOKABLE void applyGeneralFilter(const QVariantMap &filters);
    // Call only while the home page is idle; warm the default-filtered catalog unless loaded, preserving user filters.
    Q_INVOKABLE void warmGeneralCatalog();
    Q_INVOKABLE QUrl prefetchArtUrl(int index) const;

    int artRevision() const;
    Q_INVOKABLE QVariantList heroSkinList(const QString &generalName) const;
    Q_INVOKABLE void setHeroSkin(const QString &generalName, int skinIndex);
    Q_INVOKABLE void setGeneralBanned(const QString &generalName, bool banned);
    Q_INVOKABLE void setUserAvatar(const QString &generalName);
    Q_INVOKABLE int generalGridColumns() const;
    Q_INVOKABLE void setGeneralGridColumns(int columns);

    Q_INVOKABLE QUrl randomBackdrop() const;

    Q_INVOKABLE void refreshCharacterImage();

    // Re-emit the player-info-changed signal when MainWindow returns to the home page.
    Q_INVOKABLE void refreshPlayerInfo();

    qreal uiScale() const;
    QString visualMode() const;
    bool tvMode() const;
    Q_INVOKABLE void notifyVisualSettings();

    bool bootSplashActive() const;
    void setBootSplashActive(bool active);
    // HomeScene: the share of catalog pages under the boot splash done so far (0-1).
    Q_INVOKABLE void reportBootProgress(qreal done);
    // HomeScene: the catalog pages under the boot splash have loaded and drawn once.
    Q_INVOKABLE void reportBootPagesReady();

signals:
    void videoStatusChanged();
    void quickJoinRequested();
    void joinGameRequested();
    void scenarioWorksRequested();
    void roguelikeRequested();
    void careerRequested();
    void characterGrowthRequested();

    void generalsRequested();
    void cardsRequested();
    void replaysRequested();
    void replayFileRequested(const QString &path);
    void aboutRequested();
    void updateCheckRequested();
    void contentManagerRequested();

    void qmlSceneRequested(const QUrl &source);
    void updateAvailableChanged();
    void characterImageChanged();
    void themeChanged();
    void backgroundChanged();
    void playerInfoChanged();
    void gameModeChanged();
    void currentPageChanged();
    void artRevisionChanged();
    void visualSettingsChanged();
    void tvModeChanged();
    void bootSplashActiveChanged();
    void bootProgress(qreal done);
    void bootPagesReady();

private:
    void switchQmlScene(const QUrl &source);
    void setCurrentPage(const QString &page);

    bool m_updateAvailable = false;
    uint m_characterVersion = 0;
    int m_artRevision = 0;
    QString m_currentPage = QStringLiteral("home");
    HomeGeneralModel m_generalModel;
    HomeCardModel m_cardModel;
    mutable QHash<QString, QUrl> m_cardImageCache;
    mutable QHash<QString, QUrl> m_fullImageCache;
    mutable QHash<QString, QUrl> m_kingdomIconCache;
    QVariantMap m_videoStatus;
    bool m_tvMode = false;
    bool m_bootSplashActive = false;
};
