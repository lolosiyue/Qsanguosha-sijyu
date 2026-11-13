#ifndef _PHOTO_H
#define _PHOTO_H

//#include "qsan-selectable-item.h"
//#include "player.h"
//#include "carditem.h"
//#include "protocol.h"

#include "generic-cardcontainer-ui.h"
//#include "sprite.h"

class ClientPlayer;
class RoleComboBox;
class QPushButton;
class CardItem;
class Sprite;

class Photo : public PlayerCardContainer
{
    Q_OBJECT

private:
    bool m_giftHighlighted;
    QGraphicsPixmapItem* m_giftHighlightFrame;

public:
    explicit Photo();
    ~Photo();
    const ClientPlayer *getPlayer() const;
    bool projectOverview(const QString &general, const QString &kingdom, int hp, int maxHp,
        int handCount, int handMax, bool hideHandCount, bool alive);
    void speak(const QString &content);
    virtual void repaintAll(bool all = false);
    QList<CardItem *> removeCardItems(const QList<int> &card_id, Player::Place place);

    void setEmotion(const QString &emotion, bool permanent = false);
    void tremble();
    void showSkillName(const QString &skill_name);
    void setTargetTip(const QString &tip);
    QString targetTip() const { return m_targetTip; }

    enum FrameType
    {
        S_FRAME_PLAYING,
        S_FRAME_RESPONDING,
        S_FRAME_SOS,
        S_FRAME_NO_FRAME
    };

    void setFrame(FrameType type);
    virtual QRectF boundingRect() const;
    void updatePhotoSize(int width, int height, qreal scale = 1.0);
    void setPhotoLayout(const QSanRoomSkin::PhotoLayout *layout);
    QGraphicsItem *getMouseClickReceiver();

    void setGiftHighlight(bool highlight);
    bool isGiftHighlighted() const;

    // Ten-foot presentation: drop the ornate frame art, keep every public
    // control (portrait, names, HP, hand count, role, equips, judgement).
    void setSeatTrim(bool trimmed);
    bool isSeatTrimmed() const { return m_seatTrimmed; }

public slots:
    void updatePhase();
    void hideEmotion();
    void hideSkillName();
    virtual void updateDuanchang();
    virtual void refresh(bool killed = false);

signals:
    void giftClicked();

protected:
    virtual void mouseReleaseEvent(QGraphicsSceneMouseEvent *event);
    inline virtual QGraphicsItem *_getEquipParent()
    {
        return _m_groupMain;
    }
    inline virtual QGraphicsItem *_getDelayedTrickParent()
    {
        return _m_groupMain;
    }
    inline virtual QGraphicsItem *_getAvatarParent()
    {
        return _m_groupMain;
    }
    inline virtual QGraphicsItem *_getMarkParent()
    {
        return _m_floatingArea;
    }
    inline virtual QGraphicsItem *_getPhaseParent()
    {
        return _m_groupMain;
    }
    inline virtual QGraphicsItem *_getRoleComboBoxParent()
    {
        return _m_groupMain;
    }
    inline virtual QGraphicsItem *_getProgressBarParent()
    {
        return this;
    }
    inline virtual QGraphicsItem *_getFocusFrameParent()
    {
        return _m_groupMain;
    }
    inline virtual QGraphicsItem *_getDeathIconParent()
    {
        return _m_groupDeath;
    }
    virtual QGraphicsItem *_getPileParent()
    {
        return _m_groupMain;
    }
    inline virtual QString getResourceKeyName()
    {
        return QSanRoomSkin::S_SKIN_KEY_PHOTO;
    }
    virtual void _adjustComponentZValues(bool killed = false);
    virtual void addEquips(QList<CardItem *> &equips);
    bool _addCardItems(QList<CardItem *> &card_items, const CardsMoveStruct &moveInfo);

    virtual void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget);

    bool _m_isReadyIconVisible;
    FrameType _m_frameType;
    int _m_cachedWidth;
    int _m_cachedHeight;
    qreal _m_scale;
    QGraphicsPixmapItem *_m_mainFrame;
    Sprite *emotion_item;
    QGraphicsPixmapItem *_m_skillNameItem;
    QGraphicsPixmapItem *_m_focusFrame;
    QGraphicsPixmapItem *_m_onlineStatusItem;
    QGraphicsRectItem *_m_duanchangMask;

private:
    // The emotion's own art: its single image faded in and out, or its frame animation.
    void showEmotionArt(const QString &emotion, bool permanent);

    QString m_targetTip;
    bool m_seatTrimmed = false;
    void _applySeatTrim();
    QGraphicsSimpleTextItem *m_targetTipItem = nullptr;
    QString m_overviewGeneral;
    QString m_overviewKingdom;
    QString m_overviewAssetRoot;
    int m_overviewHp = 0;
    int m_overviewMaxHp = 0;
    int m_overviewHandCount = 0;
    int m_overviewHandMax = 0;
    bool m_overviewHideHandCount = false;
    bool m_overviewPortraitReady = false;
    bool m_overviewValuesReady = false;
    bool m_overviewControlsPrepared = false;
    quint64 m_overviewSkinRevision = 0;
    quint64 m_overviewCatalogRevision = 0;
    void _applyLayoutTransform(const QSanRoomSkin::PhotoLayout *layout);
};

#endif

