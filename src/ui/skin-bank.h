#ifndef _SKIN_BANK_H
#define _SKIN_BANK_H

#define QSAN_UI_LIBRARY_AVAILABLE

//#include "card.h"
#include "qsanbutton.h"
#include "util.h"

#include "json.h"

#include <QPixmap>

// Scale a pixmap to a logical size while rendering enough physical pixels for
// the target device/view scale. Results are shared through QPixmapCache.
QPixmap scaledPixmapForDevice(const QPixmap &source, const QSize &logicalSize,
    qreal deviceScale = 0.0, Qt::AspectRatioMode aspectMode = Qt::IgnoreAspectRatio);

// UI text is rasterized into an oversized DPR-tagged buffer before it is given
// to a QGraphicsPixmapItem. Config key UITextSupersample can override auto mode.
int getUITextSupersample();

class IQSanComponentSkin
{ // interface class
public:
    class QSanSimpleTextFont
    {
    public:
        int *m_fontFace;
        QSize m_fontSize;
        int m_spacing;
        int m_weight;
        QColor m_color;
        bool m_vertical;
        QSanSimpleTextFont();
        bool tryParse(const QVariant &arg);
        void paintText(QPainter *painter, QRect pos, Qt::Alignment align, const QString &text) const;
        // this function's prototype is confusing. It will CLEAR ALL contents on the
        // QGraphicsPixmapItem passed in and then start drawing.
        void paintText(QGraphicsPixmapItem *item, QRect pos, Qt::Alignment align, const QString &text) const;
        QPixmap paintTextToQPixmap(QSize size, Qt::Alignment align, const QString &text) const;

    protected:
        static QHash<QString, int *> _m_fontBank;
    };

    class QSanShadowTextFont : public QSanSimpleTextFont
    {
    public:
        // tryParse leaves the shadow fields untouched when the skin key is absent
        // (e.g. dashboard has no "extraSkillFont"), so the PODs need safe defaults;
        // radius -1 means "no shadow" (same default tryParse uses for short arrays)
        // and keeps garbage values out of QRect math in Debug checked-integer builds.
        QSanShadowTextFont() : m_shadowRadius(-1), m_shadowDecadeFactor(0.0) {}
        int m_shadowRadius;
        double m_shadowDecadeFactor;
        QPoint m_shadowOffset;
        QColor m_shadowColor;
        bool tryParse(const QVariant &arg);
        void paintText(QPainter *painter, QRect pos, Qt::Alignment align, const QString &text) const;
        // this function's prototype is confusing. It will CLEAR ALL contents on the
        // QGraphicsPixmapItem passed in and then start drawing.
        void paintText(QGraphicsPixmapItem *item, QRect pos, Qt::Alignment align, const QString &text) const;
        QPixmap paintTextToQPixmap(QSize size, Qt::Alignment align, const QString &text) const;
    };

    class AnchoredRect
    {
    public:
        QRect getTranslatedRect(QRect parentRect) const;
        QRect getTranslatedRect(QRect parentRect, QSize childSize) const;
        bool tryParse(const QVariant &value);

    protected:
        Qt::Alignment m_anchorChild;
        Qt::Alignment m_anchorParent;
        QPoint m_offset;
        QSize m_fixedSize;
        bool m_useFixedSize;
    };

