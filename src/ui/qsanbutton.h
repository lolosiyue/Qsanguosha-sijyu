#ifndef _QSAN_BUTTON_H
#define _QSAN_BUTTON_H
#include "clientplayer.h"

//#include "skill.h"
class Skill;
class ViewAsSkill;

class QSanButton : public QGraphicsObject
{
    Q_OBJECT

public:
    QSanButton(QGraphicsItem *parent);
    QSanButton(const QString &groupName, const QString &buttonName, QGraphicsItem *parent);
    enum ButtonState
    {
        S_STATE_UP, S_STATE_HOVER, S_STATE_DOWN,
        S_STATE_DISABLED, S_NUM_BUTTON_STATES
    };
    enum ButtonStyle
    {
        S_STYLE_PUSH, S_STYLE_TOGGLE
    };
    void setSize(QSize size);
    void setStyle(ButtonStyle style);
    void setState(ButtonState state);
    inline void setButtonName(QString buttonName)
    {
        _m_buttonName = buttonName;
    }
    inline QString getButtonName()
    {
        return _m_buttonName;
    }
    inline ButtonState getState() const
    {
        return _m_state;
    }
    inline ButtonStyle getStyle() const
    {
        return _m_style;
    }
    void setRect(QRect rect);
    // setRect for a button that owns a layout cell. Generated (text skin) art is a plain rectangle,
    // so it is redrawn to fill the cell exactly; disjoint cells then cannot overlap on screen.
    // Artwork files keep their own size and shape, exactly as with setRect.
    void setCellRect(const QRect &rect);
    // Optional rectangular native action face; keeps the same state and click signals.
    void setActionText(const QString &text);
    // Expands only the interactive envelope; the painted button and layout stay unchanged.
    void setTouchTargetMinimum(qreal minimumSize);
    virtual QRectF boundingRect() const;
    bool insideButton(QPointF pos) const;
    void setEnabled(bool enabled);
    bool isDown();
    bool isMouseInside() const;
    void redraw();
public slots:
    void click();

protected:
    virtual void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget);
    virtual void hoverEnterEvent(QGraphicsSceneHoverEvent *event);
    virtual void hoverLeaveEvent(QGraphicsSceneHoverEvent *event);
    virtual void hoverMoveEvent(QGraphicsSceneHoverEvent *event);
    virtual void mousePressEvent(QGraphicsSceneMouseEvent *event);
    virtual void mouseReleaseEvent(QGraphicsSceneMouseEvent *event);
    virtual void _onMouseClick(bool inside);
    ButtonState _m_state;
    ButtonStyle _m_style;
    QString _m_groupName;
    QString _m_buttonName;
    QRegion _m_mask;
    QSize _m_size;
    QString m_actionText;
    qreal _m_touchTargetPadding = 0.0;
    qreal _m_touchTargetMinimum = 0.0;
    // @todo: currently this is an extremely dirty hack. Refactor the button states to
    // get rid of it.
    bool _m_mouseEntered;
    QPixmap _m_bgPixmap[S_NUM_BUTTON_STATES];
private:
    void _init(const QSize &size);
    bool _isMouseInside(const QPointF &pos) const {
        return _m_touchTargetPadding > 0.0
            ? boundingRect().contains(pos)
            : _m_mask.contains(QPoint(pos.x(), pos.y()));
    }

signals:
    void clicked();
    void clicked_mouse_outside();
    void enable_changed();
};

class QSanSkillButton : public QSanButton
{
    Q_OBJECT
    friend class LocalResponseUiProbe;

public:
    enum SkillType
    {
        S_SKILL_ATTACHEDLORD, S_SKILL_PROACTIVE, S_SKILL_FREQUENT, S_SKILL_COMPULSORY,
        S_SKILL_AWAKEN, S_SKILL_ONEOFF_SPELL, S_SKILL_CHANGE, S_SKILL_ANYTIME, S_SKILL_ARRAY, S_NUM_SKILL_TYPES
    };

