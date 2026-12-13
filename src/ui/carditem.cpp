#include "carditem.h"
#include "engine.h"
#include "oracle_helper.h"
#include "general-info-card.h"
#include "roomscene.h"
#include "qsanbutton.h"
#include "skin-bank.h"
#include "ui-rng.h"
#include "effects/effects-policy.h"
#include "package-catalog.h"
#include "runtime-paths.h"
#include "theme-pack.h"

#include <QPainterPath>
#include <QDir>

void CardItem::_initialize()
{
    setFlag(QGraphicsItem::ItemIsMovable);
    m_opacityAtHome = 1.0;
    m_currentAnimation = nullptr;
    _m_width = G_COMMON_LAYOUT.m_cardNormalWidth;
    _m_height = G_COMMON_LAYOUT.m_cardNormalHeight;
    _m_isUnknownGeneral = false;
    _m_showFootnote = true;
    m_isSelected = false;
    m_isShiny = false;
#ifdef Q_OS_ANDROID
    m_touchLongPressTriggered = false;
#endif
    m_hasVirtualCardVisual = false;
    m_virtualCardSuit = Card::NoSuit;
    m_virtualCardNumber = 0;
    m_virtualCardBlack = true;
    m_convertedCardObjectName.clear();
    m_convertedCardName.clear();
    m_compactHandNameWidth = 0.0;
    auto_back = true;
    frozen = false;
    resetTransform();
    setTransform(QTransform::fromTranslate(-_m_width / 2, -_m_height / 2), true);
    m_cardId = Card::S_UNKNOWN_CARD_ID;
	setObjectName("unknown");
}

CardItem::CardItem(const Card *card)
{
    _initialize();
    m_isShiny = UiRng::bounded(4096) == 0;
    setCard(card);
    setAcceptHoverEvents(true);
}

CardItem::CardItem(const QString &general_name)
{
    _initialize();
    changeGeneral(general_name);
}

QRectF CardItem::boundingRect() const
{
    return G_COMMON_LAYOUT.m_cardFrameArea;
}

void CardItem::setCard(const Card *card)
{
    if (!card) return;
    m_convertedCardObjectName.clear();
    m_convertedCardName.clear();
    m_hasVirtualCardVisual = false;
    if (card->isVirtualCard()) {
        m_cardId = Card::S_UNKNOWN_CARD_ID;
        m_hasVirtualCardVisual = true;
        m_virtualCardSuit = card->getSuit();
        m_virtualCardNumber = card->getNumber();
        m_virtualCardBlack = card->isBlack();
        setObjectName(card->objectName());
        QString description;
        const QString cardName = card->objectName();
        const int cardCount = Sanguosha->getCardCount();
        for (int i = 0; i < cardCount; ++i) {
            const Card *engineCard = Sanguosha->getEngineCard(i);
            if (engineCard != nullptr && engineCard->objectName() == cardName) {
                description = engineCard->getDescription();
                break;
            }
        }
        if (description.isEmpty())
            description = card->getDescription();
        if (m_isShiny) description = QString("<font color=#FF0000>%1</font>").arg(description);
        setToolTip(buildOracleTooltip(QString(), description));
        return;
    }
	m_cardId = card->getId();
	const Card *c = Sanguosha->getCard(m_cardId);
	if(c!=nullptr){
		if(c->isKindOf("Xumou")) return;
		if(card->objectName().contains("_zhizhe_")) card = c;
	}
	setObjectName(card->objectName());
	QString description = card->getDescription();
	if (m_isShiny) description = QString("<font color=#FF0000>%1</font>").arg(description);
	setToolTip(buildOracleTooltip(QString(), description));
}

void CardItem::refreshTooltip()
{
    const Card *card = getCard();
    if (!card) return;
    QString description = card->getDescription();
    if (m_isShiny) description = QString("<font color=#FF0000>%1</font>").arg(description);
    setToolTip(buildOracleTooltip(QString(), description));
}

