#include "homecontroller.h"
#include "authorcontentlibrary.h"
#include "boot-splash.h"
#include "card.h"
#include "engine.h"
#include "general.h"
#include "skill.h"
#include "skin-image-provider.h"
#include "settings.h"
#include "package.h"
#include "heroskincontainer.h"
#include "skin-bank.h"
#include "ui-rng.h"
#include "effects/effects-policy.h"
#include "game-snapshot.h"
#include "record-analysis.h"
#include "recorder.h"
#include "runtime-paths.h"
#include <limits>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QLocale>
#include <QSaveFile>
#include <QLibraryInfo>
#include <QSet>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStyleHints>
#include <QTextDocumentFragment>
#include <QTimer>
#include <QRegularExpression>
#include <QImage>
#include <QImageReader>
#include <QtGlobal>
#include <algorithm>
#include <utility>

namespace {

QUrl firstExistingImage(const QStringList &stems)
{
    static const QStringList suffixes = {
        QStringLiteral(".png"), QStringLiteral(".jpg"),
        QStringLiteral(".webp"), QStringLiteral(".jpeg")
    };
    const QStringList roots = HeroSkinContainer::skinSearchRoots();
    for (const QString &root : roots) {
        const QDir rootDir(root);
        for (const QString &stem : stems) {
            for (const QString &suffix : suffixes) {
                const QString path = rootDir.absoluteFilePath(stem + suffix);
                if (QFile::exists(path))
                    return QUrl::fromLocalFile(path);
            }
        }
    }
    // Without the files, use art the room skin can draw.
    for (const QString &stem : stems) {
        for (const QString &suffix : suffixes) {
            const QUrl url = SkinImageProvider::generatedUrl(stem + suffix);
            if (!url.isEmpty())
                return url;
        }
    }
    return {};
}

QString nicknameOf(const QString &name)
{
    if (!Sanguosha)
        return {};
    QString nickname = Sanguosha->translate("#" + name);
    if (nickname.contains(QLatin1Char('_')))
        nickname = Sanguosha->translate("#" + nickname.split(QLatin1Char('_')).last());
    if (nickname.startsWith(QLatin1Char('#')))
        nickname.clear();
    return nickname;
}

QString genderKeyOf(const General *general)
{
    if (general->isMale())
        return QStringLiteral("male");
    if (general->isFemale())
        return QStringLiteral("female");
    if (general->isNeuter())
        return QStringLiteral("neuter");
    return QStringLiteral("sexless");
}

QString genderDisplayOf(const QString &key)
{
    if (key == QLatin1String("male"))
        return QCoreApplication::translate("GeneralOverview", "Male");
    if (key == QLatin1String("female"))
        return QCoreApplication::translate("GeneralOverview", "Female");
    if (key == QLatin1String("neuter"))
        return QCoreApplication::translate("GeneralOverview", "Neuter");
    if (key == QLatin1String("sexless"))
        return QCoreApplication::translate("GeneralOverview", "Sexless");
    return QCoreApplication::translate("GeneralOverview", "NoGender");
}

QString kingdomDisplayOf(const QString &kingdoms)
{
    if (!Sanguosha)
        return kingdoms;
    QStringList labels;
    const QStringList keys = kingdoms.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    for (const QString &key : keys)
        labels << Sanguosha->translate(key);
    return labels.join(QLatin1Char('/'));
}

QString aliasedGeneralName(const QString &name)
{
    if (!Sanguosha)
        return name;
    const QString alias = Sanguosha->getResourceAlias(QStringLiteral("generals"), name);
    return alias.isEmpty() ? name : alias;
}

QString artworkName(const QString &name)
{
    if (!Sanguosha)
        return name;
    const General *general = Sanguosha->getGeneral(name);
    if (general && !general->getImage().isEmpty())
        return general->getImage();
    return aliasedGeneralName(name);
}

bool globMatch(const QString &pattern, const QString &text)
{
    if (pattern.isEmpty())
        return true;
    QString rx = QRegularExpression::escape(pattern);
    rx.replace(QStringLiteral("\\?"), QStringLiteral("."));
    rx.replace(QStringLiteral("\\*"), QStringLiteral(".*"));
    return QRegularExpression(QRegularExpression::anchoredPattern(rx)).match(text).hasMatch();
}

void appendLine(QVariantList &lines, const QString &title, const QString &text,
                const QString &audio, bool enabled)
{
    QVariantMap item;
    item.insert(QStringLiteral("title"), title);
    item.insert(QStringLiteral("text"), text);
    item.insert(QStringLiteral("audio"), audio);
    item.insert(QStringLiteral("enabled"), enabled);
    lines.append(item);
}

QString overviewTr(const char *source)
{
    return QCoreApplication::translate("GeneralOverview", source);
}

QString missingLine()
{
    return overviewTr("Translation missing.");
}

QString translateSkillTag(const char *key)
{
    if (!Sanguosha)
        return {};
    const QString rawKey = QString::fromUtf8(key);
    QString text = Sanguosha->translate(rawKey);
    if (text.isEmpty() || text == rawKey)
        return {};
    if (text.endsWith(QStringLiteral("，")) || text.endsWith(QLatin1Char(',')))
        text.chop(1);
    return text;
}

QStringList skillTagLabels(const Skill *skill)
{
    QStringList tags;
    if (!skill || !Sanguosha)
        return tags;

    auto add = [&tags](const char *key) {
        const QString label = translateSkillTag(key);
        if (!label.isEmpty() && !tags.contains(label))
            tags << label;
    };

    if (skill->isLordSkill() || skill->isAttachedLordSkill())
        add("lordskill");
    if (skill->isChangeSkill())
        add("changeskill");
    if (skill->isHideSkill())
        add("hideskill");
    if (skill->isShiMingSkill())
        add("shimingskill");
    if (skill->isLimitedSkill())
        add("limitedskill");

    switch (skill->getFrequency()) {
    case Skill::Compulsory:
        add("compulsoryskill");
        break;
    case Skill::Wake:
        add("wakeskill");
        break;
    case Skill::Club:
        if (!tags.contains(QStringLiteral("阵法技")))
            tags << QStringLiteral("阵法技");
        break;
    default:
        break;
    }
    return tags;
}

QString informationOf(const QString &generalName)
{
    if (!Sanguosha)
        return {};
    QString info = Sanguosha->translate("information:" + generalName);
    if (info.contains(QStringLiteral("information:")) && generalName.contains(QLatin1Char('_')))
        info = Sanguosha->translate("information:" + generalName.split(QLatin1Char('_')).last());
    if (info.contains(QStringLiteral("information:")))
        return {};
    return info;
}

void appendSkillLines(QVariantList &lines, const Skill *skill, const QString &generalName, int skinIndex)
{
    if (!skill || !Sanguosha)
        return;

    QStringList sources = skill->getSources();
    bool hasFiles = false;
    if (skinIndex > 0) {
        const QString actualGn = Sanguosha->getResourceAlias(QStringLiteral("heroskin"), generalName);
        const QStringList skinSources = skill->getSources(actualGn, skinIndex);
        if (!skinSources.isEmpty()) {
            sources = skinSources;
            hasFiles = true;
        }
    }

    const QString skillName = Sanguosha->translate(skill->objectName());
    if (sources.isEmpty()) {
        const QString aliasSkill = Sanguosha->getResourceAlias(QStringLiteral("audios"), skill->objectName());
        if (aliasSkill != skill->objectName()) {
            if (const Skill *aliasSk = Sanguosha->getSkill(aliasSkill))
                sources = aliasSk->getSources();
        }
    }

    if (sources.isEmpty()) {
        bool has = false;
        for (int i = 1; i < 99; ++i) {
            const QString skillLine = Sanguosha->translate(
                QStringLiteral("$%1%2").arg(skill->objectName()).arg(i));
            if (skillLine.startsWith(QLatin1Char('$')))
                break;
            appendLine(lines, skillName + QStringLiteral(" (%1)").arg(i), skillLine, {}, false);
            has = true;
        }
        if (!has) {
            QString skillLine = Sanguosha->translate("$" + skill->objectName());
            if (skillLine.startsWith(QLatin1Char('$')))
                skillLine.clear();
            appendLine(lines, skillName, skillLine, {}, false);
        }
        return;
    }

    if (hasFiles) {
        for (int i = 0; i < sources.size(); ++i) {
            QString source = sources.at(i);
            source.chop(4);
            const QString filename = QStringLiteral("%1-%2_%3").arg(source, generalName).arg(skinIndex);
            QString title = skillName;
            if (sources.size() > 1)
                title.append(QStringLiteral(" (%1)").arg(i + 1));
            QString skillLine = Sanguosha->translate("$" + filename);
            if (skillLine == "$" + filename)
                skillLine = missingLine();
            appendLine(lines, title, skillLine, sources.at(i), QFile::exists(sources.at(i)));
        }
        return;
    }

    static const QRegularExpression oggRx(QStringLiteral(".+/(\\w+\\d?)\\.(?:ogg|wav)$"));
    for (int i = 0; i < sources.size(); ++i) {
        const QRegularExpressionMatch match = oggRx.match(sources.at(i));
        if (!match.hasMatch())
            continue;
        QString title = skillName;
        if (sources.size() > 1)
            title.append(QStringLiteral(" (%1)").arg(i + 1));
        const QString filename = match.captured(1);
        QString skillLine = Sanguosha->translate("$" + filename);
        if (skillLine == "$" + filename)
            skillLine = missingLine();
        appendLine(lines, title, skillLine, sources.at(i), QFile::exists(sources.at(i)));
    }
}

void appendCardAudioLines(QVariantList &lines, const QString &generalName, int skinIndex)
{
    if (!Sanguosha)
        return;

    QString actualGn = Sanguosha->getResourceAlias(QStringLiteral("heroskin"), generalName);
    QString cardAudioGn = Sanguosha->getResourceAlias(QStringLiteral("card_audio"), generalName);
    if (cardAudioGn == generalName)
        cardAudioGn = actualGn;

    QStringList foundCardAudios;
    auto collect = [&foundCardAudios](const QString &dirPath) {
        if (!QFile::exists(dirPath))
            return;
        const QDir dir(dirPath);
        const QStringList files = dir.entryList(
            QStringList() << QStringLiteral("*.ogg") << QStringLiteral("*.wav"),
            QDir::Files | QDir::Readable, QDir::Name);
        for (QString file : files) {
            file.chop(4);
            if (!foundCardAudios.contains(file))
                foundCardAudios << file;
        }
    };

    if (skinIndex > 0)
        collect(QStringLiteral("hero-skin/%1/%2/card").arg(cardAudioGn).arg(skinIndex));
    collect(QStringLiteral("audio/card/%1").arg(cardAudioGn));

    for (const QString &cardName : foundCardAudios) {
        QString audioPath;
        if (skinIndex > 0) {
            const QString heroDir = QStringLiteral("hero-skin/%1/%2/card").arg(cardAudioGn).arg(skinIndex);
            if (QFile::exists(heroDir + "/" + cardName + ".ogg"))
                audioPath = heroDir + "/" + cardName + ".ogg";
            else if (QFile::exists(heroDir + "/" + cardName + ".wav"))
                audioPath = heroDir + "/" + cardName + ".wav";
        }
        if (audioPath.isEmpty()) {
            const QString nativeDir = QStringLiteral("audio/card/%1").arg(cardAudioGn);
            if (QFile::exists(nativeDir + "/" + cardName + ".ogg"))
                audioPath = nativeDir + "/" + cardName + ".ogg";
            else if (QFile::exists(nativeDir + "/" + cardName + ".wav"))
                audioPath = nativeDir + "/" + cardName + ".wav";
        }

        QString lineKey;
        QString cardLine;
        if (skinIndex > 0) {
            lineKey = QStringLiteral("$%1-%2_%3").arg(cardName, actualGn).arg(skinIndex);
            cardLine = Sanguosha->translate(lineKey);
        }
        if (cardLine.isEmpty() || cardLine == lineKey) {
            lineKey = QStringLiteral("$%1-%2").arg(cardName, actualGn);
            cardLine = Sanguosha->translate(lineKey);
        }
        if (cardLine.isEmpty() || cardLine == lineKey) {
            lineKey = QStringLiteral("$%1").arg(cardName);
            cardLine = Sanguosha->translate(lineKey);
        }
        if (cardLine.isEmpty() || cardLine == lineKey)
            cardLine = missingLine();

        appendLine(lines, Sanguosha->translate(cardName), cardLine, audioPath, !audioPath.isEmpty());
    }
}

} // namespace