    inline static QString getSkillTypeString(SkillType type)
    {
        QString arg1;
        if (type == QSanSkillButton::S_SKILL_AWAKEN) arg1 = "awaken";
        else if (type == QSanSkillButton::S_SKILL_COMPULSORY) arg1 = "compulsory";
        else if (type == QSanSkillButton::S_SKILL_FREQUENT) arg1 = "frequent";
        else if (type == QSanSkillButton::S_SKILL_ONEOFF_SPELL) arg1 = "oneoff";
        else if (type == QSanSkillButton::S_SKILL_PROACTIVE) arg1 = "proactive";
        else if (type == QSanSkillButton::S_SKILL_ATTACHEDLORD) arg1 = "attachedlord";
        else if (type == QSanSkillButton::S_SKILL_CHANGE) arg1 = "change";
        else if (type == QSanSkillButton::S_SKILL_ANYTIME) arg1 = "anytime";
        else if (type == QSanSkillButton::S_SKILL_ARRAY) arg1 = "array";
        return arg1;
    }
    virtual void setSkill(const Skill *skill);
    void setPreshowEnabled(const QString &skillName, bool enabled, bool preshowed);
    void setPreshowState(bool preshowed);
    bool preshowEnabled() const { return _m_preshowEnabled; }
    void setDisplayName(const QString &name);
    inline virtual const Skill *getSkill() const
    {
        return _m_skill;
    }
    virtual void setEnabled(bool enabled);
    void setSkillValid(bool valid);
    bool isSkillValid() const { return _m_skillValid; }
    // Reloads the button art, e.g. after a theme override changed it mid-game.
    void refreshArt() { _repaint(); update(); }
    QSanSkillButton(QGraphicsItem *parent = nullptr);
    inline const ViewAsSkill *getViewAsSkill() const
    {
        return _m_viewAsSkill;
    }

protected:
    virtual void _setSkillType(SkillType type);
    virtual void _repaint() = 0;
    const ViewAsSkill *_parseViewAsSkill() const;
    SkillType _m_skillType;
    bool _m_emitActivateSignal;
    bool _m_emitDeactivateSignal;
    bool _m_canEnable;
    bool _m_canDisable;
    const Skill *_m_skill;
    const ViewAsSkill *_m_viewAsSkill;
    bool _m_skillValid;
    ButtonState _m_stateBeforeInvalidity;
    QString _m_displayName;
    bool _m_preshowEnabled;
    QString _m_preshowSkillName;
    ButtonStyle _m_savedStyle;
    ButtonState _m_savedState;
    bool _m_savedEmitActivateSignal;
    bool _m_savedEmitDeactivateSignal;
    bool _m_savedCanEnable;
    bool _m_savedCanDisable;

protected slots:
    void onMouseClick();

signals:
    void skill_activated(const Skill *);
    void skill_activated();
    void skill_deactivated(const Skill *);
    void skill_deactivated();
    void skill_preshow_toggled(const QString &, bool);
};

class QSanInvokeSkillButton : public QSanSkillButton
{
    Q_OBJECT

public:
    inline QSanInvokeSkillButton(QGraphicsItem *parent = nullptr) : QSanSkillButton(parent)
    {
        _m_enumWidth = S_WIDTH_NARROW;
    }
    enum SkillButtonWidth
    {
        S_WIDTH_WIDE, S_WIDTH_MED, S_WIDTH_NARROW, S_NUM_BUTTON_WIDTHS
    };
    inline void setButtonWidth(SkillButtonWidth width)
    {
        _m_enumWidth = width; _repaint();
    }
    inline SkillButtonWidth getButtonWidth()
    {
        return _m_enumWidth;
    }

protected:
    // this function does not update the button's bg and is therefore not exposed to outside
    // classes.
    virtual void _repaint();
    virtual void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget);
    SkillButtonWidth _m_enumWidth;
};

class QSanInvokeSkillDock : public QGraphicsObject
{
    Q_OBJECT

public:
    QSanInvokeSkillDock(QGraphicsItem *parent) : QGraphicsObject(parent)
    {
    _m_width = 0;
    }
    int width() const;
    int height() const;
    void setWidth(int width);
    inline void addSkillButton(QSanInvokeSkillButton *button)
    {
        prepareGeometryChange();
        _m_buttons.push_back(button);
    }
    inline void removeSkillButton(QSanInvokeSkillButton *button)
    {
        if (button == nullptr) return;
        prepareGeometryChange();
        _m_buttons.removeAll(button);
        disconnect(button);
    }
    // Any one who call the following functions are responsible for
    // destroying the buttons returned
    QSanSkillButton *addSkillButtonByName(const QString &skillName);
    inline QSanSkillButton *removeSkillButtonByName(const QString &skillName)
    {
        QSanInvokeSkillButton *button = getSkillButtonByName(skillName);
        if (button != nullptr) removeSkillButton(button);
        update();
        return button;
    }
    QSanInvokeSkillButton *getSkillButtonByName(const QString &skillName) const;
    void update();
    virtual QRectF boundingRect() const
    {
        return QRectF(0, -height(), width(), height());
    }
    inline QList<QSanInvokeSkillButton *> getAllSkillButtons()
    {
        return _m_buttons;
    }

protected:
    virtual void paint(QPainter *, const QStyleOptionGraphicsItem *, QWidget *)
    {
    }
    QList<QSanInvokeSkillButton *> _m_buttons;
    int _m_width;

signals:
    void skill_activated(const Skill *skill);
    void skill_deactivated(const Skill *skill);
};

#endif