    static const char *S_SKIN_KEY_DEFAULT;
    static const char *S_SKIN_KEY_DEFAULT_SECOND;
    bool load(const QString &layoutConfigFileName, const QString &imageConfigFileName,
        const QString &audioConfigFileName, const QString &animationConfigFileName,
        const QString &layoutOverlayFileName = QString());
    QPixmap getPixmap(const QString &key, const QString &arg = "", bool cache = false) const;
    QPixmap getPixmapFileName(const QString &key) const;
    QPixmap getPixmapFromFileName(const QString &fileName, bool cache = false) const;
    // Loads fileName, or the art this skin generates in its place; false if neither exists.
    bool loadPixmap(QPixmap &pixmap, const QString &fileName) const;
    // True when this skin draws fileName itself instead of reading it.
    bool generatesFile(const QString &fileName) const;
    // Cache key used by getPixmapFromFileName(fileName, true), and the file it reads.
    // Return an empty filename for @2x assets or missing files so the caller can use getPixmapFromFileName().
    QString pixmapFileCacheKey(const QString &fileName) const;
    QString plainPixmapFile(const QString &fileName) const;
    QStringList getAudioFileNames(const QString &key) const;
    QString getRandomAudioFileName(const QString &key) const;
    bool isImageKeyDefined(const QString &key) const;
    // Theme-pack slots (skins/theme-slots.json): enabled theme packs, then this skin's
    // image keys for the slot, then the slot's built-in file. Empty when the room draws
    // the slot itself (no file anywhere); getSlotPixmap() is then a null pixmap.
    QString getSlotFileName(const QString &slotId) const;
    QPixmap getSlotPixmap(const QString &slotId, bool cache = false) const;
    quint64 visualRevision() const { return m_visualRevision; }
    QStringList getAnimationFileNames() const;

    static QPixmap generateFallbackCardImage(const QString &cardName, const QSize &size = QSize(150, 210));
    static QString extractCardNameFromPath(const QString &filePath);
    static QString getCardDisplayName(const QString &cardObjectName);
    static void drawVerticalText(QPainter &painter, const QRect &rect, const QString &text, const QFont &font);

protected:
    virtual bool _loadLayoutConfig(const QVariant &config) = 0;
    virtual bool _loadImageConfig(const QVariant &config);
    virtual bool _loadAnimationConfig(const QVariant &config) = 0;
    QString _readConfig(const QVariant &dictionary, const QString &key,
        const QString &defaultValue = "") const;
    QString _readImageConfig(const QString &key, QRect &clipRegion, bool &clipping,
        QSize &newScale, bool &scaled,
        const QString &defaultValue = "") const;
    // The "generatedFiles" entry maps file paths (one %1 slot allowed) to generated art.
    QString _generatedFileUri(const QString &fileName) const;

    JsonObject _m_imageConfig;
    JsonObject _m_audioConfig;
    JsonObject _m_animationConfig;
    quint64 m_visualRevision = 0;
};

/*#include <QGraphicsProxyWidget>
class GraphicsWidgetHoverItem : public QGraphicsProxyWidget
{
    Q_OBJECT

public:
    explicit GraphicsWidgetHoverItem(QGraphicsItem *parent = 0);

protected:
    virtual void hoverEnterEvent(QGraphicsSceneHoverEvent *);
    virtual void hoverLeaveEvent(QGraphicsSceneHoverEvent *);

signals:
    void hover_enter();
    void hover_leave();
};*/

class QSanRoomSkin : public IQSanComponentSkin
{
public:
    struct RoomLayout
    {
        int m_scenePadding;
        int m_roleBoxHeight;
        int m_chatTextBoxHeight;
        int m_discardPileMinWidth;
        int m_discardPilePadding;
        double m_logBoxHeightPercentage;
        double m_chatBoxHeightPercentage;
        double m_infoPlaneWidthPercentage;
        double m_photoDashboardPadding;
        double m_photoRoomPadding;
        int m_photoHDistance;
        int m_photoVDistance;
        QSize m_minimumSceneSize;
        QSize m_maximumSceneSize;
        QSize m_minimumSceneSize10Player;
        QSize m_maximumSceneSize10Player;
    };

    struct PlayerCardContainerLayout
    {
        int m_normalHeight;
        QRect m_boundingRect;
        QRect m_focusFrameArea;
        QRect m_handCardArea;

        // equips
        QRect m_equipAreas[S_EQUIP_AREA_LENGTH];
        QRect m_equipImageArea;
        QRect m_equipSuitArea;
        QRect m_equipPointArea;
        QRect m_horseImageArea;
        QRect m_horseSuitArea;
        QRect m_horsePointArea;
        QSanShadowTextFont m_equipPointFontBlack;
        QSanShadowTextFont m_equipPointFontRed;