HomeGeneralModel::HomeGeneralModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int HomeGeneralModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return m_shown.size();
}

int HomeGeneralModel::count() const
{
    return m_shown.size();
}

bool HomeGeneralModel::isLoaded() const
{
    return m_loaded;
}

QHash<int, QByteArray> HomeGeneralModel::roleNames() const
{
    return {
        { NameRole, "name" },
        { DisplayNameRole, "displayName" },
        { CompanionsRole, "companions" },
        { CompanionLabelRole, "companionLabel" },
        { NicknameRole, "nickname" },
        { KingdomRole, "kingdom" },
        { KingdomsRole, "kingdoms" },
        { GenderRole, "gender" },
        { GenderDisplayRole, "genderDisplay" },
        { KingdomDisplayRole, "kingdomDisplay" },
        { MaxHpRole, "maxHp" },
        { StartHpRole, "startHp" },
        { PackageRole, "package" },
        { PackageNameRole, "packageName" },
        { HiddenRole, "hidden" },
        { LordRole, "lord" }
    };
}

QVariant HomeGeneralModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_shown.size())
        return {};
    const Row &row = m_all.at(m_shown.at(index.row()));
    switch (role) {
    case NameRole: return row.name;
    case DisplayNameRole: return row.displayName;
    case CompanionsRole: return row.companions;
    case CompanionLabelRole: return row.companionLabel;
    case NicknameRole: return row.nickname;
    case KingdomRole: return row.kingdom;
    case KingdomsRole: return row.kingdoms;
    case GenderRole: return row.gender;
    case GenderDisplayRole: return row.genderDisplay;
    case KingdomDisplayRole: return row.kingdomDisplay;
    case MaxHpRole: return row.maxHp;
    case StartHpRole: return row.startHp;
    case PackageRole: return row.package;
    case PackageNameRole: return row.packageName;
    case HiddenRole: return row.hidden;
    case LordRole: return row.lord;
    default: return {};
    }
}

void HomeGeneralModel::ensureLoaded()
{
    if (m_loaded || !Sanguosha)
        return;

    const QList<const General *> list = Sanguosha->getAllGenerals();
    const QString companionLabel = Sanguosha->translate(QStringLiteral("CompanionEffect"));
    // General::getCompanions() rescans every general per call; index the
    // reverse declarations once. Each source contributes once per target.
    QHash<QString, QStringList> reverseCompanions;
    for (const General *source : list) {
        if (!source) continue;
        QSet<QString> seenTargets;
        for (const QString &target : source->getCompanionNames()) {
            if (seenTargets.contains(target)) continue;
            seenTargets.insert(target);
            reverseCompanions[target] << Sanguosha->translate(source->objectName());
        }
    }
    m_all.clear();
    m_all.reserve(list.size());
    for (const General *general : list) {
        if (!general || general->isTotallyHidden())
            continue;
        Row row;
        row.name = general->objectName();
        row.displayName = Sanguosha->translate(row.name);
        QStringList companions;
        for (const QString &target : general->getCompanionNames())
            companions << Sanguosha->translate(target);
        companions << reverseCompanions.value(row.name);
        row.companions = companions.join(QLatin1Char(' '));
        row.companionLabel = companionLabel;
        row.nickname = nicknameOf(row.name);
        row.kingdom = general->getKingdom();
        row.kingdoms = general->getKingdoms();
        row.gender = genderKeyOf(general);
        row.genderDisplay = genderDisplayOf(row.gender);
        row.kingdomDisplay = kingdomDisplayOf(row.kingdoms);
        row.maxHp = general->getMaxHp();
        row.startHp = qMin(general->getStartHp(), row.maxHp);
        row.package = general->getPackage();
        row.packageName = Sanguosha->translate(general->getPackage());
        row.hidden = Sanguosha->isGeneralHidden(row.name) || general->isHidden();
        row.lord = general->isLord();
        m_all.append(row);
    }
    m_loaded = true;
}

