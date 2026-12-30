#include "skill.h"
#include "skill-declaration.h"
#include <QEvent>
#include "runtime-paths.h"
#include "startup-timing.h"
#include "settings.h"
#include "engine.h"
#include "room.h"
#include "room-state.h"
#include "roomthread.h"
#if !defined(QSAN_ENGINE_BUILD)
#include "clientplayer.h"
#endif
#include "server-info.h"
#include "exppattern.h"
#include "standard.h"
#include "skill-instance-utils.h"
#include "skill-owner-index.h"
#include "hegemony-mode.h"
#include <src/util/ThreadSafeHelper.h>
#include <algorithm>
#include <atomic>
#include <QDebug>
#include <QFile>
#include <QSet>

namespace {
thread_local const Skill *g_skillTriggerScope = nullptr;
std::atomic<quint64> g_definitionMutationSerial{0};
}

SkillTriggerScope::SkillTriggerScope(const Skill *skill)
    : m_previous(g_skillTriggerScope)
{
    g_skillTriggerScope = skill;
}

SkillTriggerScope::~SkillTriggerScope()
{
    g_skillTriggerScope = m_previous;
}

const Skill *SkillTriggerScope::current()
{
    return g_skillTriggerScope;
}

bool Skill::setTargetTipRules(const QString &json)
{
    return m_targetTipRules.setJson(json);
}

QString Skill::targetTip(const TargetTipQuery &query) const
{
    return m_targetTipRules.targetTip(query);
}

Skill::Skill(const QString &name, Frequency frequency)
    : frequency(frequency), attached_lord_skill(name.endsWith("&")), change_skill(false),
	hide_skill(false), shiming_skill(false), lord_skill(name.endsWith("$"))
{
    limited_skill = frequency == Limited;
    QString copy = name;
    if (lord_skill||attached_lord_skill)
        copy.chop(1);
    setObjectName(copy);
    // The first connection, so it runs before any observer added after construction.
    connect(this, &QObject::objectNameChanged, this, [] { ++g_definitionMutationSerial; },
            Qt::DirectConnection);
    if (!name.startsWith(QLatin1Char('#')))
        m_pendingMediaSourceName = copy;
}

// Runs before ~QObject clears QPointers and emits destroyed().
Skill::~Skill()
{
    ++g_definitionMutationSerial;
}

quint64 Skill::definitionMutationSerial()
{
    return g_definitionMutationSerial.load();
}

bool Skill::isLordSkill() const
{
    return lord_skill;
}

bool Skill::isAttachedLordSkill() const
{
    return attached_lord_skill;
}

bool Skill::isChangeSkill() const
{
    return change_skill;
}

bool Skill::isLimitedSkill() const
{
    return getFrequency() == Limited || limited_skill;
}

bool Skill::isHideSkill() const
{
    return hide_skill;
}

bool Skill::isShiMingSkill() const
{
    return shiming_skill;
}

bool Skill::relateToPlace(bool head) const
{
    // False for an empty value means no place-specific restriction, as in donor.
    return relate_to_place == (head ? QStringLiteral("head") : QStringLiteral("deputy"));
}

void Skill::setRelateToPlace(const QString &place)
{
    relate_to_place = place;
}

bool Skill::canPreshow() const
{
    if (inherits("TriggerSkill")) {
        const TriggerSkill *triskill = qobject_cast<const TriggerSkill *>(this);
        // Global rule timing has no general to preshow.
        return triskill && !triskill->isGlobal() && triskill->getViewAsSkill() == nullptr;
    }
    return false;
}

bool Skill::shouldBeVisible(const Player *Self) const
{
    return Self != nullptr;
}

bool Skill::isEquipSkill() const
{
    return false;
}

QString Skill::getDescription(const Player *target, int instanceId) const
{
	QString des_src;
	if(ServerInfo.DuringGame && isNormalGameMode(ServerInfo.GameMode, ServerInfo.EnableHegemony))
		des_src = Sanguosha->translate(":"+objectName()+"_p");
	if (des_src.isEmpty() || des_src.startsWith(":"))
		des_src = Sanguosha->translate(":"+objectName());

	if (target){
		// An instance override wins; an absent/empty override inherits the legacy text.
		const QString propKey = "changeTranslation" + objectName();
		QString data = target->property(propKey.toUtf8().constData()).toString();
		if (instanceId > 0) {
			const QString instanceKey = QString("%1#%2").arg(propKey).arg(instanceId);
			const QString instanceData = target->property(instanceKey.toUtf8().constData()).toString();
			if (!instanceData.isEmpty()) data = instanceData;
		}
		if(data.length()==1) des_src = Sanguosha->translate(":"+objectName()+data);
		else if(data.length()>1) des_src = data;
		QHash<QString, QString> swap = target->getSkillDescriptionSwap(objectName());
		if (instanceId > 0) {
			const auto instanceSwap = target->getSkillDescriptionSwap(objectName(), instanceId);
			for (auto it = instanceSwap.constBegin(); it != instanceSwap.constEnd(); ++it)
				swap.insert(it.key(), it.value());
		}
		// Merge before replacement so a global value cannot consume an instance token.
		QStringList keys = swap.keys();
		keys.sort();
		foreach (const QString &key, keys)
			des_src.replace(key, swap[key]);
	}
	/*else
		des_src = Sanguosha->translate(":" + objectName(), true);
	
	if (Self) {
		name = objectName();

		QString arg = "SkillDescriptionRecord_" + name, choice_record1 = "SkillDescriptionChoiceRecord1_" + name,
				choice_record2 = "SkillDescriptionChoiceRecord2_" + name;

		QString record = Self->property(arg.toStdString().c_str()).toString();
		if (!record.isEmpty()) {
			QStringList records = record.split("+");
			QString _record;
			int length = records.length();
			for (int i = 0; i < length; i++) {
				_record.append(Sanguosha->translate(records.at(i)));
				if (i == length - 1) break;
				_record.append(",");
			}
			if (!_record.isEmpty())
				des_src.replace("%arg11", _record);
		}
		
		QString choice1 = Self->property(choice_record1.toStdString().c_str()).toString();
		if (!choice1.isEmpty()) {
			QStringList choices1 = choice1.split("+");
			QString _record;
			int length = choices1.length();
			for (int i = 0; i < length; i++) {
				_record.append(Sanguosha->translate(name + "_" + choices1.at(i)));
				if (i == length - 1) break;
				_record.append(";");
			}
			if (!_record.isEmpty())
				des_src.replace("%arg21", _record);
		}
		
		QString choice2 = Self->property(choice_record2.toStdString().c_str()).toString();
		if (!choice2.isEmpty()) {
			QStringList choices2 = choice1.split("+");
			QString _record;
			int length = choices2.length();
			for (int i = 0; i < length; i++) {
				_record.append(Sanguosha->translate(name + "_" + choices2.at(i)));
				if (i == length - 1) break;
				_record.append(";");
			}
			if (!_record.isEmpty())
				des_src.replace("%arg22", _record);
		}

		int mark1 = Self->getMark("SkillDescriptionArg1_" + name), mark2 = Self->getMark("SkillDescriptionArg2_" + name),
			mark3 = Self->getMark("SkillDescriptionArg3_" + name), mark4 = Self->getMark("SkillDescriptionArg4_" + name),
			mark5 = Self->getMark("SkillDescriptionArg5_" + name), mark6 = Self->getMark("SkillDescriptionArg6_" + name);
		des_src.replace("%arg1", QString::number(mark1));
		des_src.replace("%arg2", QString::number(mark2));
		des_src.replace("%arg3", QString::number(mark3));
		des_src.replace("%arg4", QString::number(mark4));
		des_src.replace("%arg5", QString::number(mark5));
		des_src.replace("%arg6", QString::number(mark6));

		QString suit1 = "SkillDescriptionSuit1_" + name, suit2 = "SkillDescriptionSuit2_" + name,
				suit3 = "SkillDescriptionSuit3_" + name, suit4 = "SkillDescriptionSuit4_" + name;

		QString s1 = Self->property(suit1.toStdString().c_str()).toString();
		QString s2 = Self->property(suit2.toStdString().c_str()).toString();
		QString s3 = Self->property(suit3.toStdString().c_str()).toString();
		QString s4 = Self->property(suit4.toStdString().c_str()).toString();

		if (!s1.isEmpty())
			des_src.replace("%suit1", Sanguosha->translate(s1 + "_char"));
		if (!s2.isEmpty())
			des_src.replace("%suit2", Sanguosha->translate(s2 + "_char"));
		if (!s3.isEmpty())
			des_src.replace("%suit3", Sanguosha->translate(s3 + "_char"));
		if (!s4.isEmpty())
			des_src.replace("%suit4", Sanguosha->translate(s4 + "_char"));
	}*/

	if (des_src.startsWith(":")) return "<font color=\"#bab8ba\">描述缺失~</font>";
	else if (des_src.startsWith("[NoAutoRep]")) return des_src.mid(11);

	QString mark = getLimitMark();
	if (mark!="") {
		QString filename = QString("image/mark/%1.png").arg(mark);
		if (!QFile::exists(filename))
			filename = QString("image/mark/@default.png");
		des_src.prepend("<img src=\""+filename+"\">");
	}
	if (Config.value("AutoSkillTypeColorReplacement").toBool()) {
		QMap<QString, QString> colorMap = Sanguosha->getSkillTypeColorMap();
		foreach (QString skill_type, colorMap.keys()) {
			mark = Sanguosha->translate(skill_type);
			if(des_src.contains(mark))
			des_src.replace(mark, QString("<font color=%1><b>%2</b></font>").arg(colorMap[skill_type]).arg(mark));
		}
		// Bold only skill names in quotation marks. Find innermost quoted pairs in the description before looking them up;
		// the old approach scanned over ten thousand extension translations with contains() on each GUI tooltip refresh.
		static const QSet<QString> skillNames = [] {
			QSet<QString> names;
			foreach (const QString &sn, Sanguosha->getSkillNames()) {
				const QString translated = Sanguosha->translate(sn);
				if (translated != sn) names.insert(translated);
			}
			return names;
		}();
		const QChar openQuote(0x201C), closeQuote(0x201D);
		QString bolded;
		int copied = 0, previousClose = -1;
		for (int close = des_src.indexOf(closeQuote); close >= 0;
			 previousClose = close, close = des_src.indexOf(closeQuote, close + 1)) {
			const int open = des_src.lastIndexOf(openQuote, close);
			if (open <= previousClose) continue;
			const QString inner = des_src.mid(open + 1, close - open - 1);
			if (!skillNames.contains(inner)) continue;
			bolded += des_src.mid(copied, open + 1 - copied);
			bolded += QLatin1String("<b>") + inner + QLatin1String("</b>");
			copied = close;
		}
		if (copied > 0) {
			bolded += des_src.mid(copied);
			des_src = bolded;
		}
	}
	if (Config.value("AutoSuitReplacement").toBool()) {
		for (int i = 0; i < 4; i++) {
			QString suit = Card::Suit2String((Card::Suit)i);
			mark = Sanguosha->translate(suit + "_char");
			QString red_char = mark;
			if (i > 1){
				red_char = QString("<font color=red>%1</font>").arg(mark);
				des_src.replace(mark, red_char);
			}
			des_src.replace(Sanguosha->translate(suit), red_char);
		}
	}
	return des_src;
}