        // delayed trick area
        QRect m_delayedTrickFirstRegion;
        QPoint m_delayedTrickStep;

        AnchoredRect m_markTextArea;
        QPoint m_roleComboBoxPos;

        QPoint m_changePrimaryHeroSkinBtnPos;
        QPoint m_changeSecondaryHeroSkinBtnPos;

        // photo area
        QRect m_avatarArea;
        int m_avatarSize;
        QRect m_smallAvatarArea;
        int m_smallAvatarSize;
        int m_primaryAvatarSize;
        QRect m_circleArea;
        int m_circleImageSize;
        QRect m_avatarNameArea;
        QRect m_smallAvatarNameArea;
        QSanShadowTextFont m_avatarNameFont;
        QSanShadowTextFont m_smallAvatarNameFont;
        QRect m_kingdomIconArea;
        QRect m_kingdomMaskArea;
        QSanShadowTextFont m_handCardFont;
        QRect m_screenNameArea;
        QSanShadowTextFont m_screenNameFont;

        // progress bar and other controls
        bool m_isProgressBarHorizontal;
        AnchoredRect m_progressBarArea;
        QSize m_magatamaSize;
        QRect m_magatamaImageArea;
        bool m_magatamasHorizontal;
        bool m_magatamasBgVisible;
        QPoint m_magatamasAnchor;
        Qt::Alignment m_magatamasAlign;

        AnchoredRect m_phaseArea;

        // private pile (e.g. 7 stars, buqu)
        QPoint m_privatePileStartPos;
        QPoint m_privatePileStep;
        QSize m_privatePileButtonSize;

        // various icons
        QRect m_actionedIconRegion;
        QRect m_saveMeIconRegion;
        QRect m_chainedIconRegion;
        AnchoredRect m_deathIconRegion;
        QRect m_votesIconRegion;
        QColor m_drankMaskColor;
        QColor m_duanchangMaskColor;
        QColor m_deathEffectColor;

        QRect m_extraSkillArea;
        QSanShadowTextFont m_extraSkillFont;
        QRect m_extraSkillTextArea;
    };

    struct PhotoLayout : public PlayerCardContainerLayout
    {
        int m_normalWidth;
        QRect m_mainFrameArea;
        QRect m_cardMoveRegion;
        QRect m_onlineStatusArea;
        QSanShadowTextFont m_onlineStatusFont;
        QColor m_onlineStatusBgColor;
        QRect m_skillNameArea;
        QSanShadowTextFont m_skillNameFont;
    };

    struct DashboardLayout : public PlayerCardContainerLayout
    {
        int m_leftWidth, m_rightWidth;
        int m_floatingAreaHeight;
        QSize m_buttonSetSize;
        QRect m_confirmButtonArea;
        QRect m_cancelButtonArea;
        QRect m_discardButtonArea;
        QRect m_trustButtonArea;
        QSize m_skillButtonsSize[3];
        QRect m_skillTextArea[3];
        QRect m_skillTextAreaDown[3];
        QPoint m_equipBorderPos;
        QPoint m_equipSelectedOffset;
        int m_disperseWidth;
        QColor m_trustEffectColor;

        int m_skillDockLeftMargin;
        int m_skillDockRightMargin;
        int m_skillDockBottomMargin;
        QSanShadowTextFont m_skillTextFonts[3];
        QColor m_skillTextColors[QSanButton::S_NUM_BUTTON_STATES * QSanInvokeSkillButton::S_NUM_SKILL_TYPES];
        QColor m_skillTextShadowColors[QSanButton::S_NUM_BUTTON_STATES * QSanInvokeSkillButton::S_NUM_SKILL_TYPES];

        QSanShadowTextFont getSkillTextFont(QSanButton::ButtonState state,
            QSanInvokeSkillButton::SkillType type,
            QSanInvokeSkillButton::SkillButtonWidth width) const;
    };