void HomeGeneralModel::applyFilter(const QVariantMap &filters)
{
    const bool wasLoaded = m_loaded;
    ensureLoaded();

    const QString kingdom = filters.value(QStringLiteral("kingdom")).toString();
    const QString search = filters.value(QStringLiteral("search")).toString().trimmed().toLower();
    const QString nickname = filters.value(QStringLiteral("nickname")).toString().trimmed();
    const QString sameName = filters.value(QStringLiteral("sameName")).toString();
    const bool includeHidden = filters.value(QStringLiteral("includeHidden"), true).toBool();
    const int hpMin = filters.value(QStringLiteral("hpMin"), 0).toInt();
    // 0 is 「不限」 on either side. As in the legacy search dialog, a set upper bound below
    // the lower one means "exactly the lower bound".
    const int hpMaxValue = filters.value(QStringLiteral("hpMax"), 0).toInt();
    const int hpMax = hpMaxValue > 0 ? qMax(hpMin, hpMaxValue) : std::numeric_limits<int>::max();
    const QStringList genders = [&filters]() {
        const QVariant value = filters.value(QStringLiteral("genders"));
        if (value.userType() == QMetaType::QStringList)
            return value.toStringList();
        QStringList out;
        for (const QVariant &item : value.toList())
            out << item.toString();
        return out;
    }();
    const QStringList packages = [&filters]() {
        const QVariant value = filters.value(QStringLiteral("packages"));
        if (value.userType() == QMetaType::QStringList)
            return value.toStringList();
        QStringList out;
        for (const QVariant &item : value.toList())
            out << item.toString();
        return out;
    }();
    const bool allKingdom = kingdom.isEmpty() || kingdom == QLatin1String("all");

    QVector<int> next;
    next.reserve(m_all.size());
    for (int i = 0; i < m_all.size(); ++i) {
        const Row &row = m_all.at(i);
        // Share the engine's general identity rule with the widget overview.
        if (!sameName.isEmpty() && !Sanguosha->sameNameWith(row.name, sameName))
            continue;
        if (!includeHidden && row.hidden)
            continue;
        if (!allKingdom && !row.kingdoms.split(QLatin1Char('+')).contains(kingdom))
            continue;
        if (!search.isEmpty()) {
            const QString haystack = (row.displayName + QLatin1Char(' ') + row.nickname
                                      + QLatin1Char(' ') + row.name + QLatin1Char(' ')
                                      + row.packageName).toLower();
            if (!haystack.contains(search))
                continue;
        }
        if (!globMatch(nickname, row.nickname))
            continue;
        if (!genders.isEmpty()) {
            bool ok = genders.contains(row.gender);
            if (!ok && genders.contains(QStringLiteral("nogender"))
                    && (row.gender == QLatin1String("neuter")
                        || row.gender == QLatin1String("sexless")))
                ok = true;
            if (!ok)
                continue;
        }
        if (row.maxHp < hpMin || row.maxHp > hpMax)
            continue;
        if (!packages.isEmpty() && !packages.contains(row.package))
            continue;
        next.append(i);
    }

    if (wasLoaded && next == m_shown)
        return;

    // Both lists hold ascending indices into m_all, so a merge walk yields the
    // removed and inserted runs. Emitting those instead of a reset keeps the
    // delegates of surviving rows alive, so their art does not reload.
    struct Change {
        int row;
        int from;
        int count;
        bool insert;
    };
    QVector<Change> changes;
    if (wasLoaded) {
        int row = 0, i = 0, j = 0;
        while (i < m_shown.size() || j < next.size()) {
            if (j >= next.size() || (i < m_shown.size() && m_shown.at(i) < next.at(j))) {
                const int start = i;
                while (i < m_shown.size() && (j >= next.size() || m_shown.at(i) < next.at(j)))
                    ++i;
                changes.append({ row, 0, i - start, false });
            } else if (i >= m_shown.size() || next.at(j) < m_shown.at(i)) {
                const int start = j;
                while (j < next.size() && (i >= m_shown.size() || next.at(j) < m_shown.at(i)))
                    ++j;
                changes.append({ row, start, j - start, true });
                row += j - start;
            } else {
                ++i;
                ++j;
                ++row;
            }
        }
    }

    // Heavily fragmented changes cost more as row signals than one reset.
    constexpr int kMaxIncrementalChanges = 64;
    if (!wasLoaded || changes.size() > kMaxIncrementalChanges) {
        beginResetModel();
        m_shown = std::move(next);
        endResetModel();
    } else {
        for (const Change &change : std::as_const(changes)) {
            if (change.insert) {
                beginInsertRows(QModelIndex(), change.row, change.row + change.count - 1);
                m_shown.insert(change.row, change.count, 0);
                std::copy_n(next.constBegin() + change.from, change.count,
                            m_shown.begin() + change.row);
                endInsertRows();
            } else {
                beginRemoveRows(QModelIndex(), change.row, change.row + change.count - 1);
                m_shown.remove(change.row, change.count);
                endRemoveRows();
            }
        }
    }
    emit filterChanged();
}

bool HomeGeneralModel::containsName(const QString &name) const
{
    for (int idx : m_shown) {
        if (m_all.at(idx).name == name)
            return true;
    }
    return false;
}

QString HomeGeneralModel::nameAt(int row) const
{
    if (row < 0 || row >= m_shown.size())
        return {};
    return m_all.at(m_shown.at(row)).name;
}

int HomeGeneralModel::indexOfName(const QString &name) const
{
    for (int i = 0; i < m_shown.size(); ++i) {
        if (m_all.at(m_shown.at(i)).name == name)
            return i;
    }
    return -1;
}

HomeController::HomeController(QObject *parent)
    : QObject(parent)
    , m_tvMode(qsanBigPictureModeActive())
    , m_bootSplashActive(BootSplash::isCovering())
{
    // Write a definite state before any QML verdict arrives, so the ambiguous
    // "nobody reported anything" blank can never appear.
    if (!videoBackgroundEnabled())
        reportVideoStatus(QStringLiteral("disabled"), QString());
    else if (!hasVideoSupport())
        reportVideoStatus(QStringLiteral("backend_unavailable"), QString());
    else
        reportVideoStatus(QStringLiteral("not_requested"), QString());
}

QString HomeController::version() const
{
    return Sanguosha
        ? Sanguosha->getVersionNumber()
        : QString();
}

bool HomeController::updateAvailable() const
{
    return m_updateAvailable;
}

QUrl HomeController::backgroundImage() const
{
    const QString &path = Config.BackgroundImage;
    if (path.isEmpty())
        return QUrl();

    if (QDir::isAbsolutePath(path))
        return QUrl::fromLocalFile(path);

    return QUrl::fromLocalFile(
        QDir::current().absoluteFilePath(path));
}

QString HomeController::homeCharacter() const
{
    return Config.value(QStringLiteral("Home/Character")).toString();
}

QUrl HomeController::characterImage() const
{
    const QString chosen = homeCharacter();
    if (!chosen.isEmpty()) {
        const QUrl full = generalFullImage(chosen);
        if (!full.isEmpty())
            return full;
    }

    const QString absPath = QDir::current().absoluteFilePath(
        QStringLiteral("image/home/character.png"));

    if (!QFile::exists(absPath))
        return QUrl();

    QUrl url = QUrl::fromLocalFile(absPath);
    url.setQuery(QStringLiteral("v=%1").arg(m_characterVersion));
    return url;
}

bool HomeController::setHomeCharacter(const QString &generalName)
{
    if (generalName.isEmpty() || !Sanguosha || !Sanguosha->getGeneral(generalName))
        return false;
    if (generalFullImage(generalName).isEmpty())
        return false;
    if (homeCharacter() == generalName)
        return true;

    Config.setValue(QStringLiteral("Home/Character"), generalName);
    emit characterImageChanged();
    return true;
}

void HomeController::clearHomeCharacter()
{
    if (homeCharacter().isEmpty())
        return;
    Config.remove(QStringLiteral("Home/Character"));
    emit characterImageChanged();
}

QUrl HomeController::logoImage() const
{
    const QString absPath = QDir::current().absoluteFilePath(
        QStringLiteral("image/logo/logo.png"));
    if (!QFile::exists(absPath))
        return QUrl();
    return QUrl::fromLocalFile(absPath);
}

