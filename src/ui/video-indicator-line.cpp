#include "video-indicator-line.h"
#include "effects/effects-policy.h"
#include "runtime-paths.h"
#include "skin-bank.h"

#include <QFileInfo>
#include <QMediaPlayer>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QUrl>
#include <QVideoFrame>
#include <atomic>

namespace {

// Frames are shrunk to this width on the decoder thread; the line is never wider in practice.
const int MaxFrameWidth = 512;
// The clip is laid along the line at its own height, up to this many pixels.
const qreal MaxBandHeight = 64;

uchar clampByte(float value)
{
    return value <= 0 ? 0 : value >= 255 ? 255 : uchar(value + 0.5f);
}

// YUV420P / NV12 to RGB on the CPU. QVideoFrame::toImage() may convert through a
// thread-local QRhi whose setup waits on the GUI thread, so it is not used here.
QImage yuvToImage(const QVideoFrame &frame, bool nv12)
{
    const QVideoFrameFormat format = frame.surfaceFormat();
    float kr = 0.2126f, kb = 0.0722f;
    if (format.colorSpace() == QVideoFrameFormat::ColorSpace_BT601
        || (format.colorSpace() == QVideoFrameFormat::ColorSpace_Undefined && format.frameHeight() < 720)) {
        kr = 0.299f;
        kb = 0.114f;
    } else if (format.colorSpace() == QVideoFrameFormat::ColorSpace_BT2020) {
        kr = 0.2627f;
        kb = 0.0593f;
    }
    const float kg = 1 - kr - kb;
    const bool full = format.colorRange() == QVideoFrameFormat::ColorRange_Full;
    const float ys = full ? 1.0f : 255.0f / 219.0f;
    const float yo = full ? 0.0f : 16.0f;
    const float cs = full ? 1.0f : 255.0f / 224.0f;
    const float rv = 2 * (1 - kr) * cs;
    const float bu = 2 * (1 - kb) * cs;
    const float gu = -2 * kb * (1 - kb) / kg * cs;
    const float gv = -2 * kr * (1 - kr) / kg * cs;

    const int width = frame.width();
    const int height = frame.height();
    QImage image(width, height, QImage::Format_RGB32);
    for (int row = 0; row < height; ++row) {
        const uchar *luma = frame.bits(0) + qsizetype(row) * frame.bytesPerLine(0);
        const uchar *u = frame.bits(1) + qsizetype(row / 2) * frame.bytesPerLine(1);
        const uchar *v = nv12 ? u + 1 : frame.bits(2) + qsizetype(row / 2) * frame.bytesPerLine(2);
        QRgb *out = reinterpret_cast<QRgb *>(image.scanLine(row));
        for (int col = 0; col < width; ++col) {
            const int c = nv12 ? col / 2 * 2 : col / 2;
            const float y = ys * (luma[col] - yo);
            const float cb = u[c] - 128.0f;
            const float cr = v[c] - 128.0f;
            out[col] = qRgb(clampByte(y + rv * cr), clampByte(y + gu * cb + gv * cr), clampByte(y + bu * cb));
        }
    }
    return image;
}

// Null when the frame is in a format this cannot read without the GPU.
QImage frameToImage(const QVideoFrame &source)
{
    QVideoFrame frame(source);
    if (!frame.map(QVideoFrame::ReadOnly))
        return QImage();
    QImage image;
    const QVideoFrameFormat::PixelFormat format = frame.pixelFormat();
    if (format == QVideoFrameFormat::Format_YUV420P || format == QVideoFrameFormat::Format_NV12) {
        image = yuvToImage(frame, format == QVideoFrameFormat::Format_NV12);
    } else {
        const QImage::Format imageFormat = QVideoFrameFormat::imageFormatFromPixelFormat(format);
        if (imageFormat != QImage::Format_Invalid) {
            const QImage mapped(frame.bits(0), frame.width(), frame.height(), frame.bytesPerLine(0), imageFormat);
            // Copy out before unmap: converting to the format it already has would keep pointing into the frame.
            image = imageFormat == QImage::Format_ARGB32_Premultiplied
                ? mapped.copy() : mapped.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
    }
    frame.unmap();
    if (!image.isNull() && image.width() > MaxFrameWidth)
        image = image.scaledToWidth(MaxFrameWidth, Qt::SmoothTransformation);
    return image;
}

}

// The newest frame, passed from the decoder thread to the GUI thread.
struct IndicatorVideoFrames
{
    QMutex mutex;
    QImage image;
    // Set by the decoder thread on the first frame it cannot read, so it reports that once.
    std::atomic<bool> rejected{false};
};

QString IndicatorVideoSource::clipFile()
{
    const QString fileName = G_ROOM_SKIN.getSlotFileName(QStringLiteral("indicator-line-video"));
    if (fileName.isEmpty())
        return QString();
    const QString path = QSanRuntimePaths::assetPath(fileName);
    return QFileInfo(path).isFile() ? path : QString();
}

IndicatorVideoSource::IndicatorVideoSource(const QString &fileName, QObject *parent)
    : QObject(parent)
    , m_fileName(fileName)
    , m_frames(std::make_shared<IndicatorVideoFrames>())
    , m_player(new QMediaPlayer(this))
{
    G_EFFECTS.note(VisualEffectsPolicy::VideoObjectsCreated);
    // No audio output: the line is silent.
    m_player->setVideoSink(&m_sink);
    m_player->setLoops(QMediaPlayer::Infinite);
    // The decoder thread emits this; converting there keeps the GUI thread to painting.
    connect(&m_sink, &QVideoSink::videoFrameChanged, this,
        [this, frames = m_frames](const QVideoFrame &frame) {
            if (!frame.isValid())
                return;
            QImage image = frameToImage(frame);
            if (image.isNull()) {
                if (frames->rejected.exchange(true))
                    return;
                QMetaObject::invokeMethod(this, [this, format = frame.pixelFormat()]() {
                    fail(QStringLiteral("unsupported pixel format %1").arg(int(format)));
                }, Qt::QueuedConnection);
                return;
            }
            QMutexLocker lock(&frames->mutex);
            frames->image = std::move(image);
        }, Qt::DirectConnection);
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::InvalidMedia)
            fail(QStringLiteral("invalid media"));
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &message) {
        fail(message);
    });
    // Opening happens off the GUI thread; until then lines are drawn plain.
    m_player->setSource(QUrl::fromLocalFile(fileName));
}