    struct CommonLayout
    {
        CommonLayout()
            : m_cardCompactNameBackgroundColor(255, 250, 240, 255)
            , m_cardCompactNameTextColor(48, 48, 48, 255)
            , m_cardCompactNameBorderColor(160, 145, 120, 255)
            , m_cardCompactNameMaxWidth(36)
        {
        }

        // card related
        QColor m_cardCompactNameBackgroundColor;
        QColor m_cardCompactNameTextColor;
        QColor m_cardCompactNameBorderColor;
        int m_cardCompactNameMaxWidth;
        int m_cardNormalWidth;
        int m_cardNormalHeight;
        QRect m_cardMainArea;
        QRect m_cardSuitArea;
        QRect m_cardNumberArea;
        QRect m_cardYingbianArea;
        QRect m_cardFootnoteArea;
        QRect m_cardAvatarArea;
        QRect m_cardFrameArea;
        QSanShadowTextFont m_cardFootnoteFont;
        QSize m_promptInfoSize;
        QSanShadowTextFont m_promptInfoFont;
        QSanShadowTextFont m_hpFont[6];
        int m_hpExtraSpaceHolder;

        // dialogs
        // when # of generals <= switchIconSizeThreadshold
        QSize m_chooseGeneralBoxSparseIconSize;
        // when # of generals > switchIconSizeThreadshold
        QSize m_chooseGeneralBoxDenseIconSize;
        int m_chooseGeneralBoxSwitchIconSizeThreshold;
        int m_chooseGeneralBoxSwitchIconEachRow;
        int m_chooseGeneralBoxSwitchIconEachRowForTooManyGenerals;
        int m_chooseGeneralBoxNoIconThreshold;

        QSize m_bubbleChatBoxShowAreaSize;

        // avatar size
        QSize m_tinyAvatarSize;

        //PlayerCardBox
        QSanSimpleTextFont playerCardBoxPlaceNameText;

        //GraphicsBox
        QColor graphicsBoxBackgroundColor;
        QColor graphicsBoxBorderColor;
        QSanSimpleTextFont graphicsBoxTitleFont;

        //GuanxingBox
        QSanSimpleTextFont m_chooseGeneralBoxDestSeatFont;
    };

    enum GeneralIconSize
    {
        S_GENERAL_ICON_SIZE_TINY,
        S_GENERAL_ICON_SIZE_SMALL,
        S_GENERAL_ICON_SIZE_LARGE,
        S_GENERAL_ICON_SIZE_CARD,
        S_GENERAL_ICON_SIZE_PHOTO_SECONDARY,
        S_GENERAL_ICON_SIZE_DASHBOARD_SECONDARY,
        S_GENERAL_ICON_SIZE_PHOTO_PRIMARY,
        S_GENERAL_ICON_SIZE_DASHBOARD_PRIMARY,
        S_GENERAL_ICON_SIZE_KOF
    };

    const RoomLayout &getRoomLayout() const;
    const PhotoLayout &getPhotoLayout() const;
    const PhotoLayout &getPhotoLayoutSmall() const;
    const PhotoLayout &getPhotoLayoutBig() const;
    const CommonLayout &getCommonLayout() const;
    const DashboardLayout &getDashboardLayout() const;
    const DashboardLayout &getDashboardLayoutDouble() const;

    enum PhotoSizeType
    {
        PhotoSizeSmall = 0,
        PhotoSizeNormal = 1,
        PhotoSizeBig = 2
    };

    PhotoSizeType getPhotoSizeType(int width, int height) const;
    const PhotoLayout &getPhotoLayout(PhotoSizeType type) const;