void CardItem::setEnabled(bool enabled)
{
    QSanSelectableItem::setEnabled(enabled);
}

void CardItem::setConvertedCardName(const QString &cardObjectName, const QString &name)
{
    if (m_convertedCardObjectName == cardObjectName && m_convertedCardName == name)
        return;
    m_convertedCardObjectName = cardObjectName;
    m_convertedCardName = name;
    update();
}

void CardItem::setCompactHandNameWidth(qreal width)
{
    const qreal boundedWidth = qMax<qreal>(0.0, width);
    if (qAbs(m_compactHandNameWidth - boundedWidth) < 0.01)
        return;
    m_compactHandNameWidth = boundedWidth;
    update();
}

CardItem::~CardItem()
{
    m_animationMutex.lock();
    if (m_currentAnimation != nullptr) {
        delete m_currentAnimation;
        m_currentAnimation = nullptr;
    }
    m_animationMutex.unlock();
}

void CardItem::changeGeneral(const QString &general_name)
{
    setObjectName(general_name);
    const General *general = Sanguosha->getGeneral(general_name);
    if (general) {
        setToolTip(GeneralInfoCard::forGeneral(general));
    } else {
        _m_isUnknownGeneral = true;
        setToolTip("");
    }
}

const Card *CardItem::getCard() const
{
    return Sanguosha->getCard(m_cardId);
}

void CardItem::setHomePos(QPointF home_pos)
{
    this->home_pos = home_pos;
}

QPointF CardItem::homePos() const
{
    return home_pos;
}

void CardItem::goBack(bool playAnimation, bool doFade)
{
    // NONE profile: no animation, straight to the final position. Every caller's
    // semantics are preserved - goBack(false) was already the "return immediately" branch.
    if (playAnimation && !G_EFFECTS.animationsEnabled()) {
        G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
        playAnimation = false;
    }
    if (playAnimation) {
        getGoBackAnimation(doFade);
        if (m_currentAnimation)
            m_currentAnimation->start();
    } else {
        m_animationMutex.lock();
        if (m_currentAnimation) {
            m_currentAnimation->stop();
            delete m_currentAnimation;
            m_currentAnimation = nullptr;
        }
        setPos(homePos());
        m_animationMutex.unlock();
    }
}

QAbstractAnimation *CardItem::getGoBackAnimation(bool doFade, bool smoothTransition, int duration)
{
    m_animationMutex.lock();
    if (m_currentAnimation) {
        m_currentAnimation->stop();
        delete m_currentAnimation;
        m_currentAnimation = nullptr;
    }
    QPropertyAnimation *goback = new QPropertyAnimation(this, "pos");
    goback->setEasingCurve(QEasingCurve::OutQuad);
    // REDUCED shortens, FULL keeps the original value. 0 never occurs here: NONE
    // cannot reach this point (goBack already set playAnimation=false, and _playMoveCardsAnimation already took the skip branch).
    goback->setDuration(qMax(1, G_EFFECTS.scaledDuration(duration)));
    goback->setEndValue(home_pos);
    m_currentAnimation = goback;

    if (doFade) {
        QParallelAnimationGroup *group = new QParallelAnimationGroup;
        QPropertyAnimation *disappear = new QPropertyAnimation(this, "opacity");
        double middleOpacity = qMax(opacity(), m_opacityAtHome);
        if (middleOpacity == 0) middleOpacity = 1.0;
        disappear->setEndValue(m_opacityAtHome);
        if (!smoothTransition) {
            disappear->setKeyValueAt(0.2, middleOpacity);
            disappear->setKeyValueAt(0.8, middleOpacity);
            disappear->setDuration(qMax(1, G_EFFECTS.scaledDuration(duration)));
        }

        group->addAnimation(goback);
        group->addAnimation(disappear);

        m_currentAnimation = group;
    }
    m_animationMutex.unlock();
    if (m_currentAnimation) {
        connect(m_currentAnimation, SIGNAL(finished()), this, SIGNAL(movement_animation_finished()));
        connect(m_currentAnimation, SIGNAL(destroyed()), this, SLOT(currentAnimationDestroyed()));
    }
    return m_currentAnimation;
}

