#ifndef _VIDEO_INDICATOR_LINE_H
#define _VIDEO_INDICATOR_LINE_H

#include "indicatoritem.h"

#include <QPointer>
#include <QVideoSink>
#include <memory>

class QMediaPlayer;
struct IndicatorVideoFrames;

// A decoded frame as an image no wider than maxWidth, for the decoder thread: it reads
// YUV420P/NV12 on the CPU and never calls QVideoFrame::toImage(). Null when the frame is
// in a format this cannot read without the GPU.
QImage videoFrameToImage(const QVideoFrame &frame, int maxWidth);

// The clip that FULL draws along indicator lines (theme slot "indicator-line-video").
// A room keeps one: an AOE card draws a line per target, and each still costs a single
// decoder. The decoder thread turns frames into small images, so the GUI thread only
// paints them; the clip plays while some line is on screen and pauses otherwise.
class IndicatorVideoSource : public QObject
{
    Q_OBJECT

public:
    // The clip for the current theme and skin; empty when there is none on disk.
    static QString clipFile();

    IndicatorVideoSource(const QString &fileName, QObject *parent);
    ~IndicatorVideoSource() override;

    QString fileName() const { return m_fileName; }
    // The clip could not be opened or decoded; lines keep to the plain line from then on.
    bool failed() const { return m_failed; }
    // The newest frame, or a null image until the first one arrives.
    QImage frame() const;

    // Every line using the clip holds it while alive.
    void acquire();
    void release();

private:
    void fail(const QString &reason);

    QString m_fileName;
    std::shared_ptr<IndicatorVideoFrames> m_frames;
    QVideoSink m_sink;
    QMediaPlayer *m_player;
    int m_users = 0;
    bool m_failed = false;
};

// An indicator line drawn with the clip. Until the first frame arrives, or after the clip
// fails, it is the ordinary line: the game never waits on the decoder.
class VideoIndicatorItem : public IndicatorItem
{
    Q_OBJECT

public:
    VideoIndicatorItem(const QPointF &start, const QPointF &real_finish, Player *from, IndicatorVideoSource *source);
    ~VideoIndicatorItem() override;

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

protected:
    qreal artHeight() const override;

private:
    QPointer<IndicatorVideoSource> m_source;
};

#endif