QString HomeController::playerName() const
{
    return Config.UserName;
}

QUrl HomeController::playerAvatar() const
{
    if (Config.UserAvatar.isEmpty())
        return {};
    return generalFullImage(Config.UserAvatar);
}

QString HomeController::currentGameModeName() const
{
    if (!Sanguosha || !Config.GameMode.isValid())
        return {};
    return Sanguosha->getModeName(Config.GameMode.mode_id);
}

void HomeController::refreshPlayerInfo()
{
    emit playerInfoChanged();
    emit gameModeChanged();
}

bool HomeController::hasVideoSupport() const
{
#ifdef HAS_QT_MULTIMEDIA
    static const bool backendAvailable = []() {
        // The old code matched only *.dll, so Linux always answered false and the
        // video background could never run there. Now plugin names are matched by glob
        // instead of assuming an extension; QLibraryInfo's plugin path is searched too, since libraryPaths() may not include it after a relocated Qt prefix.
        QStringList roots = QCoreApplication::libraryPaths();
        roots << QLibraryInfo::path(QLibraryInfo::PluginsPath);
        roots.removeDuplicates();
        for (const QString &base : std::as_const(roots)) {
            QDir dir(QStringLiteral("%1/multimedia").arg(base));
            if (!dir.exists())
                continue;
            if (!dir.entryList(QStringList() << QStringLiteral("*mediaplugin*"),
                    QDir::Files).isEmpty())
                return true;
        }
        return false;
    }();
    return backendAvailable;
#else
    return false;
#endif
}

bool HomeController::videoBackgroundEnabled() const
{
    // videoEnabled() already folds in Config.EnableBackgroundVideo: the profile can
    // only narrow further and never re-enables a video background the user turned
    // off. REDUCED / NONE always use the static background and never instantiate a QML Video component.
    return G_EFFECTS.videoEnabled();
}

QVariantMap HomeController::videoStatus() const
{
    return m_videoStatus;
}

bool HomeController::localFileExists(const QUrl &url) const
{
    if (url.isEmpty())
        return false;
    if (url.isLocalFile())
        return QFile::exists(url.toLocalFile());
    if (url.scheme().isEmpty())
        return QFile::exists(url.toString());
    // qrc: / http: and the like are not judged here; left to the media backend.
    return true;
}

void HomeController::reportVideoStatus(const QString &reason, const QString &error)
{
    const bool loaded = reason == QLatin1String("ok");
    m_videoStatus.insert(QStringLiteral("schema_version"), 1);
    m_videoStatus.insert(QStringLiteral("available"), hasVideoSupport());
    m_videoStatus.insert(QStringLiteral("enabled"), videoBackgroundEnabled());
    m_videoStatus.insert(QStringLiteral("loaded"), loaded);
    // Every outcome other than actual playback means the static background took over.
    m_videoStatus.insert(QStringLiteral("fallback"), !loaded);
    m_videoStatus.insert(QStringLiteral("reason"), reason);
    m_videoStatus.insert(QStringLiteral("error"), error);
    m_videoStatus.insert(QStringLiteral("fallback_confirmed"), false);
    emit videoStatusChanged();
}

void HomeController::confirmVideoFallback()
{
    m_videoStatus.insert(QStringLiteral("fallback"), true);
    m_videoStatus.insert(QStringLiteral("fallback_confirmed"), true);
    emit videoStatusChanged();
}

void HomeController::quickJoin()
{
    emit quickJoinRequested();
}

void HomeController::joinGame()
{
    emit joinGameRequested();
}

void HomeController::startServer()
{
    setCurrentPage(QStringLiteral("server"));
}

bool HomeController::contentManagerAvailable() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return false;
#endif
}

void HomeController::openContentManager()
{
    if (contentManagerAvailable()) emit contentManagerRequested();
}

bool HomeController::authorContentAvailable() const
{
    return AuthorContentLibrary::isSupported();
}

void HomeController::openAuthorContent()
{
    if (authorContentAvailable())
        setCurrentPage(QStringLiteral("author"));
}

bool HomeController::scenarioWorksAvailable() const
{
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    return true;
#else
    return false;
#endif
}

void HomeController::openScenarioWorks()
{
    if (scenarioWorksAvailable()) emit scenarioWorksRequested();
}

void HomeController::openScenarioWorksPage()
{
    setCurrentPage(QStringLiteral("works"));
}

bool HomeController::roguelikeAvailable() const
{
    return scenarioWorksAvailable();
}

void HomeController::openRoguelike()
{
    if (roguelikeAvailable()) emit roguelikeRequested();
}

void HomeController::openRoguelikePage()
{
    setCurrentPage(QStringLiteral("roguelike"));
}

void HomeController::openCareer()
{
    if (scenarioWorksAvailable()) emit careerRequested();
}

void HomeController::openCharacterGrowth()
{
    if (scenarioWorksAvailable()) emit characterGrowthRequested();
}

void HomeController::openCareerPage()
{
    setCurrentPage(QStringLiteral("career"));
}

void HomeController::switchQmlScene(const QUrl &source)
{
    // QML onClicked remains on the stack here. Let MainWindow replace the
    // source after the handler returns, independent of the selected host.
    QTimer::singleShot(0, this, [this, source]() {
        emit qmlSceneRequested(source);
    });
}

QUrl HomeController::portraitBackgroundImage() const
{
    const QString path = Config.value(QStringLiteral("UI/PortraitBackgroundImage"),
        QStringLiteral("image/system/portrait/portrait-background.svg")).toString();
    if (!QFileInfo(path).isFile()) return QUrl();
    if (path.startsWith(QLatin1String(":"))) return QUrl(QStringLiteral("qrc") + path);
    return QUrl::fromLocalFile(QDir::current().absoluteFilePath(path));
}

QString HomeController::currentPage() const
{
    return m_currentPage;
}

void HomeController::setCurrentPage(const QString &page)
{
    if (m_currentPage == page)
        return;
    m_currentPage = page;
    emit currentPageChanged();
}

void HomeController::openHome()
{
    setCurrentPage(QStringLiteral("home"));
}

void HomeController::openGenerals()
{
    // Switch pages first so HomeScene can draw its skeleton before the catalog loads next frame.
    setCurrentPage(QStringLiteral("generals"));
}

HomeGeneralModel *HomeController::generalModel()
{
    return &m_generalModel;
}

HomeCardModel *HomeController::cardModel()
{
    return &m_cardModel;
}

void HomeController::applyGeneralFilter(const QVariantMap &filters)
{
    m_generalModel.applyFilter(filters);
}

void HomeController::warmGeneralCatalog()
{
    if (m_generalModel.isLoaded())
        return;

    QVariantMap filters;
    filters.insert(QStringLiteral("kingdom"), QStringLiteral("all"));
    filters.insert(QStringLiteral("includeHidden"), true);
    m_generalModel.applyFilter(filters);
}

QUrl HomeController::prefetchArtUrl(int index) const
{
    return generalFullImage(m_generalModel.nameAt(index));
}

void HomeController::openCards()
{
    setCurrentPage(QStringLiteral("cards"));
}

void HomeController::openReplays()
{
    setCurrentPage(QStringLiteral("replays"));
}

namespace {

// The replays page only touches regular files directly inside the record directory.
bool isRecordFile(const QString &path)
{
    const QFileInfo info(path);
    return info.isFile() && !info.isSymLink()
        && QDir::cleanPath(info.absolutePath())
            == QDir::cleanPath(QDir(QSanRuntimePaths::recordDir()).absolutePath());
}

bool isTextReplay(const QFileInfo &info)
{
    return info.suffix().compare(QStringLiteral("txt"), Qt::CaseInsensitive) == 0;
}

// Prefer the system trash so a mistaken delete stays recoverable.
bool discardPath(const QString &path)
{
    if (QFile::moveToTrash(path))
        return true;
    return QFileInfo(path).isDir() ? QDir(path).removeRecursively() : QFile::remove(path);
}

} // namespace

QString HomeController::recordFolder() const
{
    return QDir::toNativeSeparators(QSanRuntimePaths::recordDir());
}