void CardItem::currentAnimationDestroyed()
{
    QObject *ca = sender();
    if (m_currentAnimation == ca)
        m_currentAnimation = nullptr;
}

void CardItem::showAvatar(const QString &general_name)
{
    _m_avatarName = general_name;
}

void CardItem::hideAvatar()
{
    _m_avatarName = "";
}

void CardItem::setAutoBack(bool auto_back)
{
    this->auto_back = auto_back;
}

bool CardItem::isEquipped() const
{
    const Card *card = getCard();
    Q_ASSERT(card);
    const ClientPlayer *currentPlayer = Self;
    if (RoomSceneInstance != nullptr && RoomSceneInstance->getDashboardPlayer() != nullptr)
        currentPlayer = RoomSceneInstance->getDashboardPlayer();
    return currentPlayer != nullptr && currentPlayer->hasEquip(card);
}

void CardItem::setFrozen(bool is_frozen)
{
    frozen = is_frozen;
    if (frozen) cancelTouchPreview();
}

void CardItem::cancelTouchPreview()
{
#ifdef Q_OS_ANDROID
    m_touchLongPressTimer.stop();
    m_touchLongPressTriggered = false;
#endif
}

CardItem *CardItem::FindItem(const QList<CardItem *> &items, int card_id)
{
    foreach (CardItem *item, items) {
        if (item->getCard()) {
			if (item->getCard()->getId() == card_id)
				return item;
        }else if(card_id == Card::S_UNKNOWN_CARD_ID)
			return item;
    }
    return nullptr;
}

const int CardItem::_S_CLICK_JITTER_TOLERANCE = 1600;
const int CardItem::_S_MOVE_JITTER_TOLERANCE = 200;

void CardItem::mousePressEvent(QGraphicsSceneMouseEvent *mouseEvent)
{
    if (frozen) return;
    _m_lastMousePressScenePos = mapToParent(mouseEvent->pos());
#ifdef Q_OS_ANDROID
    m_touchLongPressTriggered = false;
    m_touchLongPressTimer.start(500, this);
#endif
}

void CardItem::mouseReleaseEvent(QGraphicsSceneMouseEvent *mouseEvent)
{
    if (frozen) return;

#ifdef Q_OS_ANDROID
    m_touchLongPressTimer.stop();
    if (m_touchLongPressTriggered) {
        m_touchLongPressTriggered = false;
        mouseEvent->accept();
        return;
    }
#endif

    QPointF totalMove = mapToParent(mouseEvent->pos()) - _m_lastMousePressScenePos;
    if (totalMove.x() * totalMove.x() + totalMove.y() * totalMove.y() < _S_MOVE_JITTER_TOLERANCE)
        emit clicked();
    else
        emit released();

    if (auto_back) {
        goBack(true, false);
    }
}

#ifdef Q_OS_ANDROID
bool CardItem::sceneEvent(QEvent *event)
{
    if (event->type() == QEvent::TouchCancel || event->type() == QEvent::UngrabMouse)
        cancelTouchPreview();
    return QGraphicsObject::sceneEvent(event);
}

void CardItem::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_touchLongPressTimer.timerId()) {
        QGraphicsObject::timerEvent(event);
        return;
    }
    m_touchLongPressTimer.stop();
    if (!frozen && isEnabled()
        && !QCoreApplication::instance()->property("qsan.application_suspended").toBool()) {
        m_touchLongPressTriggered = true;
        emit touchPreviewRequested(this);
    }
}
#endif