    QString getButtonPixmapPath(const QString &groupName, const QString &buttonName, QSanButton::ButtonState state) const;
    QPixmap getButtonPixmap(const QString &groupName, const QString &buttonName, QSanButton::ButtonState state) const;
    // Generated (gen:button) art is drawn at cellSize. Returns a null pixmap for artwork files,
    // which keep their own size and shape.
    QPixmap getGeneratedButtonPixmap(const QString &groupName, const QString &buttonName,
        QSanButton::ButtonState state, const QSize &cellSize) const;
    QPixmap getSkillButtonPixmap(QSanButton::ButtonState state,
        QSanInvokeSkillButton::SkillType type,
        QSanInvokeSkillButton::SkillButtonWidth width) const;
    QPixmap getCardMainPixmap(const QString &cardName, bool cache = false) const;
    QPixmap getCardSuitPixmap(Card::Suit suit) const;
    QPixmap getCardNumberPixmap(int point, bool isBlack) const;
    QPixmap getCardJudgeIconPixmap(const QString &judgeName) const;
    QPixmap getCardFramePixmap(const QString &frameType) const;
    QPixmap getCardAvatarPixmap(const QString &generalName) const;
    QPixmap getGeneralPixmap(const QString &generalName, GeneralIconSize size) const;
    QPixmap getGeneralPixmapForPhoto(const QString &generalName, GeneralIconSize size, bool isDualGeneral) const;
    QString getPlayerAudioEffectPath(const QString &eventName, bool isMale, int index = -1) const;
    QString getPlayerAudioEffectPath(const QString &eventName, const QString &category, int index = -1) const;
    QString getPlayerAudioEffectPathWithGeneral(const QString &eventName, const QString &category, int index,
                                                 const QString &generalName, int skinIndex) const;
    QPixmap getProgressBarPixmap(int percentile) const;
    bool isHpShownAsNumber() const;

    // Animations
    QAbstractAnimation *createHuaShenAnimation(QPixmap &huashenAvatar, QPoint topLeft, QGraphicsItem *parent,
        QGraphicsItem *&huashenItemCreated) const;

    // static consts
    // main keys
    static const char *S_SKIN_KEY_DASHBOARD;
    static const char *S_SKIN_KEY_PHOTO;
    static const char *S_SKIN_KEY_COMMON;
    static const char *S_SKIN_KEY_ROOM;
    static const char *S_SKIN_KEY_TABLE_BG;

    // button
    static const char *S_SKIN_KEY_BUTTON;
    static const char *S_SKIN_KEY_DASHBOARD_BUTTON_SET_BG;
    static const char *S_SKIN_KEY_BUTTON_DASHBOARD_CONFIRM;
    static const char *S_SKIN_KEY_BUTTON_DASHBOARD_CANCEL;
    static const char *S_SKIN_KEY_BUTTON_DASHBOARD_DISCARD;
    static const char *S_SKIN_KEY_BUTTON_DASHBOARD_TRUST;
    static const char *S_SKIN_KEY_PLATTER;
    static const char *S_SKIN_KEY_BUTTON_SKILL;

