#ifndef _INDICATOR_ITEM_H
#define _INDICATOR_ITEM_H

//#include "player.h"
class Player;

class IndicatorItem : public QGraphicsObject
{
    Q_OBJECT
    Q_PROPERTY(QPointF finish READ getFinish WRITE setFinish)

public:
    IndicatorItem(const QPointF &start, const QPointF &real_finish, Player *from);
    void doAnimation();

    QPointF getFinish() const;
    void setFinish(const QPointF &finish);

    virtual void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget);

    virtual QRectF boundingRect() const;

protected:
    // Thickness of art drawn along the line; 0 when the line is drawn in color.
    virtual qreal artHeight() const;
    // Turns the painter along the line and clips it to the part grown so far. Returns where
    // full-length art of the given height goes, or an empty rect while the line has no length.
    QRectF beginStrip(QPainter *painter, qreal height) const;

private:
    QPointF start, finish, real_finish;
    QColor color;
    qreal width;
    // Art from the "indicator-line" theme slot; null means the line is drawn in color.
    QPixmap linePixmap;
};

#endif