QVariantList HomeController::replayFiles() const
{
    QVariantList result;
    const QDir dir(QSanRuntimePaths::recordDir());
    const QFileInfoList files = dir.entryInfoList(
        {QStringLiteral("*.txt"), QStringLiteral("*.png")}, QDir::Files, QDir::Time);
    for (const QFileInfo &info : files) {
        const bool text = isTextReplay(info);
        QVariantMap item;
        item.insert(QStringLiteral("path"), info.absoluteFilePath());
        item.insert(QStringLiteral("name"), info.completeBaseName());
        item.insert(QStringLiteral("format"), text ? QStringLiteral("TXT") : QStringLiteral("PNG"));
        item.insert(QStringLiteral("size"), QLocale::system().formattedDataSize(info.size()));
        item.insert(QStringLiteral("modified"),
                    info.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
        // Takeover accepts only a text replay paired with a finalized snapshot manifest.
        item.insert(QStringLiteral("takeover"), text && QFileInfo::exists(
            GameSnapshot::getSnapshotDir(info.absoluteFilePath()) + QStringLiteral("/manifest.json")));
        result.append(item);
    }
    return result;
}

QVariantMap HomeController::replayDetails(const QString &path) const
{
    QVariantMap result;
    if (!Sanguosha || !isRecordFile(path))
        return result;

    const RecAnalysis analysis(path);
    const QMap<QString, PlayerRecordStruct *> records = analysis.getRecordMap();
    if (records.isEmpty())
        return result;

    const QStringList winners = analysis.getRecordWinners();
    QVariantList players;
    for (auto it = records.cbegin(); it != records.cend(); ++it) {
        const PlayerRecordStruct *rec = it.value();
        QString screenName = Sanguosha->translate(rec->m_screenName);
        // The "robot" label is translated to empty on purpose (AI names already read as AI);
        // do not leave a bare "()" behind.
        const QString robotLabel = Sanguosha->translate(QStringLiteral("robot"));
        if (rec->m_statue == QLatin1String("robot") && !robotLabel.isEmpty() && robotLabel != QLatin1String("robot"))
            screenName += QStringLiteral("(%1)").arg(robotLabel);
        QString generals = Sanguosha->translate(rec->m_generalName);
        if (!rec->m_general2Name.isEmpty())
            generals += QStringLiteral("/") + Sanguosha->translate(rec->m_general2Name);

        QVariantMap player;
        player.insert(QStringLiteral("screenName"), screenName);
        player.insert(QStringLiteral("generals"), generals);
        player.insert(QStringLiteral("role"), Sanguosha->translate(rec->m_role));
        player.insert(QStringLiteral("alive"), rec->m_isAlive);
        player.insert(QStringLiteral("winner"), winners.contains(rec->m_role) || winners.contains(it.key()));
        player.insert(QStringLiteral("turns"), rec->m_turnCount);
        player.insert(QStringLiteral("recover"), rec->m_recover);
        player.insert(QStringLiteral("damage"), rec->m_damage);
        player.insert(QStringLiteral("damaged"), rec->m_damaged);
        player.insert(QStringLiteral("kill"), rec->m_kill);
        player.insert(QStringLiteral("designation"), rec->m_designation.join(QStringLiteral(", ")));
        players.append(player);
    }

    result.insert(QStringLiteral("valid"), true);
    result.insert(QStringLiteral("mode"), Sanguosha->getModeName(analysis.getRecordGameMode()));
    result.insert(QStringLiteral("options"), analysis.getRecordServerOptions().join(QStringLiteral(", ")));
    result.insert(QStringLiteral("packages"), analysis.getRecordPackages().join(QStringLiteral(", ")));
    // The analysis joins rich-text chat lines with HTML breaks; the page shows plain text,
    // so drop the markup and decode entities per line.
    QStringList chatLines;
    const QStringList rawChatLines = analysis.getRecordChat().split(QStringLiteral("<br/>"), Qt::SkipEmptyParts);
    for (const QString &line : rawChatLines) {
        const QString plain = QTextDocumentFragment::fromHtml(line).toPlainText()
                                  .replace(QChar::Nbsp, QLatin1Char(' ')).trimmed();
        if (!plain.isEmpty())
            chatLines << plain;
    }
    result.insert(QStringLiteral("chat"), chatLines.join(QLatin1Char('\n')));
    result.insert(QStringLiteral("players"), players);
    return result;
}

void HomeController::playReplay(const QString &path)
{
    if (isRecordFile(path))
        emit replayFileRequested(path);
}

void HomeController::browseReplay()
{
    emit replaysRequested();
}

void HomeController::openRecordFolder() const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(QSanRuntimePaths::recordDir()));
}

QString HomeController::convertReplay(const QString &path) const
{
    if (!isRecordFile(path))
        return QString();

    const QFileInfo info(path);
    const bool toImage = isTextReplay(info);
    const QString target = info.absoluteDir().absoluteFilePath(
        info.completeBaseName() + (toImage ? QStringLiteral(".png") : QStringLiteral(".txt")));
    if (QFileInfo::exists(target))
        return QString();

    if (toImage) {
        QFile source(path);
        if (!source.open(QIODevice::ReadOnly) || !Recorder::TXT2PNG(source.readAll()).save(target))
            return QString();
        return target;
    }

    const QByteArray data = Recorder::PNG2TXT(path);
    QSaveFile output(target);
    if (data.isEmpty() || !output.open(QIODevice::WriteOnly)
        || output.write(data) != data.size() || !output.commit())
        return QString();
    return target;
}

QString HomeController::renameReplay(const QString &path, const QString &name) const
{
    static const QRegularExpression invalidName(QStringLiteral("[\\\\/:*?\"<>|]"));
    const QString baseName = name.trimmed();
    if (!isRecordFile(path) || baseName.isEmpty() || baseName.startsWith(QLatin1Char('.'))
        || baseName.contains(invalidName))
        return QString();

    const QFileInfo info(path);
    const QString target = info.absoluteDir().absoluteFilePath(baseName + QStringLiteral(".") + info.suffix());
    if (QFileInfo::exists(target) || !QFile::rename(path, target))
        return QString();

    // A text replay keeps its takeover snapshots, which are paired by content hash, not by name.
    if (isTextReplay(info)) {
        const QString snapshots = GameSnapshot::getSnapshotDir(path);
        const QString targetSnapshots = GameSnapshot::getSnapshotDir(target);
        if (QFileInfo(snapshots).isDir()
            && (QFileInfo::exists(targetSnapshots) || !QDir().rename(snapshots, targetSnapshots))) {
            QFile::rename(target, path);
            return QString();
        }
    }
    return target;
}

bool HomeController::deleteReplay(const QString &path) const
{
    if (!isRecordFile(path))
        return false;

    const QFileInfo info(path);
    const QString snapshots = GameSnapshot::getSnapshotDir(path);
    if (!discardPath(path))
        return false;
    // Only a text replay can use the snapshots; an image copy leaves them in place.
    if (isTextReplay(info) && QFileInfo(snapshots).isDir())
        discardPath(snapshots);
    return true;
}

void HomeController::openSettings()
{
    setCurrentPage(QStringLiteral("settings"));
}

void HomeController::openAbout()
{
    emit aboutRequested();
}

void HomeController::checkUpdates()
{
    emit updateCheckRequested();
}

QString HomeController::translate(const QString &key) const
{
    return Sanguosha ? Sanguosha->translate(key) : key;
}

QString HomeController::qtTranslate(const QString &context, const QString &source) const
{
    const QByteArray contextUtf8 = context.toUtf8();
    const QByteArray sourceUtf8 = source.toUtf8();
    return QCoreApplication::translate(contextUtf8.constData(), sourceUtf8.constData());
}

QString HomeController::kingdomColor(const QString &kingdom) const
{
    return Sanguosha ? Sanguosha->getKingdomColor(kingdom) : QString();
}

QVariantList HomeController::kingdoms() const
{
    QVariantList result;
    if (!Sanguosha)
        return result;

    const QStringList list = Sanguosha->getKingdoms();
    for (const QString &kingdom : list) {
        QVariantMap item;
        item.insert(QStringLiteral("key"), kingdom);
        item.insert(QStringLiteral("label"), Sanguosha->translate(kingdom));
        item.insert(QStringLiteral("color"), Sanguosha->getKingdomColor(kingdom));
        item.insert(QStringLiteral("icon"), kingdomIcon(kingdom));
        result.append(item);
    }
    return result;
}