QString Skill::getNotice(int index) const
{
    if (index == -1) return Sanguosha->translate("~"+objectName());
    return Sanguosha->translate(QString("~%1%2").arg(objectName()).arg(index));
}

QString Skill::getOracleText(const Player *target) const
{
    Q_UNUSED(target);
    QString oracle = Sanguosha->translate("^" + objectName());
    if (oracle.startsWith("^"))
        oracle.clear();
    return oracle;
}

bool Skill::isVisible() const
{
    return !objectName().startsWith(QLatin1Char('#')) && !inherits("SPConvertSkill");
}

bool Skill::isVisibleForPlayer(const Player *player) const
{
    const QVariant mark = property("VisibilityMark");
    return isVisible() && (!mark.isValid()
        || (player && !mark.toString().isEmpty() && player->getMark(mark.toString()) > 0));
}

int Skill::getEffectIndex(const ServerPlayer *, const Card *) const
{
    return -1;
}

static QStringList loadSkillMediaSources(const QString &skillName)
{
    QSanStartupTiming startupMedia("skill.media_sources", QString(), true);
    QStringList sources;
    for (int i = 1; ; ++i) {
        const QString path = QSanRuntimePaths::assetPath(QStringLiteral("audio/skill/%1%2.ogg").arg(skillName).arg(i));
        if (!QFile::exists(path))
            break;
        sources.append(path);
    }

    if (sources.isEmpty()) {
        const QString path = QSanRuntimePaths::assetPath(QStringLiteral("audio/skill/%1.ogg").arg(skillName));
        if (QFile::exists(path))
            sources.append(path);
    }
    return sources;
}

void Skill::initMediaSource()
{
    QMutexLocker locker(&m_mediaSourceMutex);
    sources = loadSkillMediaSources(objectName());
    m_pendingMediaSourceName.reset();
}

void Skill::playAudioEffect(int index, bool superpose) const
{
    const QStringList sources = getSources();
    if (sources.length()>0) {
        if (index == -1)
            index = qsanRandomBounded(sources.length());
        else
            index--;

        // check length
        QString filename = sources.first();
		if(index >= 0){
			if(index < sources.length())
				filename = sources.at(index);
			else{
				while (index >= sources.length())
					index -= sources.length();
				filename = sources.at(index);
			}
		}
        Sanguosha->playAudioEffect(filename, superpose);
    }
}

Skill::Frequency Skill::getFrequency(const Player *) const
{
    return frequency;
}

QString Skill::getLimitMark() const
{
    return limit_mark;
}

QString Skill::getClubName() const
{
    return club_name;
}

QString Skill::getClubMark() const
{
    return "@amclub_" + club_name;
}

QString Skill::getWakedSkills() const
{
    return waked_skills;
}

QStringList Skill::getSources(const QString &general, const int skinId) const
{
    if (skinId == 0)
        return getSources();

    const QString key = QString("%1_%2")
            .arg(QString::number(skinId))
            .arg(general);

    if (skinSourceHash.contains(key))
        return skinSourceHash[key];

    for (int i = 1;; ++i) {
        QString effectFile = QString("hero-skin/%1/%2/%3%4.ogg")
                .arg(general).arg(QString::number(skinId))
                .arg(objectName()).arg(QString::number(i));
        if (QFile::exists(effectFile))
            skinSourceHash[key] << effectFile;
        else
            break;
    }

    if (skinSourceHash[key].isEmpty()) {
        QString effectFile = QString("hero-skin/%1/%2/%3.ogg")
                .arg(general).arg(QString::number(skinId)).arg(objectName());
        if (QFile::exists(effectFile))
            skinSourceHash[key] << effectFile;
    }

    return skinSourceHash[key].isEmpty() ? getSources() : skinSourceHash[key];
}

QStringList Skill::getSources() const
{
    QMutexLocker locker(&m_mediaSourceMutex);
    if (m_pendingMediaSourceName) {
        sources = loadSkillMediaSources(*m_pendingMediaSourceName);
        m_pendingMediaSourceName.reset();
    }
    return sources;
}

SkillDialogInfo Skill::getDialogInfo() const
{
    return SkillDialogInfo();
}

SkillDeclarationReason Skill::declarationReason(const Player *, const QString &, const Card *) const
{
    return SkillDeclarationReason::None;
}

SkillDeclarationReason Skill::declarationReason(const ActiveSkillRequest &request,
    const QString &value, const Card *card) const
{
    return declarationReason(request.initiator, value, card);
}

QList<SkillDeclarationCandidate> Skill::declarationCandidates(
    const Player *, CardUseStruct::CardUseReason, const QString &, const QStringList &, quint64) const
{
    return {};
}

ViewAsSkill::ViewAsSkill(const QString &name)
    : Skill(name), response_or_use(false)
{
}

bool ViewAsSkill::isAvailable(const Player *invoker,
    CardUseStruct::CardUseReason reason, const QString &pattern) const
{
    if(invoker->getMark("ViewAsSkill_"+objectName()+"Effect")>0
	// For skills like Shuangxiong(ViewAsSkill effect remains even if the player has lost the skill)
	||invoker->hasSkill(objectName())){//||invoker->hasLordSkill(objectName())
		switch (reason) {
		case CardUseStruct::CARD_USE_REASON_PLAY: return isEnabledAtPlay(invoker);
		case CardUseStruct::CARD_USE_REASON_RESPONSE:
		case CardUseStruct::CARD_USE_REASON_RESPONSE_USE:
			return isEnabledAtResponse(invoker, pattern);
				//|| invoker->property("PingjianNowUseSkill").toStringList().contains(pattern);
		default:
			break;
		}
	}
	return false;
}

bool ViewAsSkill::isEnabledAtPlay(const Player *) const
{
    return response_pattern.isEmpty();
}

bool ViewAsSkill::isEnabledAtResponse(const Player *, const QString &pattern) const
{
    if(response_pattern.isEmpty()) return false;
	return response_pattern.contains(pattern);//pattern == response_pattern;
}

bool ViewAsSkill::isEnabledAtNullification(const ServerPlayer *) const
{
    return false;//return response_pattern.contains("nullification");
}

const ViewAsSkill *ViewAsSkill::parseViewAsSkill(const Skill *skill)
{
    if (skill){
		if (skill->inherits("ViewAsSkill"))
			return qobject_cast<const ViewAsSkill *>(skill);
		if (skill->inherits("TriggerSkill"))
			return qobject_cast<const TriggerSkill *>(skill)->getViewAsSkill();
		if (const auto *distance = dynamic_cast<const DistanceSkillV2 *>(skill))
			return distance->getViewAsSkill();
	}
    return nullptr;
}

QList<int> ViewAsSkill::getExpandPileCardIds(const Player *player) const
{
    QList<int> result;
    if (!player || expand_pile.isEmpty()) return result;

    foreach (QString pileName, expand_pile.split(",")) {
        if (pileName.isEmpty()) continue;

        if (pileName.startsWith("/")) {
            pileName = pileName.mid(1);
            const QString equipClass = pileName.section("/", 0, 0);
            if (equipClass.isEmpty()) continue;
            const QByteArray className = equipClass.toLatin1();
            foreach (const Player *sibling, player->getAliveSiblings()) {
                foreach (const Card *card, sibling->getEquips()) {
                    if (card->isKindOf(className.constData()))
                        result << card->getEffectiveId();
                }
            }
        } else if (pileName.startsWith("%")) {
            pileName = pileName.mid(1);
            if (pileName.isEmpty()) continue;
            foreach (const Player *sibling, player->getAliveSiblings())
                result << sibling->getPile(pileName);
        } else {
            result << player->getPile(pileName);
            if (pileName.startsWith("#")) {
                const QVariantList notifiedIds = player->getTag(
                    pileName.mid(1) + "ForAI").toList();
                foreach (const QVariant &id, notifiedIds) {
                    bool ok = false;
                    const int cardId = id.toInt(&ok);
                    if (ok) result << cardId;
                }
            }
        }
    }

    result.removeAll(Card::S_UNKNOWN_CARD_ID);
    QList<int> uniqueResult;
    foreach (int id, result) {
        if (!uniqueResult.contains(id))
            uniqueResult << id;
    }
    return uniqueResult;
}

void ActiveSkillRequest::setCardSelection(const Card *card)
{
    selectedCardIds = card ? card->getSubcards() : QList<int>();
    const SkillCard *proxy = card ? qobject_cast<const SkillCard *>(card->getRealCard()) : nullptr;
    userString = proxy ? proxy->getUserString() : (card ? card->objectName() : QString());
    const QString skillName = !activationRef.key.skillName.isEmpty() ? activationRef.key.skillName
        : card ? card->getActivationSkillName() : QString();
    const auto *skill = Sanguosha ? dynamic_cast<const ViewAsSkillV2 *>(Sanguosha->getViewAsSkill(skillName)) : nullptr;
    if (skill) selectedCardIds = skill->selectionIdsFromCard(*this, card);
}

ViewAsSkillV2::ViewAsSkillV2(const QString &name, int n)
    : ViewAsSkill(name), m_n(qMax(0, n)), m_baseAmount(1)
{
}

QString ViewAsSkillV2::borrowedActivationMarkName(const QString &skillName)
{
    // An internal selector must not trigger gameplay MarkChanged callbacks.
    return QStringLiteral("sys_BorrowedActivation_%1").arg(skillName);
}

BorrowedActivationScope::BorrowedActivationScope(Room *room, ServerPlayer *player, const SkillInstanceRef &entry)
    : m_room(room), m_player(player),
      m_selector(ViewAsSkillV2::borrowedActivationMarkName(entry.key.skillName)),
      m_previous(player->getMark(m_selector))
{
    m_room->setPlayerMark(m_player, m_selector, entry.key.instanceID);
}

BorrowedActivationScope::~BorrowedActivationScope()
{
    m_room->setPlayerMark(m_player, m_selector, m_previous);
}

SkillPromptScope::SkillPromptScope(Room *room, ServerPlayer *player, const SkillInstanceRef &entry,
                                   const QVariantMap &prompt)
    : m_prompt{player, entry.key, player->getSkillInstanceStateValue(entry.key.skillName, entry.key.instanceID, "prompt")},
      m_activation(room, player, entry)
{
    write(player, m_prompt.key, prompt);
}

SkillPromptScope::PromptState::~PromptState()
{
    if (!player->findSkillInstance(key.skillName, key.instanceID)) return;
    if (previous.isValid()) player->setSkillInstanceStateValue(key.skillName, key.instanceID, "prompt", previous);
    else player->removeSkillInstanceStateValue(key.skillName, key.instanceID, "prompt");
}

QVariantMap SkillPromptScope::read(const Player *player, const SkillInstanceRef &entry)
{
    return player ? player->getSkillInstanceStateValue(entry.key.skillName, entry.key.instanceID, "prompt").toMap() : QVariantMap();
}

void SkillPromptScope::write(ServerPlayer *player, const SkillInstanceKey &key, const QVariantMap &prompt)
{
    player->setSkillInstanceStateValue(key.skillName, key.instanceID, "prompt", prompt);
}

SkillResponsePromptScope::SkillResponsePromptScope(Room *room, ServerPlayer *player, const SkillInstanceRef &entry)
    : m_useState(Sanguosha->currentRoomState()), m_activation(room, player, entry)
{
}

