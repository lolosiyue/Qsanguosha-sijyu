#include "video-emotion.h"
#include "effects/effects-policy.h"
#include "runtime-paths.h"
#include "theme-pack.h"
#include "video-indicator-line.h"

#include <QFileInfo>
#include <QMediaPlayer>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>
#include <atomic>

namespace {

// Emotion art is at most about 320 px across; frames are shrunk to this on the decoder thread.
const int MaxFrameWidth = 320;
// Clips playing at once, over all seats; further emotions use their ordinary art.
const int MaxLiveClips = 4;
// A clip that has shown nothing by then has failed, and the seat gets its ordinary art.
const int FirstFrameTimeoutMs = 1000;
// Emotions are short; a longer clip is cut off here.
const int MaxClipMs = 5000;
// Like the frame animation, weapon emotions wait for the attack to land.
const int WeaponDelayMs = 600;

int g_liveClips = 0;

// Clips that failed are not opened again, so a broken file costs one attempt per session.
QSet<QString> &failedClips()
{
    static QSet<QString> files;
    return files;
}

}

// The newest frame, passed from the decoder thread to the GUI thread.
struct EmotionVideoFrames
{
    QMutex mutex;
    QImage image;
    // A repaint is already queued for the GUI thread.
    std::atomic<bool> pending{false};
    // Set by the decoder thread on the first frame it cannot read, so it reports that once.
    std::atomic<bool> rejected{false};

    bool decoded()
    {
        QMutexLocker lock(&mutex);
        return !image.isNull();
    }
};

QString EmotionVideoItem::clipFile(const QString &emotion)
{
    const ThemePacks::Slot *slot = ThemePacks::findSlot(QStringLiteral("emotion"));
    if (!slot || emotion.isEmpty())
        return QString();
    // Resolved like the emotion's single image <name>.png: a theme pack's copy first, then the default art.
    for (const char *suffix : {".mp4", ".webm"}) {
        const QString fileName = slot->defaultPath + emotion + QLatin1String(suffix);
        const QString themed = ThemePacks::overrideForFile(fileName);
        const QString path = themed.isEmpty() ? QSanRuntimePaths::assetPath(fileName) : themed;
        if (QFileInfo(path).isFile())
            return path;
    }
    return QString();
}

EmotionVideoItem *EmotionVideoItem::play(QGraphicsItem *parent, const QString &emotion, std::function<void()> fallback)
{
    if (!parent || !G_EFFECTS.effectVideoEnabled() || !G_EFFECTS.animationsEnabled() || g_liveClips >= MaxLiveClips)
        return nullptr;
    const QString fileName = clipFile(emotion);
    if (fileName.isEmpty() || failedClips().contains(fileName))
        return nullptr;

    EmotionVideoItem *item = new EmotionVideoItem(fileName, std::move(fallback), parent);
    item->setPos(parent->boundingRect().center());
    item->setZValue(22);
    if (emotion.contains(QLatin1String("weapon"))) {
        item->hide();
        QTimer::singleShot(WeaponDelayMs, item, [item]() {
            item->show();
            item->start();
        });
    } else {
        item->start();
    }
    return item;
}

EmotionVideoItem::EmotionVideoItem(const QString &fileName, std::function<void()> fallback, QGraphicsItem *parent)
    : QGraphicsObject(parent)
    , m_fileName(fileName)
    , m_fallback(std::move(fallback))
    , m_frames(std::make_shared<EmotionVideoFrames>())
    , m_player(new QMediaPlayer(this))
{
    ++g_liveClips;
    G_EFFECTS.note(VisualEffectsPolicy::VideoObjectsCreated);
    setAcceptedMouseButtons(Qt::NoButton);
    // No audio output: the clip is silent.
    m_player->setVideoSink(&m_sink);
    // The decoder thread emits this; converting there keeps the GUI thread to painting.
    connect(&m_sink, &QVideoSink::videoFrameChanged, this,
        [this, frames = m_frames](const QVideoFrame &frame) {
            if (!frame.isValid())
                return;
            QImage image = videoFrameToImage(frame, MaxFrameWidth);
            if (image.isNull()) {
                if (frames->rejected.exchange(true))
                    return;
                QMetaObject::invokeMethod(this, [this, format = frame.pixelFormat()]() {
                    fail(QStringLiteral("unsupported pixel format %1").arg(int(format)));
                }, Qt::QueuedConnection);
                return;
            }
            {
                QMutexLocker lock(&frames->mutex);
                frames->image = std::move(image);
            }
            // One repaint in flight at a time, however fast frames arrive.
            if (!frames->pending.exchange(true))
                QMetaObject::invokeMethod(this, [this]() { showFrame(); }, Qt::QueuedConnection);
        }, Qt::DirectConnection);
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::InvalidMedia)
            fail(QStringLiteral("invalid media"));
        else if (status == QMediaPlayer::EndOfMedia && !m_frames->decoded())
            fail(QStringLiteral("no video frames"));
        else if (status == QMediaPlayer::EndOfMedia)
            finish();
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &message) {
        fail(message);
    });
    // Opening happens off the GUI thread; until the first frame the item draws nothing.
    m_player->setSource(QUrl::fromLocalFile(fileName));
}

EmotionVideoItem::~EmotionVideoItem()
{
    --g_liveClips;
    // Deleting the player joins its decoder threads, so no frame callback outlives
    // this item; ~QObject drops calls that are still queued.
    m_sink.disconnect(this);
    delete m_player;
}

void EmotionVideoItem::start()
{
    m_player->play();
    QTimer::singleShot(FirstFrameTimeoutMs, this, [this]() {
        if (!m_frames->decoded())
            fail(QStringLiteral("no frame within %1 ms").arg(FirstFrameTimeoutMs));
    });
    QTimer::singleShot(MaxClipMs, this, [this]() { finish(); });
}

void EmotionVideoItem::showFrame()
{
    // Cleared first, so a frame arriving from here on queues another call.
    m_frames->pending = false;
    QImage image;
    {
        QMutexLocker lock(&m_frames->mutex);
        image = m_frames->image;
    }
    if (m_done || image.isNull())
        return;
    if (image.size() != m_image.size())
        prepareGeometryChange();
    m_image = image;
    update();
}

// A broken clip reports both an error and invalid media; act on it once.
void EmotionVideoItem::fail(const QString &reason)
{
    if (m_done)
        return;
    const bool seen = m_frames->decoded();
    if (!failedClips().contains(m_fileName)) {
        failedClips().insert(m_fileName);
        qWarning("[effects] emotion video %s: %s; using the emotion art",
                 qPrintable(m_fileName), qPrintable(reason));
    }
    const std::function<void()> fallback = std::move(m_fallback);
    finish();
    // Once part of the clip was on screen the emotion has been shown; do not show it twice.
    if (!seen && fallback)
        fallback();
}

void EmotionVideoItem::finish()
{
    if (m_done)
        return;
    m_done = true;
    hide();
    deleteLater();
}

QRectF EmotionVideoItem::boundingRect() const
{
    if (m_image.isNull())
        return QRectF();
    return QRectF(-m_image.width() / 2.0, -m_image.height() / 2.0, m_image.width(), m_image.height());
}

void EmotionVideoItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    if (m_image.isNull())
        return;
    painter->save();
    // Clips are drawn additively: black is transparent, so art needs no alpha channel.
    painter->setCompositionMode(QPainter::CompositionMode_Plus);
    painter->drawImage(boundingRect().topLeft(), m_image);
    painter->restore();
}
