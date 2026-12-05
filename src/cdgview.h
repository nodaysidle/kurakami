#pragma once

#include <QQuickPaintedItem>
#include <memory>

#include "cdg.h"

// A CD+G song's graphics, drawn at song time `time`, scaled to fit the item
// with the CD+G screen's own shape, pixels kept square and sharp.
class CdgView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(double time READ time WRITE setTime NOTIFY timeChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY sourceChanged)

public:
    explicit CdgView(QQuickItem *parent = nullptr);

    QString source() const { return m_source; }
    void setSource(const QString &path);
    double time() const { return m_time; }
    void setTime(double seconds);
    bool loaded() const { return m_decoder && !m_decoder->isEmpty(); }
    void paint(QPainter *painter) override;

signals:
    void sourceChanged();
    void timeChanged();

private:
    QString m_source;
    double m_time = 0;
    double m_drawn = -1;
    std::unique_ptr<CdgDecoder> m_decoder;
    QImage m_image;
};