QUrl HomeController::kingdomIcon(const QString &kingdom) const
{
    if (kingdom.isEmpty())
        return {};
    // Every catalog tile asks for its kingdom icons; avoid repeating the disk probes.
    auto it = m_kingdomIconCache.constFind(kingdom);
    if (it != m_kingdomIconCache.constEnd())
        return it.value();
    const QUrl url = firstExistingImage({
        QStringLiteral("image/kingdom/icon/%1").arg(kingdom)
    });
    m_kingdomIconCache.insert(kingdom, url);
    return url;
}

static QUrl taggedArtUrl(const QUrl &url, const QString &cacheKey, int revision)
{
    if (url.isEmpty())
        return url;
    QUrl tagged = url;
    tagged.setQuery(QStringLiteral("k=%1&r=%2").arg(cacheKey).arg(revision));
    return tagged;
}

static QUrl skinFullUrl(const QString &generalName, int skinIndex)
{
    QUrl url;
    if (skinIndex > 0 && Sanguosha) {
        const QString skinGn = Sanguosha->getResourceAlias(QStringLiteral("heroskin"), generalName);
        url = firstExistingImage({
            QStringLiteral("hero-skin/%1/%2/full").arg(skinGn).arg(skinIndex),
            QStringLiteral("hero-skin/%1/%2/card").arg(skinGn).arg(skinIndex),
            QStringLiteral("hero-skin/%1/%2/full").arg(generalName).arg(skinIndex),
            QStringLiteral("hero-skin/%1/%2/card").arg(generalName).arg(skinIndex),
            QStringLiteral("image/heroskin/fullskin/generals/full/%1_%2").arg(skinGn).arg(skinIndex),
            QStringLiteral("image/heroskin/fullskin/generals/full/%1_%2").arg(generalName).arg(skinIndex)
        });
    }
    if (url.isEmpty()) {
        const QString actual = artworkName(generalName);
        url = firstExistingImage({
            QStringLiteral("image/fullskin/generals/full/%1").arg(actual),
            QStringLiteral("image/fullskin/generals/full/%1").arg(generalName)
        });
    }
    return url;
}

QUrl HomeController::generalCardImage(const QString &generalName) const
{
    if (generalName.isEmpty())
        return {};
    const int skinIndex = Config.value("HeroSkin/" + generalName, 0).toInt();
    const QString cacheKey = QStringLiteral("%1#%2").arg(generalName).arg(skinIndex);
    if (m_cardImageCache.contains(cacheKey))
        return taggedArtUrl(m_cardImageCache.value(cacheKey), cacheKey, m_artRevision);

    QUrl url;
    if (skinIndex > 0 && Sanguosha) {
        const QString skinGn = Sanguosha->getResourceAlias(QStringLiteral("heroskin"), generalName);
        url = firstExistingImage({
            QStringLiteral("hero-skin/%1/%2/card").arg(skinGn).arg(skinIndex),
            QStringLiteral("hero-skin/%1/%2/card").arg(generalName).arg(skinIndex),
            QStringLiteral("image/heroskin/fullskin/generals/card/%1_%2").arg(skinGn).arg(skinIndex),
            QStringLiteral("image/heroskin/fullskin/generals/card/%1_%2").arg(generalName).arg(skinIndex)
        });
    }
    if (url.isEmpty()) {
        const QString actual = artworkName(generalName);
        url = firstExistingImage({
            QStringLiteral("image/general/card/%1").arg(actual),
            QStringLiteral("image/generals/card/%1").arg(actual),
            QStringLiteral("image/card/%1").arg(actual)
        });
    }
    m_cardImageCache.insert(cacheKey, url);
    return taggedArtUrl(url, cacheKey, m_artRevision);
}

QUrl HomeController::generalFullImage(const QString &generalName) const
{
    if (generalName.isEmpty())
        return {};
    const int skinIndex = Config.value("HeroSkin/" + generalName, 0).toInt();
    const QString cacheKey = QStringLiteral("%1#%2").arg(generalName).arg(skinIndex);
    if (m_fullImageCache.contains(cacheKey))
        return taggedArtUrl(m_fullImageCache.value(cacheKey), cacheKey, m_artRevision);

    QUrl url = skinFullUrl(generalName, skinIndex);
    m_fullImageCache.insert(cacheKey, url);
    return taggedArtUrl(url, cacheKey, m_artRevision);
}

QUrl HomeController::magatamaImage(int index) const
{
    const int clamped = qBound(0, index, 5);
    const QString path = QStringLiteral("image/system/magatamas/%1.png").arg(clamped);
    const QUrl generated = SkinImageProvider::generatedUrl(path);
    if (!generated.isEmpty())
        return generated;
    return QUrl::fromLocalFile(QDir::current().absoluteFilePath(path));
}

QUrl HomeController::hujiaImage() const
{
    return firstExistingImage({
        QStringLiteral("image/mark/@HuJia"),
        QStringLiteral("image/mark/@default")
    });
}

QUrl HomeController::lordIcon() const
{
    const QString path = QStringLiteral("image/system/roles/lord.png");
    const QUrl generated = SkinImageProvider::generatedUrl(path);
    if (!generated.isEmpty())
        return generated;
    return QUrl::fromLocalFile(QDir::current().absoluteFilePath(path));
}

QUrl HomeController::navButtonImage(const QString &name) const
{
    if (name.isEmpty())
        return {};
    return firstExistingImage({
        QStringLiteral("qml/home/nav/%1").arg(name)
    });
}

QUrl HomeController::homeArtImage(const QString &name) const
{
    if (name.isEmpty())
        return {};
    return firstExistingImage({
        QStringLiteral("qml/home/art/%1").arg(name)
    });
}

qreal HomeController::generalOverlayLuma(const QString &generalName) const
{
    const QUrl url = generalFullImage(generalName);
    if (!url.isLocalFile())
        return 0.5;

    QImageReader reader(url.toLocalFile());
    const QSize sz = reader.size();
    if (!sz.isValid() || sz.width() <= 0 || sz.height() <= 0)
        return 0.5;

    const int scaledW = 48;
    const int scaledH = qMax(8, scaledW * sz.height() / sz.width());
    reader.setScaledSize(QSize(scaledW, scaledH));
    const QImage img = reader.read();
    if (img.isNull() || img.width() <= 0 || img.height() <= 0)
        return 0.5;

    const int y0 = img.height() * 55 / 100;
    qint64 sum = 0;
    int n = 0;
    for (int y = y0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            if (qAlpha(px) < 40)
                continue;
            sum += qRed(px) * 299 + qGreen(px) * 587 + qBlue(px) * 114;
            ++n;
        }
    }
    if (n <= 0)
        return 0.5;
    return (sum / 1000.0 / n) / 255.0;
}

void HomeController::playAudio(const QString &path) const
{
    if (Sanguosha && !path.isEmpty())
        Sanguosha->playAudioEffect(path, false);
}

void HomeController::playCardAudio(int cardId, const QString &variant) const
{
    if (!Sanguosha)
        return;
    const int representativeId = m_cardModel.cardDetails(cardId)
                                     .value(QStringLiteral("cardId"), -1).toInt();
    const Card *card = Sanguosha->getEngineCard(representativeId);
    if (!card || card->getId() != representativeId)
        return;
    if (variant == QLatin1String("male") || variant == QLatin1String("female")) {
        Sanguosha->playAudioEffect(
            G_ROOM_SKIN.getPlayerAudioEffectPath(card->objectName(), variant == QLatin1String("male")), false);
        return;
    }
    if (variant != QLatin1String("effect") || card->getTypeId() != Card::TypeEquip)
        return;
    QString objectName = card->objectName();
    if (objectName == QLatin1String("vscrossbow"))
        objectName = QStringLiteral("crossbow");
    QString fileName = G_ROOM_SKIN.getPlayerAudioEffectPath(objectName, QStringLiteral("equip"), -1);
    if (!QFile::exists(fileName))
        fileName = G_ROOM_SKIN.getPlayerAudioEffectPath(
            card->getCommonEffectName(), QStringLiteral("common"), -1);
    Sanguosha->playAudioEffect(fileName, false);
}