SkillResponsePromptScope::UseState::UseState(RoomState *state)
    : state(state), reason(state->getCurrentCardUseReason()), pattern(state->getCurrentCardUsePattern())
{
}

SkillResponsePromptScope::UseState::~UseState()
{
    state->setCurrentCardUseReason(reason);
    state->setCurrentCardUsePattern(pattern);
}

bool ViewAsSkillV2::canActivateRequest(const ActiveSkillRequest &request) const
{
    if (!request.initiator) return false;
    // A retained accepted effect exposes only its response prompt, never a new
    // Play action while nested draw/recast callbacks run before that prompt.
    if (request.reason == CardUseStruct::CARD_USE_REASON_PLAY
        && request.initiator->getSkillInstanceStateValue(objectName(),
            request.activationRef.key.instanceID, "accepted_view_as_effect").toBool()) return false;
    const int requiredId = request.initiator->getMark(borrowedActivationMarkName(objectName()));
    if (requiredId > 0
        && request.activationRef != SkillInstanceRef(request.initiator->objectName(),
                                                     SkillInstanceKey(objectName(), requiredId)))
        return false;
    return canActivate(request);
}

bool ViewAsSkillV2::canActivate(const ActiveSkillRequest &) const
{
    return false;
}

bool ViewAsSkillV2::prepareEquipSource(Room *room, SkillContext &context) const
{
    const auto *equip = isEquipSkill()
        ? dynamic_cast<const EquipSkillV2 *>(Sanguosha->getSkill(objectName())) : nullptr;
    if (!room || !context.owner || !equip || equip->getViewAsSkill() != this)
        return false;
    SkillContext source = context;
    if (!equip->prepareSource(room, source)) return false;
    context.sourceRef = source.sourceRef;
    context.physicalEquipSource = source.physicalEquipSource;
    // Name the activation entry without claiming that instance zero is a real instance.
    context.activationRef = SkillInstanceRef(context.owner->objectName(),
        SkillInstanceKey(objectName(), 0));
    context.instanceID = 0;
    return true;
}

bool ViewAsSkillV2::isEquipSourceAvailable(Room *room, const SkillContext &context) const
{
    const auto *equip = isEquipSkill()
        ? dynamic_cast<const EquipSkillV2 *>(Sanguosha->getSkill(objectName())) : nullptr;
    if (!room || !context.owner || !equip || equip->getViewAsSkill() != this)
        return false;
    SkillContext source = context;
    // Virtual equipment must retain the exact granting instance after payment.
    source.activationRef = context.sourceRef;
    return equip->isSourceAvailable(room, source);
}

bool ViewAsSkillV2::canSelectCard(const ActiveSkillRequest &request, const Card *candidate) const
{
    return candidate && request.selectedCardIds.length() < m_n;
}

bool ViewAsSkillV2::cardSelectionFeasible(const ActiveSkillRequest &request) const
{
    return request.selectedCardIds.length() == m_n;
}

bool ViewAsSkillV2::validateCardSelection(const ActiveSkillRequest &request) const
{
    const Player *player = request.initiator;
    if (!player) return false;
    if (request.selectedCardIds.isEmpty()) return cardSelectionFeasible(request);

    // Match the material available to pay(), including borrowed piles. An
    // effective equipment benefit alone does not make the equipment spendable.
    QSet<int> selectable;
    for (const Card *owned : player->getHandcards())
        selectable.insert(owned->getEffectiveId());
    for (const Card *owned : player->getEquips())
        selectable.insert(owned->getEffectiveId());
    if (isResponseOrUse()) {
        for (int id : player->getHandPile())
            selectable.insert(id);
    }
    for (int id : getExpandPileCardIds(player))
        selectable.insert(id);

    ActiveSkillRequest prefix = request;
    prefix.selectedCardIds.clear();
    for (int id : request.selectedCardIds) {
        // Consume each physical ID once, even when several sources expose it.
        if (id < 0 || !selectable.remove(id)) return false;
        const Card *candidate = Sanguosha->getCard(id);
        if (!candidate || !canSelectCard(prefix, candidate)) return false;
        prefix.selectedCardIds << id;
    }
    return cardSelectionFeasible(request);
}

const Card *ViewAsSkillV2::createCardFromSelection(const ActiveSkillRequest &request) const
{
    return validateCardSelection(request) ? createCard(request) : nullptr;
}

QList<int> ViewAsSkillV2::selectionIdsFromCard(const ActiveSkillRequest &, const Card *card) const
{
    return card ? card->getSubcards() : QList<int>();
}

const Card *ViewAsSkillV2::createCard(const ActiveSkillRequest &request) const
{
    if (declaresCardName()) {
        if (!cardSelectionFeasible(request)) return nullptr;
        const QString name = declaredName(request);
        return canDeclare(request, name) ? buildCard(request, name) : nullptr;
    }
	ActiveSkillCard *card = new ActiveSkillCard;
	card->setActiveSkill(this);
	card->setSkillName(objectName());
	card->addSubcards(request.selectedCardIds);
	card->setUserString(request.userString);
	return card;
}

bool ViewAsSkillV2::willThrowSelectedCards() const
{
    return true;
}

// A pattern-derived declaration matching several cards ("slash",
// "peach+analeptic") asks for the exact card and replaces the preview.
bool ViewAsSkillV2::cost(Room *room, SkillContext &context, const ActiveSkillRequest &request) const
{
    if (!declaresCardName() || declaresByDialog(request.reason)) return true;
    const QStringList names = usableNames(request);
    if (names.length() < 2) return true;
    const QString choice = room->askForChoice(context.invoker, objectName(), names.join("+"));
    if (!names.contains(choice)) return false;
    Card *card = buildCard(request, choice);
    if (!card) return false;
    card->deleteLater();
    card->setActivationSkill(objectName(), request.getActivationInstanceId());
    if (context.use_card)
        card->setSourceSkill(context.use_card->getSourceSkillName(),
                             context.use_card->getSourceSkillInstanceId());
    context.updated_card = card;
    return true;
}

bool ViewAsSkillV2::pay(Room *room, SkillContext &context, const ActiveSkillRequest &request) const
{
    if (!qobject_cast<const ActiveSkillCard *>(context.use_card)
        || !willThrowSelectedCards() || request.selectedCardIds.isEmpty())
        return true;
    ServerPlayer *initiator = const_cast<ServerPlayer *>(dynamic_cast<const ServerPlayer *>(request.initiator));
    if (!room || !initiator) return false;

    QList<int> payableIds;
    foreach (const Card *owned, initiator->getCards("he"))
        payableIds << owned->getEffectiveId();
    if (isResponseOrUse()) payableIds << initiator->getHandPile();
    payableIds << getExpandPileCardIds(initiator);
    foreach (int id, request.selectedCardIds) {
        if (!payableIds.removeOne(id)) return false;
    }

    CardMoveReason reason(CardMoveReason::S_REASON_THROW, initiator->objectName(), objectName(), QString());
    const bool allOwnedByInitiator = std::all_of(request.selectedCardIds.constBegin(),
        request.selectedCardIds.constEnd(), [room, initiator](int id) {
            return room->getCardOwner(id) == initiator;
        });

    LogMessage log;
    log.type = allOwnedByInitiator ? "$DiscardCard" : "$EnterDiscardPile";
    if (allOwnedByInitiator) log.from = initiator;
    foreach (int id, request.selectedCardIds)
        log.card_str += (log.card_str.isEmpty() ? "" : "+") + QString::number(id);
    room->sendLog(log);

    QList<CardsMoveStruct> moves;
    foreach (int id, request.selectedCardIds) {
        moves << CardsMoveStruct(id, room->getCardOwner(id), nullptr,
            room->getCardPlace(id), Player::DiscardPile, reason);
    }
    room->moveCardsAtomic(moves, true);
    return true;
}

QString ViewAsSkillV2::historyKey(const ActiveSkillRequest &request) const
{
    if (!declaresCardName()) return objectName();
    // Declarations keep the used card's own key; re-validating it could fail after use.
    Card *card = Sanguosha->cloneCard(request.userString.isEmpty()
        ? declaredName(request) : request.userString);
    if (!card) return objectName();
    const QString key = card->getClassName();
    delete card;
    return key;
}

ViewAsSkillV2::TargetMode ViewAsSkillV2::targetMode() const { return SelectTargets; }
bool ViewAsSkillV2::canSelectTarget(const ActiveSkillRequest &, const QList<const Player *> &, const Player *) const { return false; }
bool ViewAsSkillV2::targetsFeasible(const ActiveSkillRequest &, const QList<const Player *> &) const { return false; }
ViewAsSkillV2::TargetEffectMode ViewAsSkillV2::targetEffectMode() const { return EachTarget; }
ViewAsSkillV2::EffectFlow ViewAsSkillV2::effect(SkillContext &) const { return ContinueEffects; }
ViewAsSkillV2::EffectFlow ViewAsSkillV2::effectOnTarget(SkillContext &, ServerPlayer *) const { return ContinueEffects; }
ViewAsSkillV2::EffectFlow ViewAsSkillV2::effectOnTargetGroup(SkillContext &, const QList<ServerPlayer *> &) const { return ContinueEffects; }

ViewAsSkillV2::EffectFlow ViewAsSkillV2::skillEffect(SkillContext &context, ServerPlayer *target) const
{
    if (!target || !target->isAlive()) return ContinueEffects;
    Room *room = target->getRoom();
    if (!room) return ContinueEffects;

    const SkillContext identity = context;
    // Target cancellation is scoped to this dispatch; manual traversal remains
    // owned by the author callback and cannot be disabled by an interceptor.
    context.is_canceled = false;
    context.current_event = EventSkillEffectTarget;
    QVariant contextData = QVariant::fromValue(context);
    const bool skipped = room->getThread()->trigger(EventSkillEffectTarget, room, target, contextData);
    context = contextData.value<SkillContext>();

    // EffectTarget interceptors may update effect state, but never execution identity.
    context.skill_name = identity.skill_name;
    context.sourceRef = identity.sourceRef;
    context.physicalEquipSource = identity.physicalEquipSource;
    context.activationRef = identity.activationRef;
    context.initiator = identity.initiator;
    context.invoker = identity.invoker;
    context.owner = identity.owner;
    context.use_card = identity.use_card;
    context.original_data = identity.original_data;
    context.instanceID = identity.instanceID;
    context.executionID = identity.executionID;
    context.manual_effect = identity.manual_effect;
    context.amount = identity.amount;
    context.current_event = EventSkillEffectTarget;

    // Manual traversal obeys the same cancellation and post-hook liveness gate.
    if (skipped || context.is_canceled || !target->isAlive()) return ContinueEffects;
    return effectOnTarget(context, target);
}

void ViewAsSkillV2::setN(int n)
{
    m_n = qMax(0, n);
}

int ViewAsSkillV2::getBaseAmount() const
{
    return m_baseAmount;
}

int ViewAsSkillV2::getEffectiveAmount(const SkillContext &context) const
{
    if (context.hasModifiedAmount())
        return qMax(0, context.modified_amount);
    return qMax(0, context.amount);
}

SkillInstanceRef ViewAsSkillV2::getAmountRef(const SkillContext &context) const
{
    return context.activationRef;
}

