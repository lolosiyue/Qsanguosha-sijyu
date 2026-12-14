#include "window.h"
#include "settings.h"
#include "button.h"
#include "skin-bank.h"
#include "effects/effects-policy.h"

Window::Window(const QString &title, const QSizeF &size, const QString &path)
    : titleColor(0x77, 0xc3, 0x79), size(size), keep_when_disappear(false)
{
    setFlags(ItemIsMovable);

    if (!path.isEmpty()) bg = new QPixmap(G_ROOM_SKIN.getPixmapFromFileName(path));
    else if(size.width() > size.height()) bg = new QPixmap(G_ROOM_SKIN.getPixmapFromFileName("image/system/tip.png"));
	else bg = new QPixmap(G_ROOM_SKIN.getPixmapFromFileName("image/system/about.png"));

    QImage bgimg = bg->toImage();
    outimg = new QImage(size.toSize(), QImage::Format_ARGB32);

    qreal pad = 10;

    int w = bgimg.width(), h = bgimg.height();
    int tw = outimg->width(), th = outimg->height();

    qreal xc = (w - 2 * pad) / (tw - 2 * pad), yc = (h - 2 * pad) / (th - 2 * pad);

    for (int i = 0; i < tw; i++) {
        for (int j = 0; j < th; j++) {
            int x = i, y = j;

            if (x >= pad && x <= (tw - pad))
                x = pad + (x - pad) * xc;
            else if (x >= (tw - pad))
                x = w - (tw - x);

            if (y >= pad && y <= (th - pad))
                y = pad + (y - pad) * yc;
            else if (y >= (th - pad))
                y = h - (th - y);

            QRgb rgb = bgimg.pixel(x, y);
            outimg->setPixel(i, j, rgb);
        }
    }

    scaleTransform = new QGraphicsScale(this);
    scaleTransform->setXScale(1.05);
    scaleTransform->setYScale(0.95);
    scaleTransform->setOrigin(QVector3D(boundingRect().width() / 2, boundingRect().height() / 2, 0));

    QList<QGraphicsTransform *> transforms;
    transforms << scaleTransform;
    setTransformations(transforms);

    setOpacity(0.0);

    titleItem = new QGraphicsTextItem(this);
    setTitle(title);
}

Window::~Window()
{
    delete bg;
    delete outimg;
}

void Window::addContent(const QString &content)
{
    QGraphicsTextItem *content_item = new QGraphicsTextItem(this);
    content_item->moveBy(15, 40);
    content_item->setHtml(content);
    content_item->setDefaultTextColor(Qt::white);
    content_item->setTextWidth(size.width() - 30);

    QFont font;
	font.setBold(true);
	font.setPointSize(10);
    content_item->setFont(font);
}

Button *Window::addCloseButton(const QString &label)
{
    Button *ok_button = new Button(label, 0.6);
    QFont font = UiConfig.TinyFont;
    font.setBold(true);
    ok_button->setFont(font);
    ok_button->setParentItem(this);

    qreal x = size.width() - ok_button->boundingRect().width() - 25;
    qreal y = size.height() - ok_button->boundingRect().height() - 25;
    ok_button->setPos(x, y);

    connect(ok_button, SIGNAL(clicked()), this, SLOT(disappear()));
    return ok_button;
}

void Window::shift(int pos_x, int pos_y)
{
    resetTransform();
    setTransform(QTransform::fromTranslate((pos_x-size.width())/1.5, (pos_y-size.height())/1.5), true);
}

void Window::keepWhenDisappear()
{
    keep_when_disappear = true;
}

QRectF Window::boundingRect() const
{
    return QRectF(QPointF(), size);
}

void Window::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    QRectF window_rect = boundingRect();

    painter->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter->drawImage(window_rect, *outimg);
}

void Window::appear()
{
    if (!G_EFFECTS.animationsEnabled()) {
        // Final state: fully expanded and opaque.
        G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
        scaleTransform->setXScale(1);
        scaleTransform->setYScale(1);
        setOpacity(1.0);
        return;
    }

    QPropertyAnimation *scale_x = new QPropertyAnimation(scaleTransform, "xScale");
    QPropertyAnimation *scale_y = new QPropertyAnimation(scaleTransform, "yScale");
    QPropertyAnimation *opacity = new QPropertyAnimation(this, "opacity");
    QParallelAnimationGroup *group = new QParallelAnimationGroup();

    scale_x->setEndValue(1);
    scale_y->setEndValue(1);
    opacity->setEndValue(1.0);
    scale_x->setDuration(G_EFFECTS.scaledDuration(scale_x->duration()));
    scale_y->setDuration(G_EFFECTS.scaledDuration(scale_y->duration()));
    opacity->setDuration(G_EFFECTS.scaledDuration(opacity->duration()));
    group->addAnimation(scale_x);
    group->addAnimation(scale_y);
    group->addAnimation(opacity);

    G_EFFECTS.note(VisualEffectsPolicy::AnimationsStarted);
    group->start(QAbstractAnimation::DeleteWhenStopped);
}

void Window::disappear()
{
    if (!G_EFFECTS.animationsEnabled()) {
        // Final state: fully transparent; besides keep_when_disappear, the window must also be torn down.
        // deleteLater must go through the event loop; never tear it down on the caller's stack.
        G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
        scaleTransform->setXScale(1.05);
        scaleTransform->setYScale(0.95);
        setOpacity(0.0);
        if (!keep_when_disappear)
            deleteLater();
        return;
    }

    QPropertyAnimation *scale_x = new QPropertyAnimation(scaleTransform, "xScale");
    QPropertyAnimation *scale_y = new QPropertyAnimation(scaleTransform, "yScale");
    QPropertyAnimation *opacity = new QPropertyAnimation(this, "opacity");
    QParallelAnimationGroup *group = new QParallelAnimationGroup();

    scale_x->setEndValue(1.05);
    scale_y->setEndValue(0.95);
    opacity->setEndValue(0.0);
    scale_x->setDuration(G_EFFECTS.scaledDuration(scale_x->duration()));
    scale_y->setDuration(G_EFFECTS.scaledDuration(scale_y->duration()));
    opacity->setDuration(G_EFFECTS.scaledDuration(opacity->duration()));
    group->addAnimation(scale_x);
    group->addAnimation(scale_y);
    group->addAnimation(opacity);

    G_EFFECTS.note(VisualEffectsPolicy::AnimationsStarted);
    group->start(QAbstractAnimation::DeleteWhenStopped);

    if (!keep_when_disappear)
        connect(group, SIGNAL(finished()), this, SLOT(deleteLater()));
}

void Window::setTitle(const QString &title)
{
    titleText = title;
    QString style;
    style.append("font-size:18pt; ");
    style.append(QString("color:%1; ").arg(titleColor.name()));
    style.append(QString("font-family: %1").arg(UiConfig.SmallFont.family()));

    titleItem->setHtml(QString("<h style=\"%1\">%2</h>").arg(style).arg(title));
    titleItem->setPos(size.width() / 2 - titleItem->boundingRect().width() / 2, 0);
}

void Window::setTitleColor(const QColor &color)
{
    titleColor = color;
    setTitle(titleText);
}
