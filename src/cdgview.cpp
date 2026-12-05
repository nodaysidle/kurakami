#include "cdgview.h"

#include <QFile>
#include <QPainter>

CdgView::CdgView(QQuickItem *parent) : QQuickPaintedItem(parent) {}

void CdgView::setSource(const QString &path) {
    if (path == m_source)
        return;
    m_source = path;
    m_decoder.reset();
    m_image = {};
    m_drawn = -1;
    if (!path.isEmpty()) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly))
            m_decoder = std::make_unique<CdgDecoder>(f.readAll());
        else
            qWarning("could not read %s", qPrintable(path));
    }
    emit sourceChanged();
    update();
}

void CdgView::setTime(double seconds) {
    if (seconds == m_time)
        return;
    m_time = seconds;
    emit timeChanged();
    if (!m_decoder)
        return;
    m_decoder->advance(std::max(0.0, seconds));
    if (m_decoder->dirty() || m_image.isNull()) {
        m_image = m_decoder->image();
        update();
    }
}

void CdgView::paint(QPainter *painter) {
    if (m_image.isNull())
        return;
    const QSizeF fit = QSizeF(m_image.size()).scaled(size(), Qt::KeepAspectRatio);
    const QRectF target((width() - fit.width()) / 2, (height() - fit.height()) / 2, fit.width(), fit.height());
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter->drawImage(target, m_image);
}