bool ViewAsSkillV2::viewFilter(const QList<const Card *> &, const Card *) const
{
    return false;
}

const Card *ViewAsSkillV2::viewAs(const QList<const Card *> &) const
{
    return nullptr;
}

// Like SkillDeclarationSession, a trigger-owned conversion reads its owner's dialog.
SkillDialogInfo ViewAsSkillV2::declarationDialog() const
{
    SkillDialogInfo info = getDialogInfo();
    if (!info.isValid()) {
        if (const Skill *owner = Sanguosha->getSkill(objectName()))
            info = owner->getDialogInfo();
    }
    return info;
}

bool ViewAsSkillV2::declaresCardName() const
{
    return declarationDialog().type == QLatin1String("guhuo");
}

bool ViewAsSkillV2::declaresByDialog(CardUseStruct::CardUseReason reason) const
{
    return reason == CardUseStruct::CARD_USE_REASON_PLAY
        || !declarationDialog().parameters.value("playOnly", true).toBool();
}

// Mirrors SkillDeclarationSession's guhuo candidates. Clones carry no package,
// so bans are read from the engine prototypes.
QStringList ViewAsSkillV2::listedNames() const
{
    const QVariantMap params = declarationDialog().parameters;
    const bool left = params.value("left", true).toBool();
    const bool right = params.value("right", true).toBool();
    const bool slashCombined = params.value("slashCombined", false).toBool();
    const bool delayed = params.value("delayedTricks", false).toBool();
    const QStringList banned = Sanguosha->getBanPackages();
    QList<const Card *> prototypes;
    for (const BasicCard *card : Sanguosha->findChildren<const BasicCard *>())
        prototypes << card;
    for (const TrickCard *card : Sanguosha->findChildren<const TrickCard *>())
        prototypes << card;
    QStringList names;
    for (const Card *card : prototypes) {
        const QString name = card->objectName();
        if (name.startsWith('_') || names.contains(name) || banned.contains(card->getPackage()))
            continue;
        const bool basic = card->isKindOf("BasicCard");
        const bool trick = card->isKindOf("TrickCard");
        if ((!left && basic) || (!right && trick) || (!basic && !trick)
            || (slashCombined && card->isKindOf("Slash") && name != "slash")
            || (trick && !delayed && !card->isNDTrick()))
            continue;
        names << name;
    }
    return names;
}

bool ViewAsSkillV2::canDeclare(const ActiveSkillRequest &request, const QString &name) const
{
    return listedNames().contains(name) && canDeclareListed(request, name);
}

bool ViewAsSkillV2::canDeclareListed(const ActiveSkillRequest &request, const QString &name) const
{
    const Player *player = request.initiator;
    if (!player || name.isEmpty() || !allowDeclaration(request, name))
        return false;
    const bool play = request.reason == CardUseStruct::CARD_USE_REASON_PLAY;
    // Only named card demands are declarable; "." and "@" requests ask for real cards.
    if (!play && (request.pattern.startsWith('.') || request.pattern.startsWith('@')))
        return false;
    Card *probe = Sanguosha->cloneCard(name, Card::SuitToBeDecided, -1);
    if (!probe) return false;
    probe->addSubcards(request.selectedCardIds);
    probe->setSkillName(objectName());
    probe->setCanRecast(false);
    bool usable = !declarationDialog().parameters.value("checkLocked", true).toBool()
        || !player->isLocked(probe);
    if (usable && play)
        usable = probe->isAvailable(player)
            && (request.pattern.isEmpty() || Sanguosha->matchPattern(request.pattern, player, probe));
    else if (usable)
        usable = Sanguosha->matchPattern(request.pattern, player, probe);
    delete probe;
    return usable;
}

QStringList ViewAsSkillV2::usableNames(const ActiveSkillRequest &request) const
{
    QStringList names;
    for (const QString &name : listedNames()) {
        if (canDeclareListed(request, name))
            names << name;
    }
    return names;
}

QString ViewAsSkillV2::declaredName(const ActiveSkillRequest &request) const
{
    if (declaresByDialog(request.reason) || canDeclare(request, request.userString))
        return request.userString;
    // A pattern-derived response previews its first match; cost() settles the choice.
    return usableNames(request).value(0);
}

bool ViewAsSkillV2::allowDeclaration(const ActiveSkillRequest &request, const QString &name) const
{
    return allowDeclaration(request.initiator, name);
}

bool ViewAsSkillV2::allowDeclaration(const Player *, const QString &) const
{
    return true;
}

Card *ViewAsSkillV2::buildCard(const ActiveSkillRequest &request, const QString &name) const
{
    Card *card = Sanguosha->cloneCard(name, Card::SuitToBeDecided, -1);
    if (!card) return nullptr;
    card->addSubcards(request.selectedCardIds);
    card->setSkillName(objectName());
    card->setCanRecast(false);
    return card;
}

SkillDeclarationReason ViewAsSkillV2::declarationReason(
    const Player *self, const QString &value, const Card *card) const
{
    if (!declaresCardName()) return ViewAsSkill::declarationReason(self, value, card);
    return self && allowDeclaration(self, value)
        ? SkillDeclarationReason::None : SkillDeclarationReason::CardUnavailable;
}

SkillDeclarationReason ViewAsSkillV2::declarationReason(
    const ActiveSkillRequest &request, const QString &value, const Card *card) const
{
    // Preserve specialised legacy reasons while applying the exact V2 instance gate.
    const SkillDeclarationReason reason = declarationReason(request.initiator, value, card);
    if (reason != SkillDeclarationReason::None) return reason;
    return request.initiator && allowDeclaration(request, value)
        ? SkillDeclarationReason::None : SkillDeclarationReason::CardUnavailable;
}

ZeroCardViewAsSkill::ZeroCardViewAsSkill(const QString &name)
    : ViewAsSkill(name)
{
}

const Card *ZeroCardViewAsSkill::viewAs(const QList<const Card *> &cards) const
{
    if (cards.isEmpty())
        return viewAs();
    return nullptr;
}

bool ZeroCardViewAsSkill::viewFilter(const QList<const Card *> &, const Card *) const
{
    return false;
}

OneCardViewAsSkill::OneCardViewAsSkill(const QString &name)
    : ViewAsSkill(name)
{
}

bool OneCardViewAsSkill::viewFilter(const QList<const Card *> &selected, const Card *to_select) const
{
    return selected.isEmpty() && viewFilter(to_select);
}

bool OneCardViewAsSkill::viewFilter(const Card *to_select) const
{
    if(filter_pattern.isEmpty()||to_select->hasFlag("using")) return false;
	QString pat = filter_pattern;
#if !defined(QSAN_ENGINE_BUILD)
	if (pat.endsWith("!")) {
		if (Self->isJilei(to_select)) return false;
		pat.chop(1);
	} else if (isResponseOrUse() && pat.contains("hand")) {
		QStringList handlist;
		handlist.append("hand");
		handlist << Self->getHandPileNames();
		pat.replace("hand", handlist.join(","));
	}
	return Sanguosha->matchExpPattern(pat, Self, to_select);
#else
	return Sanguosha->matchExpPattern(pat, nullptr, to_select);
#endif
}

const Card *OneCardViewAsSkill::viewAs(const QList<const Card *> &cards) const
{
	if (cards.length()>0)
		return viewAs(cards.first());
	return nullptr;
}

FilterSkill::FilterSkill(const QString &name)
    : OneCardViewAsSkill(name)
{
    frequency = Compulsory;
	response_pattern = "..";
}

bool FilterSkill::projectAIJudgmentCard(const Card *, const Card *&filtered) const
{
    // Arbitrary native/Lua filters have no implicit read-only guarantee.
    filtered = nullptr;
    return false;
}

TriggerSkill::TriggerSkill(const QString &name)
    : Skill(name), view_as_skill(nullptr), global(false), dynamic_priority(0.0)
{
}

const ViewAsSkill *TriggerSkill::getViewAsSkill() const
{
    return view_as_skill;
}

QList<TriggerEvent> TriggerSkill::getTriggerEvents() const
{
    return events;
}

int TriggerSkill::getPriority(TriggerEvent) const
{
    //return (frequency == Wake) ? 3 : 2;
    return 2;
}

bool TriggerSkill::hasCan(ServerPlayer *target, ServerPlayer *owner) const
{
    return target&&target->isAlive()&&owner->isAlive()&&owner->hasSkill(objectName());
}

bool TriggerSkill::triggerable(ServerPlayer *target, Room *room, TriggerEvent event, ServerPlayer *owner, QVariant) const
{
    return target==owner&&triggerable(target,room,event);
}

bool TriggerSkill::triggerable(const ServerPlayer *target, Room *, TriggerEvent) const
{
    return triggerable(target);
}

bool TriggerSkill::triggerable(const ServerPlayer *target) const
{
    return target && (global || (target->isAlive() && target->hasSkill(objectName())));
}

bool TriggerSkill::canWake(TriggerEvent, ServerPlayer *player, QVariant, Room *) const
{
    return player->getMark(objectName())<1;//||getFrequency(player) != Skill::Wake;
}

void TriggerSkill::record(TriggerEvent, Room *, ServerPlayer *, QVariant &, ServerPlayer *) const
{
}

bool TriggerSkill::trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data, ServerPlayer *) const
{
    return trigger(triggerEvent,room,player,data);
}

bool TriggerSkill::hasEvent(TriggerEvent triggerEvent) const
{
    //if (!triggerEvent) return false;
    return events.contains(triggerEvent);
}

ScenarioRule::ScenarioRule(Scenario *scenario)
    :TriggerSkill(scenario->objectName())
{
    setParent(scenario);
}

int ScenarioRule::getPriority(TriggerEvent) const
{
    return 0;
}

bool ScenarioRule::triggerable(const ServerPlayer *) const
{
    return true;
}

MasochismSkill::MasochismSkill(const QString &name)
    : TriggerSkill(name)
{
    events << Damaged;
}

bool MasochismSkill::trigger(TriggerEvent, Room *, ServerPlayer *player, QVariant &data) const
{
    DamageStruct damage = data.value<DamageStruct>();
    onDamaged(player, damage);
    return false;
}

PhaseChangeSkill::PhaseChangeSkill(const QString &name)
    : TriggerSkill(name)
{
    events << EventPhaseStart;
}

bool PhaseChangeSkill::trigger(TriggerEvent, Room *room, ServerPlayer *player, QVariant &) const
{
    return onPhaseChange(player, room);
}

DrawCardsSkill::DrawCardsSkill(const QString &name, bool is_initial)
    : TriggerSkill(name), is_initial(is_initial)
{
    events << DrawNCards;
}

bool DrawCardsSkill::triggerable(ServerPlayer *target, Room *, TriggerEvent, ServerPlayer *owner, QVariant data) const
{
    DrawStruct draw = data.value<DrawStruct>();
	if(is_initial){
		if(draw.reason!="InitialHandCards") return false;
	}else
		if(draw.reason!="draw_phase") return false;
    return target==owner&&owner->isAlive()&&owner->hasSkill(objectName());
}