QVariantList HomeController::generalPackages() const
{
    QVariantList result;
    if (!Sanguosha)
        return result;

    // Group packages the same way as the server dialog's package tab.
    QSet<QString> added;
    auto append = [&](const Package *package, const QString &group) {
        if (!package || package->getType() != Package::GeneralPack
                || package->inherits("Scenario") || added.contains(package->objectName()))
            return;
        added.insert(package->objectName());
        QVariantMap item;
        item.insert(QStringLiteral("key"), package->objectName());
        item.insert(QStringLiteral("label"), Sanguosha->translate(package->objectName()));
        item.insert(QStringLiteral("group"), group);
        item.insert(QStringLiteral("groupLabel"), Sanguosha->translate(group));
        result.append(item);
    };

    QHash<QString, const Package *> packagesByAdder;
    for (const Package *package : Sanguosha->getPackages()) {
        if (!package->adderName().isEmpty())
            packagesByAdder.insert(package->adderName(), package);
    }
    const QMap<QString, QStringList> packageMap = Sanguosha->getPackageMap();
    for (auto it = packageMap.cbegin(); it != packageMap.cend(); ++it) {
        for (const QString &adderName : it.value())
            append(packagesByAdder.value(adderName, nullptr), it.key());
    }

    const QStringList luaPackages = Config.value("LuaPackages").toString()
        .split(QLatin1Char('+'), Qt::SkipEmptyParts);
    for (const QString &packageName : luaPackages)
        append(Sanguosha->findChild<const Package *>(packageName), QStringLiteral("lua_package"));

    // Anything the grouping missed stays filterable under "other".
    for (const QString &extension : Sanguosha->getExtensions())
        append(Sanguosha->getPackage(extension), QStringLiteral("h_other"));
    return result;
}

QVariantList HomeController::generals() const
{
    QVariantList result;
    if (!Sanguosha)
        return result;

    const QList<const General *> list = Sanguosha->getAllGenerals();
    for (const General *general : list) {
        if (!general || general->isTotallyHidden())
            continue;

        QVariantMap item;
        const QString name = general->objectName();
        item.insert(QStringLiteral("name"), name);
        item.insert(QStringLiteral("displayName"), Sanguosha->translate(name));
        item.insert(QStringLiteral("nickname"), nicknameOf(name));
        item.insert(QStringLiteral("kingdom"), general->getKingdom());
        item.insert(QStringLiteral("kingdoms"), general->getKingdoms());
        item.insert(QStringLiteral("gender"), genderKeyOf(general));
        item.insert(QStringLiteral("maxHp"), general->getMaxHp());
        item.insert(QStringLiteral("package"), general->getPackage());
        item.insert(QStringLiteral("packageName"), Sanguosha->translate(general->getPackage()));
        item.insert(QStringLiteral("hidden"), Sanguosha->isGeneralHidden(name) || general->isHidden());
        item.insert(QStringLiteral("lord"), general->isLord());
        result.append(item);
    }
    return result;
}

QVariantMap HomeController::generalDetails(const QString &generalName) const
{
    QVariantMap result;
    if (!Sanguosha)
        return result;

    const General *general = Sanguosha->getGeneral(generalName);
    if (!general)
        return result;

    const int skinIndex = Config.value("HeroSkin/" + generalName, 0).toInt();

    result.insert(QStringLiteral("name"), generalName);
    result.insert(QStringLiteral("displayName"), Sanguosha->translate(generalName));
    result.insert(QStringLiteral("hasSkin"), HeroSkinContainer::hasSkin(generalName));
    result.insert(QStringLiteral("banned"),
                  Config.value(QStringLiteral("Banlist/Roles")).toStringList().contains(generalName));
    result.insert(QStringLiteral("isAvatar"), Config.UserAvatar == generalName);
    result.insert(QStringLiteral("isHomeCharacter"), homeCharacter() == generalName);
    result.insert(QStringLiteral("skinIndex"), skinIndex);
    result.insert(QStringLiteral("nickname"), nicknameOf(generalName));
    result.insert(QStringLiteral("lord"), general->isLord());
    result.insert(QStringLiteral("hidden"),
                  Sanguosha->isGeneralHidden(generalName) || general->isHidden());
    result.insert(QStringLiteral("kingdom"), general->getKingdom());
    result.insert(QStringLiteral("kingdoms"), general->getKingdoms());
    const int maxHp = general->getMaxHp();
    result.insert(QStringLiteral("maxHp"), maxHp);
    result.insert(QStringLiteral("startHp"), qMin(general->getStartHp(), maxHp));
    result.insert(QStringLiteral("startHujia"), general->getStartHujia());
    result.insert(QStringLiteral("package"), Sanguosha->translate(general->getPackage()));
    result.insert(QStringLiteral("companions"), general->getCompanions());
    result.insert(QStringLiteral("companionLabel"),
                  Sanguosha->translate(QStringLiteral("CompanionEffect")));

    QString mapping;
    if (!general->getImage().isEmpty() && general->getImage() != generalName)
        mapping = Sanguosha->translate(general->getImage());
    else {
        const QString alias = Sanguosha->getResourceAlias(QStringLiteral("generals"), generalName);
        if (alias != generalName)
            mapping = Sanguosha->translate(alias);
    }
    result.insert(QStringLiteral("mapping"), mapping);

    QString designer = Sanguosha->translate("designer:" + generalName);
    if (designer.contains(QStringLiteral("designer:")))
        designer = overviewTr("Official");
    result.insert(QStringLiteral("designer"), designer);

    QString cv = Sanguosha->translate("cv:" + generalName);
    if (cv.contains(QStringLiteral("cv:")))
        cv = Sanguosha->translate("cv:" + generalName.split(QLatin1Char('_')).last());
    if (cv.contains(QStringLiteral("cv:")))
        cv = overviewTr("Official");
    result.insert(QStringLiteral("cv"), cv);

    QString illustrator;
    if (skinIndex > 0) {
        illustrator = Sanguosha->translate(
            QStringLiteral("illustrator:%1_%2").arg(generalName).arg(skinIndex));
        if (illustrator.startsWith(QStringLiteral("illustrator:")))
            illustrator.clear();
    }
    if (illustrator.isEmpty()) {
        illustrator = Sanguosha->translate("illustrator:" + generalName);
        if (illustrator.startsWith(QStringLiteral("illustrator:")))
            illustrator = Sanguosha->translate(QStringLiteral("DefaultIllustrator"));
    }
    result.insert(QStringLiteral("illustrator"), illustrator);

    result.insert(QStringLiteral("information"), informationOf(generalName));
    result.insert(QStringLiteral("oracleText"), general->getOracleText());

    QList<const Skill *> skills = general->getVisibleSkillList();
    QSet<QString> nativeSkillNames;
    for (const Skill *skill : skills) {
        if (skill)
            nativeSkillNames.insert(skill->objectName());
    }
    for (const Skill *skill : skills) {
        if (!skill || skill->getWakedSkills().isEmpty())
            continue;
        const QStringList waked = skill->getWakedSkills().split(QLatin1Char(','));
        for (const QString &skn : waked) {
            const Skill *sk = Sanguosha->getSkill(skn);
            if (sk && sk->isVisible() && !skills.contains(sk))
                skills << sk;
        }
    }
    for (const QString &skn : general->getRelatedSkillNames()) {
        const Skill *skill = Sanguosha->getSkill(skn);
        if (skill && skill->isVisible() && !skills.contains(skill))
            skills << skill;
    }

    QVariantList skillItems;
    for (const Skill *skill : skills) {
        if (!skill)
            continue;
        QVariantMap item;
        item.insert(QStringLiteral("name"), skill->objectName());
        item.insert(QStringLiteral("displayName"), Sanguosha->translate(skill->objectName()));
        item.insert(QStringLiteral("description"), m_cardModel.linkCardNames(skill->getDescription()));
        item.insert(QStringLiteral("oracleText"), skill->getOracleText());
        item.insert(QStringLiteral("tags"), skillTagLabels(skill));
        item.insert(QStringLiteral("related"),
                    !nativeSkillNames.contains(skill->objectName()));
        skillItems.append(item);
    }
    result.insert(QStringLiteral("skills"), skillItems);

    QVariantList lines;
    for (const Skill *skill : skills)
        appendSkillLines(lines, skill, generalName, skinIndex);
    appendCardAudioLines(lines, generalName, skinIndex);

    QString oggPath = QStringLiteral("audio/death/%1.ogg").arg(generalName);
    QString lastWord = Sanguosha->translate("~" + generalName);
    const QString actualGn = Sanguosha->getResourceAlias(QStringLiteral("heroskin"), generalName);
    const QString aliased = Sanguosha->getResourceAlias(QStringLiteral("generals"), generalName);
    if (aliased != generalName) {
        const QString aliasOgg = QStringLiteral("audio/death/%1.ogg").arg(aliased);
        const QString aliasWord = Sanguosha->translate("~" + aliased);
        if (QFile::exists(aliasOgg) || !aliasWord.startsWith(QLatin1Char('~'))) {
            oggPath = aliasOgg;
            lastWord = aliasWord;
        }
    }
    if (skinIndex > 0) {
        const QString heroSkin = Sanguosha->translate(
            QStringLiteral("~%1-%2_%3").arg(actualGn, actualGn).arg(skinIndex));
        if (!heroSkin.startsWith(QLatin1Char('~'))) {
            oggPath = QStringLiteral("hero-skin/%1/%2/death.ogg").arg(actualGn).arg(skinIndex);
            lastWord = heroSkin;
        }
    }
    if (lastWord.startsWith(QLatin1Char('~')) && generalName.contains(QLatin1Char('_'))) {
        const QString shortName = generalName.split(QLatin1Char('_')).last();
        oggPath = QStringLiteral("audio/death/%1.ogg").arg(shortName);
        lastWord = Sanguosha->translate("~" + shortName);
    }
    if (lastWord.startsWith(QLatin1Char('~')))
        lastWord.clear();
    else if (lastWord == QLatin1String(" "))
        lastWord = missingLine();
    appendLine(lines, overviewTr("Death"), lastWord, oggPath, QFile::exists(oggPath));

    const QString winPath = QStringLiteral("audio/win/%1.ogg").arg(generalName);
    if (QFile::exists(winPath)) {
        appendLine(lines, overviewTr("Victory"),
                   Sanguosha->translate("$" + generalName), winPath, true);
    } else if (generalName.contains(QStringLiteral("caocao"))) {
        appendLine(lines, overviewTr("Victory"),
                   overviewTr("Six dragons lead my chariot, "
                              "I will ride the wind with the greatest speed."
                              "With all of the feudal lords under my command,"
                              "to rule the world with one name!"),
                   QStringLiteral("audio/win/caocao.ogg"),
                   QFile::exists(QStringLiteral("audio/win/caocao.ogg")));
    }

    if (generalName == QLatin1String("shenlvbu1")
            || generalName == QLatin1String("shenlvbu2")
            || generalName == QLatin1String("shenlvbu3")) {
        appendLine(lines, overviewTr("Stage Change"),
                   overviewTr("Trashes, the real fun is just beginning!"),
                   QStringLiteral("audio/system/stagechange.ogg"),
                   QFile::exists(QStringLiteral("audio/system/stagechange.ogg")));
    }

    result.insert(QStringLiteral("lines"), lines);
    return result;
}