    // player container
    static const char *S_SKIN_KEY_MAINFRAME;
    static const char *S_SKIN_KEY_LEFTFRAME;
    static const char *S_SKIN_KEY_RIGHTFRAME;
    static const char *S_SKIN_KEY_MIDDLEFRAME;
    static const char *S_SKIN_KEY_HANDCARDNUM;
    static const char *S_SKIN_KEY_FACETURNEDMASK;
    static const char *S_SKIN_KEY_DISABLE_SHOW_LOCK;
    static const char *S_SKIN_KEY_BLANK_GENERAL;
    static const char *S_SKIN_KEY_CHAIN;
    static const char *S_SKIN_KEY_PHASE;
    static const char *S_SKIN_KEY_SELECTED_FRAME;
    static const char *S_SKIN_KEY_FOCUS_FRAME;
    static const char *S_SKIN_KEY_SAVE_ME_ICON;
    static const char *S_SKIN_KEY_ACTIONED_ICON;
    static const char *S_SKIN_KEY_KINGDOM_ICON;
    static const char *S_SKIN_KEY_KINGDOM_COLOR_MASK;
    static const char *S_SKIN_KEY_DASHBOARD_KINGDOM_COLOR_MASK;
    static const char *S_SKIN_KEY_VOTES_NUMBER;
    static const char *S_SKIN_KEY_HAND_CARD_BACK;
    static const char *S_SKIN_KEY_HAND_CARD_SUIT;
    static const char *S_SKIN_KEY_HAND_CARD_YINGBIAN;
    static const char *S_SKIN_KEY_JUDGE_CARD_ICON;
    static const char *S_SKIN_KEY_HAND_CARD_MAIN_PHOTO;
    static const char *S_SKIN_KEY_HAND_CARD_NUMBER_BLACK;
    static const char *S_SKIN_KEY_HAND_CARD_NUMBER_RED;
    static const char *S_SKIN_KEY_HAND_CARD_FRAME;
    static const char *S_SKIN_KEY_PLAYER_GENERAL_ICON;
    static const char *S_SKIN_KEY_EXTRA_SKILL_BG;
    static const char *S_SKIN_KEY_MAGATAMAS_BG;
    static const char *S_SKIN_KEY_MAGATAMAS;
    static const char *S_SKIN_KEY_PLAYER_AUDIO_EFFECT;
    static const char *S_SKIN_KEY_SYSTEM_AUDIO_EFFECT;
    static const char *S_SKIN_KEY_EQUIP_ICON;
    static const char *S_SKIN_KEY_PROGRESS_BAR_IMAGE;
    static const char *S_SKIN_KEY_GENERAL_CIRCLE_IMAGE;
    static const char *S_SKIN_KEY_GENERAL_CIRCLE_MASK;
    static const char *S_SKIN_KEY_CHOOSE_GENERAL_BOX_DEST_SEAT;

    // Animations
    static const char *S_SKIN_KEY_ANIMATIONS;

protected:
    RoomLayout _m_roomLayout;
    PhotoLayout _m_photoLayout;
    PhotoLayout _m_photoLayoutSmall;
    PhotoLayout _m_photoLayoutBig;
    CommonLayout _m_commonLayout;
    DashboardLayout _m_dashboardLayout;
    DashboardLayout _m_dashboardLayoutDouble;
    virtual bool _loadLayoutConfig(const QVariant &layoutConfig);
    void _loadPhotoLayoutConfig(const JsonObject &playerConfig, PhotoLayout &layout);
    virtual bool _loadAnimationConfig(const QVariant &animationConfig);
};

class QSanSkinScheme
{
    // Why do we need another layer above room skin? Because we may add lobby, login interface
    // in the future; and we may need to assemble a set of different skins into a scheme.
public:
    bool load(const QVariant &configs);
    const QSanRoomSkin &getRoomSkin() const;

protected:
    QSanRoomSkin _m_roomSkin;
};

class QSanSkinFactory
{
public:
    static QSanSkinFactory &getInstance();
    static void destroyInstance();
    const QString &getCurrentSkinName() const;
    const QSanSkinScheme &getCurrentSkinScheme();
    bool switchSkin(QString skinName);
    // False when the image/ artwork is not installed; features that only show artwork turn off.
    static bool isArtworkInstalled();

    QString S_DEFAULT_SKIN_NAME;
    QString S_COMPACT_SKIN_NAME;
    QString S_TEXT_SKIN_NAME;

protected:
    QSanSkinFactory(const char *fileName);
    static QSanSkinFactory* _sm_singleton;
    QSanSkinScheme _sm_currentSkin;
    JsonObject _m_skinList;
    QString _m_skinName;
    bool _m_skinBigPicture = false;
};

#define G_ROOM_SKIN (QSanSkinFactory::getInstance().getCurrentSkinScheme().getRoomSkin())
#define G_DASHBOARD_LAYOUT (G_ROOM_SKIN.getDashboardLayout())
#define G_DASHBOARD_LAYOUT_DOUBLE (G_ROOM_SKIN.getDashboardLayoutDouble())
#define G_ROOM_LAYOUT (G_ROOM_SKIN.getRoomLayout())
#define G_PHOTO_LAYOUT (G_ROOM_SKIN.getPhotoLayout())
#define G_COMMON_LAYOUT (G_ROOM_SKIN.getCommonLayout())

#endif