bool DrawCardsSkill::trigger(TriggerEvent, Room *, ServerPlayer *player, QVariant &data) const
{
    DrawStruct draw = data.value<DrawStruct>();
	if(is_initial){
		if(draw.reason!="InitialHandCards") return false;
	}else
		if(draw.reason!="draw_phase") return false;
    draw.num = getDrawNum(player, draw.num);
	data = QVariant::fromValue(draw);
    return false;
}

GameStartSkill::GameStartSkill(const QString &name)
    : TriggerSkill(name)
{
    events << GameStart;
}

bool GameStartSkill::trigger(TriggerEvent, Room *, ServerPlayer *player, QVariant &) const
{
    onGameStart(player);
    return false;
}

TriggerSkillV2::TriggerSkillV2(const QString &name)
    : TriggerSkill(name), m_baseAmount(1)
{
}

TriggerList TriggerSkillV2::triggerable(TriggerEvent, Room*, ServerPlayer*, QVariant&) const
{
    m_defaultTriggerList.store(true, std::memory_order_relaxed);
    return TriggerList();
}

void TriggerSkillV2::record(TriggerEvent, Room *, ServerPlayer *, SkillContext &) const
{
    m_defaultRecord.store(true, std::memory_order_relaxed);
}

bool TriggerSkillV2::prepareSource(Room *room, SkillContext &ctx) const
{
    return isSourceAvailable(room, ctx);
}

bool TriggerSkillV2::isSourceAvailable(Room *room, const SkillContext &ctx) const
{
    // A global timing skill stays on the engine table. No seat owns an instance.
    if (isGlobal() && !isEquipSkill() && ctx.instanceID == 0 && !ctx.activationRef.isValid())
        return room && ctx.owner && room->getAllPlayers(true).contains(ctx.owner);
    const SkillInstanceRef &source = ctx.activationRef;
    return ctx.owner && source.isValid()
        && ctx.owner->hasSkillInstance(source.key.skillName, source.key.instanceID)
        && !ctx.owner->isSkillInvalid(source.key.skillName, source.key.instanceID)
        && room->canShowGeneralForSkill(source)
        && room->isSkillPreshownForTrigger(source);
}

bool TriggerSkillV2::cost(TriggerEvent, Room *, ServerPlayer *, SkillContext &) const
{
    return true;
}

bool TriggerSkillV2::pay(TriggerEvent, Room *, ServerPlayer *, SkillContext &) const
{
    return true;
}

bool TriggerSkillV2::effect(TriggerEvent, Room *, ServerPlayer *, SkillContext &) const
{
    return false;
}

bool TriggerSkillV2::effectTarget(TriggerEvent, Room *, ServerPlayer *, SkillContext &, ServerPlayer *) const
{
    return false;
}

bool TriggerSkillV2::skillEffect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                                  SkillContext &ctx, ServerPlayer *target) const
{
    if (!room || !target || (!target->isAlive() && !allowsDeadTarget(ctx, target)))
        return false;

    const SkillContext identity = ctx;
    ctx.is_canceled = false;
    ctx.current_event = EventSkillEffectTarget;
    QVariant ctx_data = QVariant::fromValue(ctx);

    bool skip = room->getThread()->trigger(EventSkillEffectTarget, room, target, ctx_data);

    const SkillContext &updated = ctx_data.value<SkillContext>();
    ctx.is_canceled = updated.is_canceled;
    ctx.bypass_cost = updated.bypass_cost;
    ctx.updated_targets = updated.updated_targets;
    ctx.is_forced = updated.is_forced;
    ctx.modified_amount = updated.modified_amount;
    ctx.modified_amount_set = updated.modified_amount_set;

    // EffectTarget interceptors may update effect state, but never execution identity.
    ctx.skill_name = identity.skill_name;
    ctx.sourceRef = identity.sourceRef;
    ctx.physicalEquipSource = identity.physicalEquipSource;
    ctx.activationRef = identity.activationRef;
    ctx.initiator = identity.initiator;
    ctx.invoker = identity.invoker;
    ctx.owner = identity.owner;
    ctx.use_card = identity.use_card;
    ctx.original_data = identity.original_data;
    ctx.instanceID = identity.instanceID;
    ctx.executionID = identity.executionID;
    ctx.manual_effect = identity.manual_effect;
    ctx.amount = identity.amount;
    ctx.current_event = EventSkillEffectTarget;

    // Setting cancellation is sufficient; the interceptor need not break
    // the surrounding game event to suppress this recipient's effect.
    if (skip || ctx.is_canceled
        || (!target->isAlive() && !allowsDeadTarget(ctx, target)))
        return false;

    return effectTarget(triggerEvent, room, player, ctx, target);
}

bool TriggerSkillV2::trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                             QVariant &data) const
{
    // Legacy callers (e.g. Pingjian borrowing V2 skills) have no explicit owner.
    // V2 cost()/effect() dereference ctx.owner, so the invoking player is the owner.
    return trigger(triggerEvent, room, player, data, player);
}

bool TriggerSkillV2::trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                             QVariant &data, ServerPlayer *owner) const
{
    SkillContext ctx;
    ctx.original_data = &data;
    ctx.owner = owner;
    ctx.invoker = player;
    ctx.amount = m_baseAmount;
    
    bool do_cost = cost(triggerEvent, room, player, ctx);
    if (!do_cost) return false;
    bool do_pay = pay(triggerEvent, room, player, ctx);
    if (!do_pay) return false;
    return effect(triggerEvent, room, player, ctx);
}

void TriggerSkillV2::willInvoke(SkillContext &ctx) const
{
    Q_UNUSED(ctx);
}

void TriggerSkillV2::targetConfirming(SkillContext &ctx) const
{
    Q_UNUSED(ctx);
}

void TriggerSkillV2::invoking(SkillContext &ctx) const
{
    Q_UNUSED(ctx);
}

void TriggerSkillV2::effect(SkillContext &ctx) const
{
    Q_UNUSED(ctx);
}

void TriggerSkillV2::effectFinished(SkillContext &ctx) const
{
    Q_UNUSED(ctx);
}

int TriggerSkillV2::getBaseAmount() const
{
    return m_baseAmount;
}

int TriggerSkillV2::getEffectiveAmount(const SkillContext &ctx) const
{
    if (ctx.hasModifiedAmount())
        return qMax(0, ctx.modified_amount);
    return qMax(0, ctx.amount);
}

QString TriggerSkillV2::parseSkillName(const QString &fullName, QString *source,
                                       QString *target, int *multiplier, int *instanceId)
{
    if (multiplier) *multiplier = 1;
    if (source) *source = QString();
    if (target) *target = QString();
    if (instanceId) *instanceId = 0;

    QString name = fullName;

    int split = -1;
    if ((split = name.indexOf('*')) != -1) {
        if (multiplier) *multiplier = name.mid(split + 1).toInt();
        name = name.left(split);
    }

    QString baseName;
    int parsedInstanceId = SkillInstanceUtils::parseName(name, baseName);
    if (instanceId) *instanceId = parsedInstanceId;
    name = baseName;

    if (name.contains("'")) {
        QStringList parts = name.split("'");
        if (source) *source = parts.first();
        name = parts.last();
    }

    if (name.contains("->")) {
        QStringList parts = name.split("->");
        if (target) *target = parts.last();
        name = parts.first();
    }

    return name;
}

RetrialSkill::RetrialSkill(const QString &name, bool exchange)
    : TriggerSkill(name)
{
    events << AskForRetrial;
    this->exchange = exchange;
}

bool RetrialSkill::trigger(TriggerEvent, Room *room, ServerPlayer *player, QVariant &data) const
{
    JudgeStruct *judge = data.value<JudgeStruct *>();
    const Card *retrial_card = onRetrial(player, judge);
    if (retrial_card) {
        // The prompt may be declined; project a lifecycle only after acceptance.
        LegacySkillActivation activation(room, player, objectName());
        if (!activation) return false;
		room->retrial(retrial_card, player, judge, objectName(), exchange);
    }
    return false;
}

SPConvertSkill::SPConvertSkill(const QString &from, const QString &to)
    : GameStartSkill(QString("cv_%1").arg(from)), from(from), to(to)
{
    to_list = to.split("+");
}

bool SPConvertSkill::triggerable(const ServerPlayer *target) const
{
    if (target == nullptr) return false;
    if (Config.EnableHegemony) return false;
    if (!Config.value("EnableSPConvert", true).toBool()) return false;
    if (!isNormalGameMode(Config.GameMode.mode_id)) return false;
    foreach (QString to_gen, to_list) {
        if(Config.value("Banlist/Roles").toStringList().contains(to_gen)) continue;
		const General *gen = Sanguosha->getGeneral(to_gen);
        if (gen && !Sanguosha->getBanPackages().contains(gen->getPackage())) {
            return GameStartSkill::triggerable(target)
			&& (target->getGeneralName() == from || target->getGeneral2Name() == from);
        }
    }
    return false;
}

void SPConvertSkill::onGameStart(ServerPlayer *player) const
{
    QStringList choicelist;
    foreach (QString to_gen, to_list) {
        if(Config.value("Banlist/Roles").toStringList().contains(to_gen)) continue;
        const General *gen = Sanguosha->getGeneral(to_gen);
        if (gen && !Sanguosha->getBanPackages().contains(gen->getPackage()))
            choicelist << to_gen;
    }
    QString data = choicelist.join("\\,\\");
    if (choicelist.length() >= 2)
        data.replace("\\,\\" + choicelist.last(), "\\or\\" + choicelist.last());
    if (player->askForSkillInvoke(this, data, false)) {
		Room *room = player->getRoom();
        QString to_cv;
        if (player->getAI()) to_cv = room->askForChoice(player, objectName(), choicelist.join("+"));
        else to_cv = room->askForGeneral(player, choicelist);

        bool isSecondaryHero = (player->getGeneralName() != from && player->getGeneral2Name() == from);

        room->changeHero(player, to_cv, true, false, isSecondaryHero);

        const General *general = Sanguosha->getGeneral(to_cv);
        const QString kingdom = general->getKingdom();
        if (!isSecondaryHero && kingdom != "god" && kingdom != player->getKingdom())
            room->setPlayerProperty(player, "kingdom", kingdom);
    }
}

ProhibitSkill::ProhibitSkill(const QString &name)
    : Skill(name, Skill::Compulsory)
{
}

ProhibitSkillV2::ProhibitSkillV2(const QString &name)
    : ProhibitSkill(name), m_holderSelector(CorrectSkill_Secondary)
{
}

void ProhibitSkillV2::setHolderSelector(CorrectSkillHolderSelector selector)
{
    if (m_holderSelector == selector) return;
    m_holderSelector = selector;
    ++g_definitionMutationSerial;
}

bool ProhibitSkillV2::isProhibited(const Player *, const Player *, const Card *,
                                 const QList<const Player *> &) const
{
    return false;
}

ProhibitPindianSkill::ProhibitPindianSkill(const QString &name)
    : Skill(name, Skill::Compulsory)
{
}

DistanceSkill::DistanceSkill(const QString &name)
    : Skill(name, Skill::Compulsory)
{
}

int DistanceSkill::getCorrect(const Player *, const Player *) const
{
    return 0;
}

int DistanceSkill::getFixed(const Player *, const Player *) const
{
    return 0;
}