void CardItem::mouseMoveEvent(QGraphicsSceneMouseEvent *mouseEvent)
{
#ifdef Q_OS_ANDROID
    const QPointF touchMove = mapToParent(mouseEvent->pos()) - _m_lastMousePressScenePos;
    if (touchMove.x() * touchMove.x() + touchMove.y() * touchMove.y() >= _S_MOVE_JITTER_TOLERANCE)
        m_touchLongPressTimer.stop();
#endif
    if (!(flags() & QGraphicsItem::ItemIsMovable)) return;
    QPointF newPos = mapToParent(mouseEvent->pos());
    QPointF totalMove = newPos - _m_lastMousePressScenePos;
    if (totalMove.x() * totalMove.x() + totalMove.y() * totalMove.y() >= _S_CLICK_JITTER_TOLERANCE) {
        QPointF down_pos = mouseEvent->buttonDownPos(Qt::LeftButton);
        setPos(newPos - this->transform().map(down_pos));
    }
}

void CardItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event)
{
    if (frozen) return;

    if (hasFocus()) {
        event->accept();
        emit double_clicked();
    } else
        emit toggle_discards();
}

void CardItem::hoverEnterEvent(QGraphicsSceneHoverEvent *)
{
    emit enter_hover();
}

void CardItem::hoverLeaveEvent(QGraphicsSceneHoverEvent *)
{
    emit leave_hover();
}

void CardItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    painter->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);

    if (!isEnabled()) {
        painter->fillRect(G_COMMON_LAYOUT.m_cardMainArea, QColor(100, 100, 100, 255 * opacity()));
        painter->setOpacity(0.7 * opacity());
    }

    const Card *card = Sanguosha->getEngineCard(m_cardId);
    const Card *card_now = Sanguosha->getCard(m_cardId, false);
    bool zhizhe = card && card_now && card->objectName().contains("_zhizhe_");
    if (_m_isUnknownGeneral)
        painter->drawPixmap(G_COMMON_LAYOUT.m_cardMainArea, G_ROOM_SKIN.getPixmap(QString("generalCardBack"), QString(), true));
    else {
        const QString faceName = zhizhe ? card_now->objectName() : objectName();
        if (card || m_hasVirtualCardVisual) {
            const QString assetRoot = QSanRuntimePaths::assetRoot();
            const QString root = assetRoot.isEmpty() ? QDir::currentPath() : assetRoot;
            const quint64 skinRevision = G_ROOM_SKIN.visualRevision();
            const quint64 catalogRevision = QSanPackages::catalogRevision();
            const quint64 themeRevision = ThemePacks::revision();
            const bool assetsChanged = m_faceAssetRoot != root
                || m_faceSkinRevision != skinRevision || m_faceCatalogRevision != catalogRevision
                || m_faceThemeRevision != themeRevision;
            if (assetsChanged) {
                m_suitPixmap = QPixmap();
                m_numberPixmap = QPixmap();
            }
            if (m_facePixmap.isNull() || m_faceName != faceName || assetsChanged) {
                m_facePixmap = G_ROOM_SKIN.getCardMainPixmap(faceName, true);
                m_faceName = faceName;
                m_faceAssetRoot = root;
                m_faceSkinRevision = skinRevision;
                m_faceCatalogRevision = catalogRevision;
                m_faceThemeRevision = themeRevision;
            }
            painter->drawPixmap(G_COMMON_LAYOUT.m_cardMainArea, m_facePixmap);
        } else {
            // General cards retain live per-general hero-skin selection.
            painter->drawPixmap(G_COMMON_LAYOUT.m_cardMainArea, G_ROOM_SKIN.getCardMainPixmap(faceName, true));
        }
    }
    const auto drawSuitAndNumber = [this, painter](Card::Suit suit, int number, bool black, bool showNumber) {
        if (m_suitPixmap.isNull() || m_paintedSuit != int(suit)) {
            m_suitPixmap = G_ROOM_SKIN.getCardSuitPixmap(suit);
            m_paintedSuit = int(suit);
        }
        if (showNumber && (m_numberPixmap.isNull() || m_paintedNumber != number || m_paintedNumberBlack != black)) {
            m_numberPixmap = G_ROOM_SKIN.getCardNumberPixmap(number, black);
            m_paintedNumber = number;
            m_paintedNumberBlack = black;
        }
        painter->drawPixmap(G_COMMON_LAYOUT.m_cardSuitArea, m_suitPixmap);
        if (showNumber)
            painter->drawPixmap(G_COMMON_LAYOUT.m_cardNumberArea, m_numberPixmap);
    };
    if (card&&!(card_now&&card_now->isKindOf("Xumou"))) {
        drawSuitAndNumber(card->getSuit(), card->getNumber(), card->isBlack(), true);
		QStringList footnotes;
        if (zhizhe) {
			footnotes << Sanguosha->translate(card_now->getSkillName());
			QString description = card_now->getDescription();
			if (m_isShiny) description = QString("<font color=#FF0000>%1</font>").arg(description);
			setToolTip(buildOracleTooltip(QString(), description));
        }
		QString info = card->property("YingBianEffects").toString();
		if (!info.isEmpty()) footnotes << Sanguosha->translate(":" + info);
		foreach (QString tag, card->property("CharTag").toStringList())
			footnotes << Sanguosha->translate(":" + tag);
        if (!footnotes.isEmpty()) {
			setYingbiannote(footnotes.join(","));
            painter->drawImage(G_COMMON_LAYOUT.m_cardYingbianArea, _m_yingbiannoteImage);
        }

        // Deal with stupid QT...
        if (_m_showFootnote)
			painter->drawImage(G_COMMON_LAYOUT.m_cardFootnoteArea, _m_footnoteImage);
		else if(card_now){
            footnotes.clear();
            foreach (QString tip, card_now->getTips())
                footnotes << Sanguosha->translate(tip);
            if (!(zhizhe||card_now->getSkillName().isEmpty())) {
				info = Sanguosha->translate(card_now->objectName());
				info.append(Sanguosha->translate(card_now->getSuitString()));
				info.append(card_now->getNumberString());
				footnotes << info;
            }

            if (!footnotes.isEmpty()) {
                setFootnote(footnotes.join(","));
                // Deal with stupid QT...
                painter->drawImage(G_COMMON_LAYOUT.m_cardFootnoteArea, _m_footnoteImage);
            }
		}
	} else if (m_hasVirtualCardVisual) {
        drawSuitAndNumber(m_virtualCardSuit, m_virtualCardNumber, m_virtualCardBlack, m_virtualCardNumber > 0);
		if (_m_showFootnote)
			painter->drawImage(G_COMMON_LAYOUT.m_cardFootnoteArea, _m_footnoteImage);
    }

    if (!_m_avatarName.isEmpty())
        painter->drawPixmap(G_COMMON_LAYOUT.m_cardAvatarArea, G_ROOM_SKIN.getCardAvatarPixmap(_m_avatarName));

    if (m_isShiny) {
        static QBrush painter_brush(QColor(255, 215, 0, 64));
        painter->setBrush(painter_brush);
        painter->drawRect(G_COMMON_LAYOUT.m_cardMainArea);
    }

    if (m_compactHandNameWidth > 0.0 && card) {
        const QRect mainArea = G_COMMON_LAYOUT.m_cardMainArea;
        const int labelTop = qMax(G_COMMON_LAYOUT.m_cardSuitArea.bottom(),
            G_COMMON_LAYOUT.m_cardNumberArea.bottom()) + 3;
        const qreal labelWidth = qMin<qreal>(m_compactHandNameWidth, mainArea.width());
        const QRectF labelRect(mainArea.left(), labelTop, labelWidth,
            mainArea.bottom() - labelTop + 1);

        if (labelRect.width() >= 4.0 && labelRect.height() >= 12.0) {
            painter->save();
            painter->fillRect(labelRect, G_COMMON_LAYOUT.m_cardCompactNameBackgroundColor);
            painter->setPen(QPen(G_COMMON_LAYOUT.m_cardCompactNameBorderColor, 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(labelRect.adjusted(0.5, 0.5, -0.5, -0.5));

            QRect textRect = labelRect.adjusted(2.0, 3.0, -2.0, -3.0).toAlignedRect();
            IQSanComponentSkin::QSanSimpleTextFont nameFont = G_COMMON_LAYOUT.m_cardFootnoteFont;
            nameFont.m_vertical = true;
            nameFont.m_color = G_COMMON_LAYOUT.m_cardCompactNameTextColor;

            QString displayName = Sanguosha->translate(card->objectName());
            if (displayName.isEmpty())
                displayName = card->objectName();

            const int minimumFontSize = 8;
            auto requiredHeight = [&nameFont, &displayName]() {
                return displayName.length() * nameFont.m_fontSize.height()
                    + qMax(0, displayName.length() - 1) * nameFont.m_spacing;
            };
            while ((nameFont.m_fontSize.width() > textRect.width()
                       || requiredHeight() > textRect.height())
                && (nameFont.m_fontSize.width() > minimumFontSize
                    || nameFont.m_fontSize.height() > minimumFontSize)) {
                nameFont.m_fontSize.setWidth(qMax(minimumFontSize,
                    nameFont.m_fontSize.width() - 1));
                nameFont.m_fontSize.setHeight(qMax(minimumFontSize,
                    nameFont.m_fontSize.height() - 1));
            }

            const int characterHeight = nameFont.m_fontSize.height() + nameFont.m_spacing;
            const int maxCharacters = characterHeight > 0
                ? qMax(1, (textRect.height() + nameFont.m_spacing) / characterHeight)
                : 0;
            if (maxCharacters > 0 && displayName.length() > maxCharacters) {
                displayName = maxCharacters == 1
                    ? QStringLiteral("…")
                    : displayName.left(maxCharacters - 1) + QStringLiteral("…");
            }

            nameFont.paintText(painter, textRect,
                Qt::AlignHCenter | Qt::AlignTop, displayName);
            painter->restore();
        }
    }

    if (!m_convertedCardName.isEmpty()) {
        // Reuse the Guhuo option language: artwork on the left fades into a clear title panel.
        const QRect mainArea = G_COMMON_LAYOUT.m_cardMainArea;
        const int bandHeight = qMax(24, mainArea.height() / 6);
        const int sideMargin = qMax(3, mainArea.width() / 28);
        const QRectF band(mainArea.left() + sideMargin,
            mainArea.center().y() - bandHeight / 2.0,
            mainArea.width() - sideMargin * 2, bandHeight);
        const qreal radius = qMax(4, bandHeight / 5);
        QPainterPath bandPath;
        bandPath.addRoundedRect(band, radius, radius);

        painter->save();
        painter->setClipPath(bandPath);
        painter->setPen(Qt::NoPen);

        QLinearGradient panelGradient(0, band.top(), 0, band.bottom());
        panelGradient.setColorAt(0.0, QColor(47, 54, 63, 232));
        panelGradient.setColorAt(1.0, QColor(22, 26, 31, 238));
        painter->fillPath(bandPath, panelGradient);

        QPixmap artwork = G_ROOM_SKIN.getCardMainPixmap(m_convertedCardObjectName, true);
        if (!artwork.isNull()) {
            const QRectF artworkRect(band.left(), band.top(), band.width() * 0.64, band.height());
            QRect sourceRect = artwork.rect();
            const qreal targetRatio = artworkRect.width() / qMax<qreal>(1.0, artworkRect.height());
            int cropHeight = qMax(1, qRound(sourceRect.width() / targetRatio));
            if (cropHeight < sourceRect.height())
                sourceRect.setTop(sourceRect.top() + (sourceRect.height() - cropHeight) / 2);
            sourceRect.setHeight(qMin(cropHeight, sourceRect.height()));
            painter->drawPixmap(artworkRect, artwork, sourceRect);
        }

        QLinearGradient artworkFade(band.left(), 0, band.right(), 0);
        artworkFade.setColorAt(0.0, QColor(22, 26, 31, 20));
        artworkFade.setColorAt(0.32, QColor(22, 26, 31, 38));
        artworkFade.setColorAt(0.58, QColor(22, 26, 31, 224));
        artworkFade.setColorAt(1.0, QColor(22, 26, 31, 242));
        painter->fillPath(bandPath, artworkFade);
        painter->setClipping(false);

        painter->setPen(QPen(QColor(210, 191, 151, 172), 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(bandPath);

        QLinearGradient accentGradient(band.left(), 0, band.right(), 0);
        accentGradient.setColorAt(0.0, QColor(228, 185, 82, 40));
        accentGradient.setColorAt(0.45, QColor(228, 185, 82, 190));
        accentGradient.setColorAt(1.0, QColor(228, 185, 82, 220));
        painter->setPen(Qt::NoPen);
        painter->setBrush(accentGradient);
        painter->drawRoundedRect(QRectF(band.left() + 4, band.bottom() - 3,
            band.width() - 8, 2), 1, 1);

        const QRectF textRect(band.left() + band.width() * 0.43, band.top() + 1,
            band.width() * 0.54, band.height() - 4);
        QFont bandFont = painter->font();
        bandFont.setBold(true);
        bandFont.setPixelSize(qMax(13, bandHeight * 3 / 5));
        while (bandFont.pixelSize() > 10
            && QFontMetrics(bandFont).horizontalAdvance(m_convertedCardName) > textRect.width() - 6)
            bandFont.setPixelSize(bandFont.pixelSize() - 1);
        painter->setFont(bandFont);
        painter->setPen(QColor(244, 240, 229));
        painter->drawText(textRect, Qt::AlignCenter, m_convertedCardName);
        painter->restore();
    }
}

void CardItem::setFootnote(const QString &desc)
{
    const IQSanComponentSkin::QSanShadowTextFont &font = G_COMMON_LAYOUT.m_cardFootnoteFont;
    QRect rect = G_COMMON_LAYOUT.m_cardFootnoteArea;
    rect.moveTopLeft(QPoint(0, 0));
    // paint() also calls this setter: unchanged text must not rasterize again.
    const quint64 revision = G_ROOM_SKIN.visualRevision();
    if (!_m_footnoteImage.isNull() && m_footnoteText == desc
        && _m_footnoteImage.size() == rect.size() && m_footnoteSkinRevision == revision)
        return;
    m_footnoteText = desc;
    m_footnoteSkinRevision = revision;
    _m_footnoteImage = QImage(rect.size(), QImage::Format_ARGB32);
    _m_footnoteImage.fill(Qt::transparent);
    QPainter painter(&_m_footnoteImage);
    font.paintText(&painter, QRect(QPoint(0, 0), rect.size()),
        (Qt::AlignmentFlag)((int)Qt::AlignHCenter | Qt::AlignBottom | Qt::TextWrapAnywhere), desc);
}

void CardItem::setYingbiannote(const QString &desc)
{
    const IQSanComponentSkin::QSanShadowTextFont &font = G_COMMON_LAYOUT.m_cardFootnoteFont;
    QRect rect = G_COMMON_LAYOUT.m_cardYingbianArea;
    rect.moveTopLeft(QPoint(0, 0));
    const quint64 revision = G_ROOM_SKIN.visualRevision();
    if (!_m_yingbiannoteImage.isNull() && m_yingbianText == desc
        && _m_yingbiannoteImage.size() == rect.size() && m_yingbianSkinRevision == revision)
        return;
    m_yingbianText = desc;
    m_yingbianSkinRevision = revision;
    _m_yingbiannoteImage = QImage(rect.size(), QImage::Format_ARGB32);
    _m_yingbiannoteImage.fill(Qt::transparent);
    QPainter painter(&_m_yingbiannoteImage);
    font.paintText(&painter, QRect(QPoint(0, 0), rect.size()),
        (Qt::AlignmentFlag)((int)Qt::AlignHCenter | Qt::AlignBottom | Qt::TextWrapAnywhere), desc);
}

void CardItem::addActionButton(CardActionButton *button)
{
    if (!button || m_actionButtons.contains(button))
        return;
    button->setParentItem(this);
    m_actionButtons.append(button);
    updateActionButtonsLayout();
}

void CardItem::removeActionButton(const QString &buttonId)
{
    foreach (CardActionButton *btn, m_actionButtons) {
        if (btn->getButtonId() == buttonId) {
            m_actionButtons.removeOne(btn);
            btn->hide();
            btn->deleteLater();
            updateActionButtonsLayout();
            break;
        }
    }
}

QList<CardActionButton *> CardItem::getActionButtons() const
{
    return m_actionButtons;
}

void CardItem::updateActionButtonsLayout()
{
    if (m_actionButtons.isEmpty())
        return;

    // Card coordinates start at the face's top-left, not its centre. Keep
    // actions inside the face so they follow the parent card during selection.
    const QRectF face = G_COMMON_LAYOUT.m_cardMainArea;
    const qreal inset = 4;
    qreal right = face.right() - inset;
    qreal top = face.top() + inset;
    qreal rowHeight = 0;
    for (CardActionButton *btn : m_actionButtons) {
        const QSizeF size = btn->boundingRect().size();
        if (right - size.width() < face.left() + inset && rowHeight > 0) {
            right = face.right() - inset;
            top += rowHeight + inset;
            rowHeight = 0;
        }
        btn->setPos(right - size.width(), top);
        right -= size.width() + inset;
        rowHeight = qMax(rowHeight, size.height());
    }
}

void CardItem::clearActionButtons()
{
    foreach (CardActionButton *btn, m_actionButtons) {
        btn->hide();
        btn->deleteLater();
    }
    m_actionButtons.clear();
}

// CardActionButton implementation

CardActionButton::CardActionButton(CardItem *parent)
    : QSanButton(parent), m_cardItem(parent), m_actionMode(S_MODE_DIRECT), m_luaCallback(0)
{
    setObjectName("CardActionButton");
    connect(this, &QSanButton::clicked, this, [this]() {
        if (m_cardItem)
            emit m_cardItem->actionButtonClicked(m_buttonId, m_cardItem->getId());
    });
}

CardActionButton::~CardActionButton()
{
}

void CardActionButton::setButtonId(const QString &id)
{
    m_buttonId = id;
}

QString CardActionButton::getButtonId() const
{
    return m_buttonId;
}

void CardActionButton::setIconName(const QString &iconName)
{
    m_iconName = iconName;
    _m_groupName = QStringLiteral("carditem");
    setButtonName(iconName);
    redraw(); // Load all four native states and their matching hit mask.
    if (m_cardItem) m_cardItem->updateActionButtonsLayout();
}

QString CardActionButton::getIconName() const
{
    return m_iconName;
}

void CardActionButton::setTooltip(const QString &tooltip)
{
    m_tooltip = tooltip;
    setToolTip(tooltip);
}

QString CardActionButton::getTooltip() const
{
    return m_tooltip;
}

void CardActionButton::setActionMode(ActionMode mode)
{
    m_actionMode = mode;
}

CardActionButton::ActionMode CardActionButton::getActionMode() const
{
    return m_actionMode;
}

void CardActionButton::setLuaCallback(int callbackRef)
{
    m_luaCallback = callbackRef;
}

int CardActionButton::getLuaCallback() const
{
    return m_luaCallback;
}

void CardActionButton::setCallbackKey(const QString &key)
{
    m_callbackKey = key;
}

QString CardActionButton::getCallbackKey() const
{
    return m_callbackKey;
}