QUrl HomeController::randomBackdrop() const
{
    static const QStringList imageSuffixes = {
        QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("png"), QStringLiteral("webp"),
        QStringLiteral("bmp"), QStringLiteral("gif")
    };
    QDir dir(QStringLiteral("image/system/backdrop"));
    const QStringList files = dir.entryList(QDir::Files);
    QStringList images;
    images.reserve(files.size());
    for (const QString &file : files) {
        const QString suffix = QFileInfo(file).suffix().toLower();
        if (imageSuffixes.contains(suffix))
            images << file;
    }
    if (images.isEmpty())
        return QUrl();

    const int index = UiRng::bounded(images.size());
    return QUrl::fromLocalFile(dir.absoluteFilePath(images.at(index)));
}

void HomeController::refreshCharacterImage()
{
    ++m_characterVersion;
    emit characterImageChanged();
}

qreal HomeController::uiScale() const
{
    return Config.UIScale;
}

QString HomeController::visualMode() const
{
    return Config.VisualMode;
}

bool HomeController::tvMode() const
{
    return m_tvMode;
}

void HomeController::notifyVisualSettings()
{
    // Visual previews and reverts must retain the launch's CLI/environment BP
    // resolution, just like the native TV presentation.
    const bool next = qsanBigPictureModeActive();
    if (m_tvMode != next) {
        m_tvMode = next;
        emit tvModeChanged();
    }
    emit visualSettingsChanged();
}

bool HomeController::bootSplashActive() const
{
    return m_bootSplashActive;
}

void HomeController::setBootSplashActive(bool active)
{
    if (m_bootSplashActive == active)
        return;
    m_bootSplashActive = active;
    emit bootSplashActiveChanged();
}

void HomeController::reportBootProgress(qreal done)
{
    emit bootProgress(done);
}

void HomeController::reportBootPagesReady()
{
    emit bootPagesReady();
}

bool HomeController::isDarkTheme() const
{
    const int scheme = Config.ColorScheme;
    if (scheme == 2)
        return true;
    if (scheme == 1)
        return false;
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

void HomeController::toggleTheme()
{
    const int next = isDarkTheme() ? 1 : 2;
    Config.ColorScheme = next;
    Config.setValue("ColorScheme", next);
    applyColorScheme(next);
    emit themeChanged();
}

int HomeController::artRevision() const
{
    return m_artRevision;
}

void HomeController::setHeroSkin(const QString &generalName, int skinIndex)
{
    if (generalName.isEmpty())
        return;

    Config.beginGroup("HeroSkin");
    if (skinIndex <= 0)
        Config.remove(generalName);
    else
        Config.setValue(generalName, skinIndex);
    Config.endGroup();

    if (skinIndex > 0 && Sanguosha) {
        const General *general = Sanguosha->getGeneral(generalName);
        if (general)
            general->tryLoadingSkinTranslation(skinIndex);
    }

    ++m_artRevision;
    emit artRevisionChanged();
    if (Config.UserAvatar == generalName)
        emit playerInfoChanged();
    if (homeCharacter() == generalName)
        emit characterImageChanged();
}

QVariantList HomeController::heroSkinList(const QString &generalName) const
{
    QVariantList result;
    if (generalName.isEmpty() || !HeroSkinContainer::hasSkin(generalName))
        return result;

    const int current = Config.value("HeroSkin/" + generalName, 0).toInt();
    QList<int> indices;
    indices << 0;
    for (int index : HeroSkinContainer::getAvailableSkinIndices(generalName)) {
        if (!indices.contains(index))
            indices << index;
    }

    for (int index : indices) {
        QVariantMap item;
        item.insert(QStringLiteral("index"), index);
        item.insert(QStringLiteral("current"), index == current);
        item.insert(QStringLiteral("image"),
                    taggedArtUrl(skinFullUrl(generalName, index),
                                 QStringLiteral("%1#%2").arg(generalName).arg(index),
                                 m_artRevision));
        QString label;
        if (index <= 0) {
            label = QCoreApplication::translate("GeneralOverview", "Default skin");
        } else {
            label = Sanguosha ? Sanguosha->translate(
                        QStringLiteral("illustrator:%1_%2").arg(generalName).arg(index)) : QString();
            if (label.isEmpty() || label.startsWith(QStringLiteral("illustrator:")))
                label = QString::number(index);
        }
        item.insert(QStringLiteral("label"), label);
        result.append(item);
    }
    return result;
}

void HomeController::setGeneralBanned(const QString &generalName, bool banned)
{
    if (generalName.isEmpty())
        return;

    QStringList roles = Config.value(QStringLiteral("Banlist/Roles")).toStringList();
    if (banned) {
        if (!roles.contains(generalName))
            roles << generalName;
    } else {
        roles.removeAll(generalName);
    }
    Config.setValue(QStringLiteral("Banlist/Roles"), roles);
}

void HomeController::setUserAvatar(const QString &generalName)
{
    if (generalName.isEmpty())
        return;

    Config.UserAvatar = generalName;
    Config.setValue(QStringLiteral("UserAvatar"), generalName);
    emit playerInfoChanged();
}

int HomeController::generalGridColumns() const
{
    return Config.value(QStringLiteral("Home/GeneralGridColumns"), 0).toInt();
}

void HomeController::setGeneralGridColumns(int columns)
{
    Config.setValue(QStringLiteral("Home/GeneralGridColumns"), columns);
}
