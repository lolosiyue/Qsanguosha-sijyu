#include "bubblechatbox.h"
#include "settings.h"
#include "skin-bank.h"
#include "effects/effects-policy.h"

static const int PixelsPerLine = 168;
static const int BoxMinWidth = 42;
static const int MaxLineCount = 2;
static const int ChatFaceWidth = 16;
static const int BoxLeftFrameWidth = 6;
static const int BoxRightFrameWidth = 10;
static const int BoxFrameHeight = 28;
static const int AnimationDuration = 500;

BubbleChatBox::BubbleChatBox(const QRect &area, QGraphicsItem *parent)
    : QGraphicsObject(parent), backgroundPixmap(G_ROOM_SKIN.getSlotPixmap(QStringLiteral("bubble-chat-bg"))),
    rect(backgroundPixmap.rect()), area(area), chatLabel(new BubbleChatLabel(this)),
    appearAndDisappear(new QPropertyAnimation(this, "opacity", this))
{
    chatLabel->setFont(UiConfig.UIFont);
    chatLabel->setWrapMode(QTextOption::WrapAnywhere);

    setFlag(ItemClipsChildrenToShape);
    setOpacity(0);

    connect(&timer, SIGNAL(timeout()), this, SLOT(clear()));

    appearAndDisappear->setStartValue(0);
    appearAndDisappear->setEndValue(1);
    appearAndDisappear->setDuration(G_EFFECTS.scaledDuration(AnimationDuration));
}

BubbleChatBox::~BubbleChatBox()
{
    timer.stop();
}

QRectF BubbleChatBox::boundingRect() const
{
    return rect;
}

void BubbleChatBox::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    painter->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter->drawPixmap(rect.toRect(), backgroundPixmap);
}

QPainterPath BubbleChatBox::shape() const
{
    const QPixmap scaledMask = backgroundPixmap.mask().scaled(rect.size().toSize());
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QRegion maskRegion(QBitmap::fromPixmap(scaledMask));
#else
    QRegion maskRegion = QRegion(QBitmap(scaledMask));
#endif
    QPainterPath path;
    path.addRegion(maskRegion);
    return path;
}

void BubbleChatBox::setText(const QString &text)
{
    chatLabel->setHtml(text);

    QString plainText = chatLabel->toPlainText();
    if (plainText.isEmpty()) return;

    QFontMetrics fontMetrics(chatLabel->font());
    int imageCount = text.count("</img>");
    int width = qAbs(fontMetrics.horizontalAdvance(plainText)) + imageCount * ChatFaceWidth;
    int lineCount = 1;
    if (width > PixelsPerLine) {
        lineCount = width / PixelsPerLine;
        if (lineCount >= MaxLineCount) {
            lineCount = MaxLineCount;
        } else if (width % PixelsPerLine != 0) {
            lineCount++;
        }

        width = PixelsPerLine;
    }

    int boxWidth = width + fontMetrics.maxWidth();
    if (boxWidth <= BoxMinWidth) {
        boxWidth = BoxMinWidth;
        chatLabel->setAlignment(Qt::AlignHCenter);
    } else {
        chatLabel->setAlignment(Qt::AlignLeft);
    }
    chatLabel->setTextWidth(boxWidth);

    QRectF oldRect = rect;

    int height=fontMetrics.lineSpacing() + fontMetrics.xHeight();
    rect.setSize(QSize(boxWidth + BoxRightFrameWidth, height * lineCount + BoxFrameHeight));

    chatLabel->setPos(QPointF(BoxLeftFrameWidth, rect.center().y() - (height * lineCount)
        + (lineCount - 1) * (height / 2)
        - (imageCount > 0 ? 1 : 0)));
    chatLabel->setBoundingRect(QRectF(0, 0, boxWidth, height * lineCount + (MaxLineCount - lineCount) * 1));

    updatePos();

    if (opacity() != 1) {
        appearAndDisappear->setDirection(QAbstractAnimation::Forward);
        appearAndDisappear->start();
    }

    if (oldRect.width() > rect.width()) {
        QRectF sceneRect = mapRectToScene(oldRect);
        scene()->update(sceneRect);
    } else {
        update();
    }

    timer.start(Config.BubbleChatBoxKeepTime);
}

void BubbleChatBox::setArea(const QRect &newArea, const QRectF &newBounds)
{
    area = newArea;
    bounds = newBounds;
    updatePos();
}

QVariant BubbleChatBox::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemSceneHasChanged && scene() && !scene()->items().contains(chatLabel))
        scene()->addItem(chatLabel);
    return QGraphicsItem::itemChange(change, value);
}

void BubbleChatBox::updatePos()
{
    const int xOffset = (area.width() - rect.width()) / 2;
    const int yOffset = (area.height() - rect.height()) / 2;
    qreal x = area.left() + xOffset;
    qreal y = area.top() + yOffset;
    // The box grows with its text, so a box centred on area can leave the window. Keep it inside bounds;
    // a box larger than bounds keeps its top-left corner in them.
    if (bounds.isValid()) {
        x = qMax(bounds.left(), qMin(x, bounds.right() - rect.width()));
        y = qMax(bounds.top(), qMin(y, bounds.bottom() - rect.height()));
    }
    setPos(QPointF(x, y));
}

void BubbleChatBox::clear()
{
    timer.stop();
    appearAndDisappear->setDirection(QAbstractAnimation::Backward);
    appearAndDisappear->start();
}

BubbleChatBox::BubbleChatLabel::BubbleChatLabel(QGraphicsItem *parent)
    : QGraphicsTextItem(parent), doc(document())
{
}

QRectF BubbleChatBox::BubbleChatLabel::boundingRect() const
{
    return rect;
}

void BubbleChatBox::BubbleChatLabel::setBoundingRect(const QRectF &newRect)
{
    rect = newRect;
}

void BubbleChatBox::BubbleChatLabel::setAlignment(Qt::Alignment alignment)
{
    QTextOption opt = doc->defaultTextOption();
    opt.setAlignment(alignment);
    doc->setDefaultTextOption(opt);
}

void BubbleChatBox::BubbleChatLabel::setWrapMode(QTextOption::WrapMode wrap)
{
    QTextOption option = doc->defaultTextOption();
    option.setWrapMode(wrap);
    doc->setDefaultTextOption(option);
}

