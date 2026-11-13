#ifndef _VIDEO_EMOTION_H
#define _VIDEO_EMOTION_H

#include <QGraphicsObject>
#include <QVideoSink>
#include <functional>
#include <memory>

class QMediaPlayer;
struct EmotionVideoFrames;

// FULL's clip for a seat emotion: <name>.mp4 or <name>.webm next to the emotion's frames
// in the "emotion" theme slot. Each item owns its own player and plays the clip once, so
// seats never share a decoder; it is deleted when the clip ends. If the clip fails before
// its first frame, the item runs the emotion's ordinary art instead and the clip is not
// tried again this session.
class EmotionVideoItem : public QGraphicsObject
{
    Q_OBJECT

public:
    // Starts the clip centred on parent, or returns null without creating anything when the
    // profile is not FULL, the emotion has no clip on disk, or the clip already failed.
    static EmotionVideoItem *play(QGraphicsItem *parent, const QString &emotion, std::function<void()> fallback);
    // The emotion's clip for the current theme; empty when there is none on disk.
    static QString clipFile(const QString &emotion);

    ~EmotionVideoItem() override;

    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

private:
    EmotionVideoItem(const QString &fileName, std::function<void()> fallback, QGraphicsItem *parent);

    void start();
    void showFrame();
    void fail(const QString &reason);
    void finish();

    QString m_fileName;
    std::function<void()> m_fallback;
    std::shared_ptr<EmotionVideoFrames> m_frames;
    QVideoSink m_sink;
    QMediaPlayer *m_player;
    QImage m_image;
    bool m_done = false;
};

#endif