bool CorrectSkillGate::setAtoms(const QStringList &atoms)
{
    static const QHash<QString, Kind> kinds = {
        {"mark", Mark}, {"flag", Flag}, {"pile", Pile}, {"skill", OwnsSkill},
        {"tag", Tag}, {"property", Property}, {"trick", Trick},
        {"mark_prefix", MarkPrefix}, {"mark_suffix", MarkSuffix},
        {"card_skill", CardSkill}, {"card_flag", CardFlag}, {"card_tip", CardTip}};
    static const QHash<QString, Slot> slotNames = {
        {"{primary}", SlotPrimary}, {"{secondary}", SlotSecondary}, {"{card_id}", SlotCardId}};
    QList<Atom> parsed;
    for (const QString &text : atoms) {
        const int colon = text.indexOf(':');
        QString head = text.left(colon);
        Atom atom;
        atom.scope = ScopePrimary;
        if (head.startsWith("secondary.")) {
            atom.scope = ScopeSecondary;
            head = head.mid(10);
        } else if (head.startsWith("any.")) {
            atom.scope = ScopeAny;
            head = head.mid(4);
        }
        atom.name = text.mid(colon + 1);
        if (colon <= 0 || atom.name.isEmpty() || !kinds.contains(head)) return false;
        atom.kind = kinds.value(head);
        if (atom.scope != ScopePrimary && atom.kind >= CardSkill) return false;
        atom.slot = SlotNone;
        const int open = atom.name.indexOf('{');
        if (open >= 0) {
            const int close = atom.name.indexOf('}', open);
            if (close < 0 || !slotNames.contains(atom.name.mid(open, close - open + 1))) return false;
            atom.slot = slotNames.value(atom.name.mid(open, close - open + 1));
            atom.tail = atom.name.mid(close + 1);
            atom.name = atom.name.left(open);
            if (atom.tail.contains('{') || atom.kind == Property) return false;
        }
        // A run of literal skill names tests the same player's ownership. Group
        // only adjacent alternatives so the other live gates keep their order.
        if (atom.kind == OwnsSkill && atom.slot == SlotNone && atom.scope != ScopeAny
            && SkillInstanceUtils::baseName(atom.name) == atom.name) {
            if (!parsed.isEmpty() && parsed.constLast().kind == OwnsAnySkill
                && parsed.constLast().scope == atom.scope) {
                parsed.last().skillNames.insert(atom.name);
                continue;
            }
            atom.kind = OwnsAnySkill;
            atom.skillNames.insert(atom.name);
        }
        atom.property = atom.name.toUtf8();
        parsed << atom;
    }
    m_atoms = parsed;
    // Only literal source conditions whose changes are tracked by the engine
    // can rule out a skill for all targets of the same player.
    m_sourceOnly = !parsed.isEmpty() && std::all_of(parsed.cbegin(), parsed.cend(), [](const Atom &atom) {
        return atom.scope == ScopePrimary && atom.slot == SlotNone
            && (atom.kind == Mark || atom.kind == MarkPrefix || atom.kind == MarkSuffix
                || atom.kind == Flag || atom.kind == OwnsSkill || atom.kind == OwnsAnySkill);
    });
    ++g_definitionMutationSerial;
    return true;
}

bool CorrectSkillGate::playerHolds(const Atom &atom, const Player *player, const QString &name)
{
    switch (atom.kind) {
    case Mark: return player->getMark(name) != 0;
    case Flag: return player->hasFlag(name);
    case Pile: return !player->getPile(name).isEmpty();
    // Ownership without validity: hasSkill() implies it and stays out of InvaliditySkill callbacks.
    case OwnsSkill: return player->ownsSkill(name);
    case OwnsAnySkill: return player->ownsAnySkillNamed(atom.skillNames);
    case Tag: return player->getTag(name).isValid();
    case Property: return player->property(atom.property.constData()).toBool();
    case Trick: return player->containsTrick(name);
    case MarkPrefix: return player->hasMarkWithPrefix(name);
    case MarkSuffix: return player->hasMarkWithSuffix(name);
    default: return false;
    }
}

bool CorrectSkillGate::mayApply(const Player *primary, const Player *secondary, const Card *card) const
{
    if (m_atoms.isEmpty()) return true;
    for (const Atom &atom : m_atoms) {
        QString expanded;
        if (atom.slot != SlotNone) {
            const Player *slotPlayer = atom.slot == SlotPrimary ? primary
                : atom.slot == SlotSecondary ? secondary : nullptr;
            if (atom.slot == SlotCardId ? !card : !slotPlayer) continue;
            expanded = atom.name + (slotPlayer ? slotPlayer->objectName()
                                               : QString::number(card->getEffectiveId())) + atom.tail;
        }
        const QString &name = atom.slot == SlotNone ? atom.name : expanded;
        switch (atom.kind) {
        case CardSkill: if (card && card->hasSkillName(name)) return true; break;
        case CardFlag: if (card && card->hasFlag(name)) return true; break;
        case CardTip: if (card && card->hasTip(name)) return true; break;
        default:
            if (atom.scope == ScopeAny) {
                const Player *anchor = primary ? primary : secondary;
                if (!anchor) break;
                if (atom.kind == Tag && atom.slot == SlotNone) {
                    if (anchor->hasTagInRoom(name)) return true;
                    break;
                }
                const auto seats = anchor->getSiblings(true);
                if (seats.isEmpty()) {
                    if (playerHolds(atom, anchor, name)) return true;
                    break;
                }
                // A leading '#' belongs to a hidden skill. Qualified names
                // still need ownsSkill's exact instance check on each seat.
                if (atom.kind == OwnsSkill && !name.isEmpty() && name.indexOf(QLatin1Char('#'), 1) < 0) {
                    const auto index = SkillOwnerIndex::forPlayers(anchor->parent(), seats);
                    if (index.byName.contains(name)) return true;
                    break;
                }
                for (const Player *player : seats)
                    if (playerHolds(atom, player, name)) return true;
            } else {
                const Player *player = atom.scope == ScopeSecondary ? secondary : primary;
                if (player && playerHolds(atom, player, name)) return true;
            }
        }
    }
    return false;
}

DistanceSkillV2::DistanceSkillV2(const QString &name)
    : DistanceSkill(name), m_baseAmount(1), m_holderSelector(CorrectSkill_Primary),
      m_reveal(new ShowDistanceSkill(objectName()))
{
}

void DistanceSkillV2::setHolderSelector(CorrectSkillHolderSelector selector)
{
    if (m_holderSelector == selector) return;
    m_holderSelector = selector;
    ++g_definitionMutationSerial;
}

ShowDistanceSkill::ShowDistanceSkill(const QString &name) : ViewAsSkillV2(name)
{
}

bool ShowDistanceSkill::canActivate(const ActiveSkillRequest &request) const
{
    const Player *player = request.initiator;
    const SkillInstanceRef &ref = request.activationRef;
    const auto *distance = dynamic_cast<const DistanceSkillV2 *>(Sanguosha->getSkill(objectName()));
    if (!distance || distance->getViewAsSkill() != this || !distance->isVisible()
        || !player || !player->isAlive() || !HegemonyMode::enabledFor(player)
        || player->getPhase() != Player::Play
        || request.reason != CardUseStruct::CARD_USE_REASON_PLAY
        || ref.ownerObjectName != player->objectName() || ref.key.skillName != objectName()
        || (!request.userString.isEmpty() && request.userString != objectName())
        || !request.selectedCardIds.isEmpty() || !request.selectedTargetNames.isEmpty())
        return false;

    // Follow this exact live source, never a shown same-name sibling or another player's grant.
    const SkillInstanceRef root = SkillInstanceUtils::resolveRootRef(ref,
        [player](const SkillInstanceRef &current) -> const SkillInstance * {
            if (current.ownerObjectName != player->objectName()
                || player->isSkillInvalid(current.key.skillName, current.key.instanceID)) return nullptr;
            return player->findSkillInstance(current.key.skillName, current.key.instanceID);
        }, false);
    const SkillInstance *instance = root.isValid()
        ? player->findSkillInstance(root.key.skillName, root.key.instanceID) : nullptr;
    return instance && instance->source == SourceInnate
        && HegemonyMode::innateGeneralConcealed(player, instance->bindHead)
        && player->canShowGeneral(instance->bindHead == 1 ? "h" : "d");
}

const Card *ShowDistanceSkill::createCard(const ActiveSkillRequest &request) const
{
    if (!canActivate(request)) return nullptr;
    auto *card = new ShowDistanceCard;
    card->setSkillName(objectName());
    card->setUserString(objectName());
    return card;
}

CorrectSkillResult DistanceSkillV2::getCorrection(const CorrectSkillContext &context) const
{
    return CorrectSkillResult::useAmount(context.currentAmount);
}

CorrectSkillResult DistanceSkillV2::getFixedValue(const CorrectSkillContext &) const
{
    return CorrectSkillResult::noEffect();
}

MaxCardsSkill::MaxCardsSkill(const QString &name)
    : Skill(name, Skill::Compulsory)
{
}

int MaxCardsSkill::getExtra(const Player *) const
{
    return 0;
}

int MaxCardsSkill::getExtra(const Player *target, MaxCardsType::MaxCardsCount) const
{
    // Preserve every existing legacy/Lua override; donor corrections opt in
    // to the count mode only when they must distinguish prediction and choice.
    return getExtra(target);
}

int MaxCardsSkill::getFixed(const Player *) const
{
    return -1;
}

MaxCardsSkillV2::MaxCardsSkillV2(const QString &name)
    : MaxCardsSkill(name), m_baseAmount(1), m_holderSelector(CorrectSkill_Primary)
{
}

void MaxCardsSkillV2::setHolderSelector(CorrectSkillHolderSelector selector)
{
    if (m_holderSelector == selector) return;
    m_holderSelector = selector;
    ++g_definitionMutationSerial;
}

CorrectSkillResult MaxCardsSkillV2::getCorrection(const CorrectSkillContext &context) const
{
    return CorrectSkillResult::useAmount(context.currentAmount);
}

CorrectSkillResult MaxCardsSkillV2::getFixedValue(const CorrectSkillContext &) const
{
    return CorrectSkillResult::noEffect();
}

TargetModSkill::TargetModSkill(const QString &name)
    : Skill(name, Skill::Compulsory)
{
    pattern = "Slash";
}

QString TargetModSkill::getPattern() const
{
    return pattern;
}

int TargetModSkill::getResidueNum(const Player *, const Card *, const Player *) const
{
    return 0;
}

int TargetModSkill::getDistanceLimit(const Player *, const Card *, const Player *) const
{
    return 0;
}

int TargetModSkill::getExtraTargetNum(const Player *, const Card *) const
{
    return 0;
}

bool TargetModSkill::requiresShowForUse(const CardUseStruct &) const
{
    return false;
}

TargetModSkillV2::TargetModSkillV2(const QString &name, const QString &matchPattern)
    : TargetModSkill(name), m_baseAmount(1), m_holderSelector(CorrectSkill_Primary)
{
    pattern = matchPattern;
}

void TargetModSkillV2::setHolderSelector(CorrectSkillHolderSelector selector)
{
    if (m_holderSelector == selector) return;
    m_holderSelector = selector;
    ++g_definitionMutationSerial;
}

CorrectSkillResult TargetModSkillV2::getCorrection(const CorrectSkillContext &context) const
{
    return CorrectSkillResult::useAmount(context.currentAmount);
}