IndicatorVideoSource::~IndicatorVideoSource()
{
    // Deleting the player joins its decoder threads, so no frame callback outlives
    // this source; ~QObject drops a fail call that is still queued.
    m_sink.disconnect(this);
    delete m_player;
}

QImage IndicatorVideoSource::frame() const
{
    if (m_failed)
        return QImage();
    QMutexLocker lock(&m_frames->mutex);
    return m_frames->image;
}

void IndicatorVideoSource::acquire()
{
    // Each burst of lines starts the clip over.
    if (m_users++ == 0 && !m_failed) {
        m_player->setPosition(0);
        m_player->play();
    }
}

void IndicatorVideoSource::release()
{
    if (m_users > 0 && --m_users == 0)
        m_player->pause();
}

// A broken clip reports both an error and invalid media; act on it once.
void IndicatorVideoSource::fail(const QString &reason)
{
    if (m_failed)
        return;
    m_failed = true;
    qWarning("[effects] indicator line video %s: %s; using the plain line",
             qPrintable(m_fileName), qPrintable(reason));
    m_player->pause();
}

VideoIndicatorItem::VideoIndicatorItem(const QPointF &start, const QPointF &real_finish, Player *from,
                                       IndicatorVideoSource *source)
    : IndicatorItem(start, real_finish, from)
    , m_source(source)
{
    m_source->acquire();
}

VideoIndicatorItem::~VideoIndicatorItem()
{
    if (m_source)
        m_source->release();
}

void VideoIndicatorItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    // The line's own animation repaints it every tick, which also picks up new frames.
    const QImage frame = m_source ? m_source->frame() : QImage();
    if (frame.isNull()) {
        IndicatorItem::paint(painter, option, widget);
        return;
    }
    painter->save();
    const QRectF target = beginStrip(painter, qMin<qreal>(frame.height(), MaxBandHeight));
    if (!target.isEmpty()) {
        // Clips are drawn additively: black is transparent, so art needs no alpha channel.
        painter->setCompositionMode(QPainter::CompositionMode_Plus);
        painter->drawImage(target, frame);
    }
    painter->restore();
}

qreal VideoIndicatorItem::artHeight() const
{
    // The first frame arrives after the line is placed; reserve the tallest band up front.
    return qMax(IndicatorItem::artHeight(), MaxBandHeight);
}