CorrectSkillResult TargetModSkillV2::getFixedValue(const CorrectSkillContext &) const
{
    return CorrectSkillResult::noEffect();
}

SlashNoDistanceLimitSkill::SlashNoDistanceLimitSkill(const QString &skill_name)
    : TargetModSkill(QString("#%1-slash-ndl").arg(skill_name)), name(skill_name)
{
}

InvaliditySkill::InvaliditySkill(const QString &name)
    : Skill(name)
{
}

bool InvaliditySkill::event(QEvent *event)
{
    if (event->type() == QEvent::DynamicPropertyChange) {
        m_gateMark = property("InvalidityMark").toString();
        m_gateMarkPrefix = property("InvalidityMarkPrefix").toString();
        m_gateCurrentSiblingSkill = property("InvalidityCurrentSiblingSkill").toString();
    }
    return Skill::event(event);
}

int SlashNoDistanceLimitSkill::getDistanceLimit(const Player *from, const Card *card, const Player *) const
{
    if (card->getSkillName() == name && from->hasSkill(name))
        return 999;
    return 0;
}

AttackRangeSkill::AttackRangeSkill(const QString &name) : Skill(name, Skill::Compulsory)
{
}

int AttackRangeSkill::getExtra(const Player *, bool) const
{
    return 0;
}

int AttackRangeSkill::getFixed(const Player *, bool) const
{
    return -1;
}

AttackRangeSkillV2::AttackRangeSkillV2(const QString &name)
    : AttackRangeSkill(name), m_baseAmount(1), m_holderSelector(CorrectSkill_Primary)
{
}

void AttackRangeSkillV2::setHolderSelector(CorrectSkillHolderSelector selector)
{
    if (m_holderSelector == selector) return;
    m_holderSelector = selector;
    ++g_definitionMutationSerial;
}

CorrectSkillResult AttackRangeSkillV2::getCorrection(const CorrectSkillContext &context) const
{
    return CorrectSkillResult::useAmount(context.currentAmount);
}

CorrectSkillResult AttackRangeSkillV2::getFixedValue(const CorrectSkillContext &) const
{
    return CorrectSkillResult::noEffect();
}

ViewAsEquipSkill::ViewAsEquipSkill(const QString &name) : Skill(name, Skill::Compulsory)
{
}

QString ViewAsEquipSkill::viewAsEquip(const Player *) const
{
    return "";
}

CardLimitSkill::CardLimitSkill(const QString &name) : Skill(name, Skill::Compulsory)
{
}

QString CardLimitSkill::limitList(const Player *) const
{
    return "";
}

QString CardLimitSkill::limitPattern(const Player *) const
{
    return "";
}

QString CardLimitSkill::limitReason(const Player *) const
{
    return "";
}

QString CardLimitSkill::limitList(const Player *player, const Card *) const
{
    return limitList(player);
}

QString CardLimitSkill::limitPattern(const Player *player, const Card *) const
{
    return limitPattern(player);
}

QString CardLimitSkill::limitReason(const Player *player, const Card *) const
{
    return limitReason(player);
}

DetachEffectSkill::DetachEffectSkill(const QString &skillname, const QString &pilename)
    : TriggerSkill(QString("#%1-clear").arg(skillname)), name(skillname), pile_name(pilename)
{
    events << EventLoseSkill;
}

bool DetachEffectSkill::triggerable(const ServerPlayer *target) const
{
    return target != nullptr;
}

bool DetachEffectSkill::trigger(TriggerEvent, Room *room, ServerPlayer *player, QVariant &data) const
{
    if (data.toString() == name) {
        if (pile_name.isEmpty())
            onSkillDetached(room, player);
        else
            player->clearOnePrivatePile(pile_name);
    }
    return false;
}

void DetachEffectSkill::onSkillDetached(Room *, ServerPlayer *) const
{
}

WeaponSkill::WeaponSkill(const QString &name)
    : TriggerSkill(name)
{
	attached_lord_skill = true;
    //global = true;
}

bool WeaponSkill::triggerable(const ServerPlayer *target) const
{
    return target && target->hasWeapon(objectName());
}

bool WeaponSkill::isEquipSkill() const
{
    return true;
}

ArmorSkill::ArmorSkill(const QString &name)
    : TriggerSkill(name)
{
	attached_lord_skill = true;
    //global = true;
}

bool ArmorSkill::triggerable(const ServerPlayer *target) const
{
    return target && target->hasArmorEffect(objectName());
}

bool ArmorSkill::isEquipSkill() const
{
    return true;
}

TreasureSkill::TreasureSkill(const QString &name)
    : TriggerSkill(name)
{
	attached_lord_skill = true;
    //global = true;
}

bool TreasureSkill::triggerable(const ServerPlayer *target) const
{
    return target && target->hasTreasure(objectName());
}

bool TreasureSkill::isEquipSkill() const
{
    return true;
}

EquipSkillV2::EquipSkillV2(const QString &name, const QString &equipmentName)
    : TriggerSkillV2(name), m_equipmentName(equipmentName.isEmpty() ? name : equipmentName)
{
    attached_lord_skill = true;
}

bool EquipSkillV2::prepareSource(Room *room, SkillContext &ctx) const
{
    ctx.activationRef = SkillInstanceRef();
    ctx.sourceRef = SkillInstanceRef();
    ctx.physicalEquipSource = PhysicalEquipSource();
    if (!ctx.owner) return false;
    // Event-owned effects are explicitly admitted by their event selector,
    // even when the card has left play or its former holder has died.
    if (usesEventSource(ctx)) {
        // A leave-equipment effect belongs to the original physical card, even
        // after uninstall/filter callbacks or a replacement in the same slot.
        if (ctx.original_data && ctx.original_data->canConvert<CardsMoveOneTimeStruct>()
            && (ctx.current_event == BeforeCardsMove || ctx.current_event == CardsMoveOneTime)) {
            const CardsMoveOneTimeStruct move = ctx.original_data->value<CardsMoveOneTimeStruct>();
            for (int i = 0; i < move.card_ids.size(); ++i) {
                const int id = move.card_ids.at(i);
                if (id < 0) continue;
                EquipmentMoveSource original = move.equipmentSourceBefore(id);
                if (ctx.current_event == BeforeCardsMove && move.from == ctx.owner
                    && move.from_places.value(i, Player::PlaceUnknown) == Player::PlaceEquip
                    && room->getCardOwner(id) == ctx.owner && room->getCardPlace(id) == Player::PlaceEquip) {
                    const Card *card = Sanguosha->getCard(id);
                    const Player *beneficiary = room->getEquipAreaBeneficiary(move.from);
                    if (card && card->getTypeId() == Card::TypeEquip && beneficiary)
                        original = {move.from->objectName(), card->objectName(), beneficiary->objectName()};
                }
                if (original.beneficiary != ctx.owner->objectName() || original.equipment != m_equipmentName) continue;
                ctx.physicalEquipSource = PhysicalEquipSource(original.holder, original.equipment, objectName(), id);
                break;
            }
        }
        return true;
    }
    if (!static_cast<const TriggerSkill *>(this)->triggerable(ctx.owner)) return false;
    const EffectiveEquip equip = ctx.owner->getEffectiveEquip(m_equipmentName);
    if (equip.cardId >= 0) {
        ctx.physicalEquipSource = PhysicalEquipSource(equip.areaOwner->objectName(), m_equipmentName,
                                                       objectName(), equip.cardId);
        return true;
    }
    for (const SkillInstanceRef &source : ctx.owner->viewAsEquipSources(m_equipmentName)) {
        if (!source.isValid() || (room->canShowGeneralForSkill(source)
            && room->isSkillPreshownForTrigger(source))) {
            ctx.activationRef = source;
            ctx.sourceRef = source;
            return true;
        }
    }
    return false;
}

bool EquipSkillV2::isSourceAvailable(Room *room, const SkillContext &ctx) const
{
    // Physical/event/property effects survive payment that consumes the equip.
    // A virtual skill grant must retain the exact admitted instance throughout.
    if (!ctx.activationRef.isValid()) return true;
    return TriggerSkillV2::isSourceAvailable(room, ctx)
        && ctx.owner->viewAsEquipSources(m_equipmentName).contains(ctx.activationRef)
        && static_cast<const TriggerSkill *>(this)->triggerable(ctx.owner);
}

WeaponSkillV2::WeaponSkillV2(const QString &name, const QString &equipmentName)
    : EquipSkillV2(name, equipmentName)
{
}

bool WeaponSkillV2::triggerable(const ServerPlayer *target) const
{
    return target && target->hasWeapon(m_equipmentName);
}

TriggerList WeaponSkillV2::triggerable(TriggerEvent, Room *, ServerPlayer *target, QVariant &) const
{
    TriggerList result;
    if (triggerable(target)) result.insert(target, QStringList(objectName()));
    return result;
}

ArmorSkillV2::ArmorSkillV2(const QString &name, const QString &equipmentName)
    : EquipSkillV2(name, equipmentName)
{
}

bool ArmorSkillV2::triggerable(const ServerPlayer *target) const
{
    return target && target->hasArmorEffect(m_equipmentName);
}

TriggerList ArmorSkillV2::triggerable(TriggerEvent, Room *, ServerPlayer *target, QVariant &) const
{
    TriggerList result;
    if (triggerable(target)) result.insert(target, QStringList(objectName()));
    return result;
}

TreasureSkillV2::TreasureSkillV2(const QString &name, const QString &equipmentName)
    : EquipSkillV2(name, equipmentName)
{
}

bool TreasureSkillV2::triggerable(const ServerPlayer *target) const
{
    return target && target->hasTreasure(m_equipmentName);
}

TriggerList TreasureSkillV2::triggerable(TriggerEvent, Room *, ServerPlayer *target, QVariant &) const
{
    TriggerList result;
    if (triggerable(target)) result.insert(target, QStringList(objectName()));
    return result;
}

MarkAssignSkill::MarkAssignSkill(const QString &mark, int n)
    : GameStartSkill(QString("#%1-%2").arg(mark).arg(n)), mark_name(mark), n(n)
{
}

void MarkAssignSkill::onGameStart(ServerPlayer *player) const
{
    player->getRoom()->setPlayerMark(player, mark_name, player->getMark(mark_name) + n);
}

PreSelectionMetaSkill::PreSelectionMetaSkill(const QString &name)
    : Skill(name)
{
}

QStringList PreSelectionMetaSkill::onGeneralChoosing(Room *, ServerPlayer *, QStringList generals, const QString &) const
{
    return generals;
}

void PreSelectionMetaSkill::onGeneralNotChosen(Room *, ServerPlayer *, const QStringList &, const QString &, const QString &) const
{
}

QString PreSelectionMetaSkill::getActiveSkills() const
{
    return active_skills;
}

bool Skill::setProperty(const char* name, const QVariant& value) {
	return ThreadSafeHelper::setProperty(this, name, value);
}

Skill::LimitScope Skill::getLimitScope() const
{
    return Limit_None;
}

SkillInstanceRef Skill::getUsageRef(const SkillContext &ctx) const
{
    QString legacyOwnerObjectName;
    // Legacy contexts predate immutable provenance. They may only use their
    // local owner/invoker and explicit instance ID as an activation fallback.
    if (ctx.instanceID > 0) {
        ServerPlayer *legacyOwner = ctx.owner ? ctx.owner : ctx.invoker;
        if (legacyOwner) legacyOwnerObjectName = legacyOwner->objectName();
    }
    return SkillInstanceUtils::resolveActivationUsageRef(ctx.activationRef,
                                                          legacyOwnerObjectName,
                                                          objectName(), ctx.instanceID);
}

int Skill::getMaxUsageLimit(const SkillContext &) const
{
    return 1;
}

bool Skill::isUsable(const SkillContext &ctx) const
{
    if (!ctx.invoker) {
        return false;
    }

    LimitScope scope = getLimitScope();
    if (scope == Limit_None) {
        return true;
    }
    if (scope == Limit_Custom) {
        return checkCustomUsage(ctx);
    }

    ServerPlayer *holder = getUsageHolder(ctx);
    if (!holder) {
        return false;
    }
    int max_limit = getMaxUsageLimit(ctx);
    QString tag_key = getUsageTagKey(ctx);
    if (tag_key.isEmpty() || max_limit <= 0) return false;
    int current_usage = holder->getMark(tag_key);
    
    return current_usage < max_limit;
}

void Skill::addUsage(const SkillContext &ctx) const
{
    if (!ctx.invoker) return;

    LimitScope scope = getLimitScope();
    if (scope == Limit_None || scope == Limit_Custom) return;

    ServerPlayer *holder = getUsageHolder(ctx);
    if (!holder) return;
    QString tag_key = getUsageTagKey(ctx);
    if (tag_key.isEmpty()) return;
    int current_usage = holder->getMark(tag_key);

    Room *room = holder->getRoom();
    if (room) room->setPlayerMark(holder, tag_key, current_usage + 1);
}

void Skill::resetUsage(const SkillContext &ctx) const
{
    LimitScope scope = getLimitScope();
    if (scope == Limit_None || scope == Limit_Custom) return;

    ServerPlayer *holder = getUsageHolder(ctx);
    if (!holder) return;
    QString key = getUsageTagKey(ctx);
    if (key.isEmpty()) return;
    Room *room = holder->getRoom();
    if (room) room->setPlayerMark(holder, key, 0);
}

// An unnamed phase scope counts the phase in progress, under the suffix the
// game rule clears when that phase ends; outside any phase it is per turn.
static QString currentPhaseClearSuffix(const Room *room)
{
    const ServerPlayer *current = room ? room->getCurrent() : nullptr;
    switch (current ? current->getPhase() : Player::NotActive) {
    case Player::RoundStart: return "-RoundStartClear";
    case Player::Start: return "-StartClear";
    case Player::Judge: return "-JudgeClear";
    case Player::Draw: return "-DrawClear";
    case Player::Play: return "-PlayClear";
    case Player::Discard: return "-DiscardClear";
    case Player::Finish: return "-FinishClear";
    default: return "-Clear";
    }
}

void Skill::resetUsage(ServerPlayer *owner, ServerPlayer *) const
{
    if (!owner) return;

    const LimitScope scope = getLimitScope();
    if (scope == Limit_None) return;

    SkillContext ctx;
    ctx.owner = owner;
    ctx.invoker = owner;
    if (scope == Limit_Custom) {
        resetUsage(ctx);
        return;
    }

    Room *room = owner->getRoom();
    QString suffix;
    switch (scope) {
    case Limit_Turn: suffix = "-Clear"; break;
    case Limit_Round: suffix = "_lun"; break;
    case Limit_Phase:
        suffix = m_phaseName.isEmpty() ? currentPhaseClearSuffix(room) : "-" + m_phaseName + "Clear";
        break;
    case Limit_Game: suffix = "_game"; break;
    default: return;
    }
    const QString key = SkillInstanceUtils::formatUsageMarkKey(objectName(), 0, suffix);
    if (room && !key.isEmpty()) room->setPlayerMark(owner, key, 0);
}

bool Skill::checkCustomUsage(const SkillContext &) const
{
    return true;
}

ServerPlayer *Skill::getUsageHolder(const SkillContext &ctx) const
{
    const SkillInstanceRef ref = getUsageRef(ctx);
    if (!ref.isValid()) {
        qWarning() << "Skill usage reference is unavailable:" << objectName();
        return nullptr;
    }

    Room *room = nullptr;
    const ServerPlayer *candidates[] = { ctx.owner, ctx.invoker, ctx.initiator };
    for (int i = 0; i < 3; ++i) {
        const ServerPlayer *candidate = candidates[i];
        if (candidate && candidate->getRoom()) {
            room = candidate->getRoom();
            break;
        }
    }
    if (!room) {
        qWarning() << "Skill usage holder has no room:" << ref.ownerObjectName;
        return nullptr;
    }

    ServerPlayer *holder = room->findPlayerByObjectName(ref.ownerObjectName, true);
    const bool hasInstance = holder
        && holder->hasSkillInstance(ref.key.skillName, ref.key.instanceID);
    const bool continuesViewAsEffect = holder
        && dynamic_cast<const ViewAsSkillV2 *>(this)
        && ref.key.skillName == objectName()
        && holder->getMark("ViewAsSkill_" + objectName() + "Effect") > 0;
    if (!hasInstance && !continuesViewAsEffect) {
        qWarning() << "Skill usage reference is invalid:" << ref.ownerObjectName
                   << ref.key.skillName << ref.key.instanceID;
        return nullptr;
    }
    return holder;
}

QString Skill::getUsageTagKey(const SkillContext &ctx) const
{
    LimitScope scope = getLimitScope();
    const SkillInstanceRef ref = getUsageRef(ctx);
    if (!ref.isValid()) return QString();

    const QString &skill_name = ref.key.skillName;
    const int instance_id = ref.key.instanceID;

    QString suffix;
    switch (scope) {
    case Limit_Turn: suffix = "-Clear"; break;
    case Limit_Round: suffix = "_lun"; break;
    case Limit_Phase:
        if (m_phaseName.isEmpty()) {
            const ServerPlayer *player = ctx.owner ? ctx.owner : ctx.invoker ? ctx.invoker : ctx.initiator;
            suffix = currentPhaseClearSuffix(player ? player->getRoom() : nullptr);
        } else {
            suffix = "-" + m_phaseName + "Clear";
        }
        break;
    case Limit_Game: suffix = "_game"; break;
    default: return QString();
    }
    return SkillInstanceUtils::formatUsageMarkKey(skill_name, instance_id, suffix);
}

AnytimeSkill::AnytimeSkill(const QString &name)
    : Skill(name, NotFrequent)
{
}

bool AnytimeSkill::canTrigger(ServerPlayer *) const
{
    return true;
}

bool AnytimeSkill::onTrigger(Room *, ServerPlayer *) const
{
    return false;
}

QVariant SkillContext::toVariant() const
{
    QVariantMap map;
    if (!skill_name.isEmpty())
        map["skill"] = skill_name;
    if (owner != nullptr)
        map["owner"] = owner->objectName();
    if (initiator != nullptr)
        map["initiator"] = initiator->objectName();
    if (invoker != nullptr)
        map["invoker"] = invoker->objectName();
    if (preferredTarget != nullptr) {
        map["preferredtarget"] = preferredTarget->objectName();
        map["preferredtargetseat"] = preferredTargetSeat;
    }
    if (!choice.isEmpty())
        map["choice"] = choice;
    if (extra_data.isValid())
        map["extra_data"] = extra_data;
    map["trigger_count"] = trigger_count;
    map["multiplier"] = multiplier;
    if (instanceID > 0)
        map["instanceID"] = instanceID;
    if (executionID > 0)
        map["executionID"] = executionID;
    if (physicalEquipSource.isValid()) map["physical_equipment"] = physicalEquipSource.toVariantMap();
    if (sourceRef.isValid())
        map["source"] = sourceRef.ownerObjectName + "/" + sourceRef.key.skillName + "#" + QString::number(sourceRef.key.instanceID);
    if (activationRef.isValid())
        map["activation"] = activationRef.ownerObjectName + "/" + activationRef.key.skillName + "#" + QString::number(activationRef.key.instanceID);
    return map;
}

QVariant CorrectSkillContext::getStateValue(const QString &key, const QVariant &defaultValue) const
{
    if (!holder || !instanceRef.isValid()) return defaultValue;
    const SkillInstance *instance = holder->findSkillInstance(instanceRef.key.skillName,
                                                               instanceRef.key.instanceID);
    if (!instance) return defaultValue;
    return instance->correctState.value(key, defaultValue);
}

QVariant ProhibitSkillContext::getStateValue(const QString &key, const QVariant &defaultValue) const
{
    if (!holder || !instanceRef.isValid()) return defaultValue;
    return holder->getSkillInstanceCorrectStateValue(instanceRef.key.skillName,
                                                    instanceRef.key.instanceID, key, defaultValue);
}

BattleArraySkill::BattleArraySkill(const QString &name, const QString &type)
    : TriggerSkill(name)
    , array_type(type)
{
    if (!inherits("LuaBattleArraySkill"))
        view_as_skill = new ArraySummonSkill(objectName());
}

void BattleArraySkill::summonFriends(ServerPlayer *player) const
{
    player->summonFriends(array_type);
}

ArraySummonSkill::ArraySummonSkill(const QString &name)
    : ZeroCardViewAsSkill(name)
{
}

const Card *ArraySummonSkill::viewAs() const
{
    QString name = objectName();
    name[0] = name[0].toUpper();
    name += "Summon";
    Card *card = Sanguosha->cloneSkillCard(name);
    card->setShowSkill(objectName());
    return card;
}

bool ArraySummonSkill::isEnabledAtPlay(const Player *player) const
{
    if (player->getAliveSiblings().length() < 3)
        return false;
    if (player->hasFlag("Global_SummonFailed"))
        return false;
    if (!player->canShowGeneral(player->inHeadSkills(objectName()) ? "h" : "d"))
        return false;
    const BattleArraySkill *skill = qobject_cast<const BattleArraySkill *>(Sanguosha->getTriggerSkill(objectName()));
    if (skill != nullptr) {
        QString type = skill->getArrayType();

        if (type == "Siege") {
            if (player->willBeFriendWith(player->getNextAlive()) && player->willBeFriendWith(player->getLastAlive()))
                return false;
            if (!player->willBeFriendWith(player->getNextAlive())) {
                if (!player->getNextAlive(2)->hasShownOneGeneral() && player->getNextAlive()->hasShownOneGeneral())
                    return true;
            }
            if (!player->willBeFriendWith(player->getLastAlive()))
                return !player->getLastAlive(2)->hasShownOneGeneral() && player->getLastAlive()->hasShownOneGeneral();

        } else if (type == "Formation") {
            int n = player->aliveCount(false);
            int asked = n;
            for (int i = 1; i < n; ++i) {
                Player *target = player->getNextAlive(i);
                if (player->isFriendWith(target))
                    continue;
                else if (!target->hasShownOneGeneral())
                    return true;
                else {
                    asked = i;
                    break;
                }
            }

            n -= asked;
            for (int i = 1; i < n; ++i) {
                Player *target = player->getLastAlive(i);
                if (player->isFriendWith(target))
                    continue;
                else if (!target->hasShownOneGeneral())
                    return true;
                else
                    break;
            }
        }
    }
    return false;
}
