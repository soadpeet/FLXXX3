#include "qml/qmlwaveformoverview.h"

#include <cmath>

#include <algorithm>

#include "control/controlproxy.h"
#include "moc_qmlwaveformoverview.cpp"
#include "qmlconfigproxy.h"
#include "qmltrackproxy.h"
#include "track/cue.h"
#include "track/track.h"
#include "util/math.h"
#include "waveform/waveformwidgetfactory.h"

namespace {
constexpr double kDesiredChannelHeight = 255;
} // namespace

namespace mixxx {
namespace qml {

QmlWaveformOverview::QmlWaveformOverview(QQuickItem* parent)
        : QQuickPaintedItem(parent),
          m_group(),
          m_pTrack(nullptr),
          m_channels(ChannelFlag::BothChannels),
          m_renderer(Renderer::RGB),
          m_stereo(true),
          m_normalized(false),
          m_minuteMarkers(true),
          m_colorHigh(0xFF0000),
          m_colorMid(0x00FF00),
          m_colorLow(0x0000FF) {
}

void QmlWaveformOverview::componentComplete() {
    // Overview gain is shared with the scrolling waveform settings. The
    // legacy preferences page updates the QML config proxy explicitly, so
    // subscribe here to invalidate the painted item when that value changes.
    if (auto* pConfig = qobject_cast<QmlConfigProxy*>(QmlConfigProxyBase::s_pInstance)) {
        connect(pConfig,
                &QmlConfigProxy::waveformVisualGainAllChanged,
                this,
                &QmlWaveformOverview::slotWaveformUpdated,
                Qt::UniqueConnection);
        connect(pConfig,
                &QmlConfigProxy::waveformTypeChanged,
                this,
                &QmlWaveformOverview::slotWaveformUpdated,
                Qt::UniqueConnection);
    }
    QQuickPaintedItem::componentComplete();
}

void QmlWaveformOverview::setGroup(const QString& group) {
    if (m_group == group) {
        return;
    }

    m_group = group;
    m_pReplayGain.reset();
    m_pReplayGainEnabled.reset();
    m_pReplayGainBoost.reset();
    m_pReplayGainDefaultBoost.reset();

    if (!m_group.isEmpty()) {
        m_pReplayGain = std::make_unique<ControlProxy>(
                m_group, QStringLiteral("replaygain"), this);
        m_pReplayGainEnabled = std::make_unique<ControlProxy>(
                QStringLiteral("[ReplayGain]"), QStringLiteral("ReplayGainEnabled"), this);
        m_pReplayGainBoost = std::make_unique<ControlProxy>(
                QStringLiteral("[ReplayGain]"), QStringLiteral("ReplayGainBoost"), this);
        m_pReplayGainDefaultBoost = std::make_unique<ControlProxy>(
                QStringLiteral("[ReplayGain]"), QStringLiteral("DefaultBoost"), this);

        m_pReplayGain->connectValueChanged(this, &QmlWaveformOverview::slotWaveformUpdated);
        m_pReplayGainEnabled->connectValueChanged(this, &QmlWaveformOverview::slotWaveformUpdated);
        m_pReplayGainBoost->connectValueChanged(this, &QmlWaveformOverview::slotWaveformUpdated);
        m_pReplayGainDefaultBoost->connectValueChanged(
                this, &QmlWaveformOverview::slotWaveformUpdated);
    }

    emit groupChanged();
    update();
}

QmlTrackProxy* QmlWaveformOverview::getTrack() const {
    return m_pTrack.data();
}

void QmlWaveformOverview::setTrack(QmlTrackProxy* pTrack) {
    if (m_pTrack == pTrack) {
        return;
    }

    if (m_pTrackHold) {
        m_pTrackHold->disconnect(this);
    }

    m_pTrack = pTrack;
    m_pTrackHold = pTrack ? pTrack->internal() : TrackPointer();

    if (m_pTrackHold) {
        connect(m_pTrackHold.get(),
                &Track::waveformSummaryUpdated,
                this,
                &QmlWaveformOverview::slotWaveformUpdated);
    }
    emit trackChanged();
    slotWaveformUpdated();
}

QmlWaveformOverview::Channels QmlWaveformOverview::getChannels() const {
    return m_channels;
}

void QmlWaveformOverview::setChannels(QmlWaveformOverview::Channels channels) {
    if (m_channels == channels) {
        return;
    }

    m_channels = channels;
    emit channelsChanged(channels);
    update();
}

void QmlWaveformOverview::setRenderer(Renderer renderer) {
    if (m_renderer == renderer) {
        return;
    }
    m_renderer = renderer;
    emit rendererChanged(renderer);
    update();
}

void QmlWaveformOverview::setStereo(bool stereo) {
    if (m_stereo == stereo) {
        return;
    }
    m_stereo = stereo;
    emit stereoChanged();
    update();
}

void QmlWaveformOverview::setNormalized(bool normalized) {
    if (m_normalized == normalized) {
        return;
    }
    m_normalized = normalized;
    emit normalizedChanged();
    update();
}

void QmlWaveformOverview::setMinuteMarkers(bool minuteMarkers) {
    if (m_minuteMarkers == minuteMarkers) {
        return;
    }
    m_minuteMarkers = minuteMarkers;
    emit minuteMarkersChanged();
    update();
}

void QmlWaveformOverview::setShowCues(bool showCues) {
    if (m_showCues == showCues) {
        return;
    }
    m_showCues = showCues;
    emit showCuesChanged();
    update();
}

void QmlWaveformOverview::setAnalyzerProgress(double analyzerProgress) {
    if (m_analyzerProgress == analyzerProgress) {
        return;
    }

    m_analyzerProgress = analyzerProgress;
    emit analyzerProgressChanged();
    update();
}

void QmlWaveformOverview::slotWaveformUpdated() {
    update();
}


void QmlWaveformOverview::paint(QPainter* pPainter) {
    TrackPointer pTrack = m_pTrackHold;
    if (!pTrack) {
        return;
    }

    ConstWaveformPointer pWaveform = pTrack->getWaveformSummary();
    if (!pWaveform) {
        return;
    }

    const int dataSize = pWaveform->getDataSize();
    if (dataSize <= 0) {
        return;
    }

    const int waveformCompletion =
            std::clamp(pWaveform->getCompletion(), 0, dataSize) & ~1;
    if (waveformCompletion <= 0) {
        return;
    }

    const double desiredWidth = static_cast<double>(dataSize) / 2.0;
    double amplitudeScale = 1.0;
    if (m_normalized) {
        unsigned char peak = 0;
        for (int i = 0; i < waveformCompletion; ++i) {
            peak = std::max(peak, pWaveform->getAll(i));
        }
        if (peak > 0) {
            amplitudeScale = 255.0 / peak;
        }
    } else if (m_pReplayGainEnabled && m_pReplayGainBoost &&
            m_pReplayGainDefaultBoost && m_pReplayGain) {
        // Match the legacy overview's non-normalized scaling: apply the
        // track's ReplayGain (or its default boost before analysis) together
        // with the global visual gain used by scrolling waveforms.
        double trackGainRatio = 1.0;
        if (m_pReplayGainEnabled->toBool()) {
            const double replayGain = m_pReplayGain->get();
            trackGainRatio = replayGain == 0.0
                    ? m_pReplayGainDefaultBoost->get()
                    : replayGain * m_pReplayGainBoost->get();
        }
        const double visualGain = WaveformWidgetFactory::isCreated()
                ? WaveformWidgetFactory::instance()->getVisualGain(BandIndex::AllBand)
                : 1.0;
        amplitudeScale = std::max(0.0, trackGainRatio * visualGain);
    }

    pPainter->save();
    if (!m_stereo) {
#ifdef FLXXX3
        // FLXXX3: the lower part of the overview is kept free for the
        // minute markers below the waveform.
        const double waveHeight = m_minuteMarkers ? height() * 0.8 : height();
        // The cue symbols (size as in WaveformOverviewMarkerLayer.qml) sit half
        // above the waveform: the loudest columns end half a symbol below the top.
        const double symbolSize = m_minuteMarkers ? std::max(9.0, std::round(height() * 0.17)) : 0.0;
        const double drawHeight = std::max(1.0, waveHeight - symbolSize / 2.0);
#else
        const double waveHeight = height();
        const double drawHeight = waveHeight;
#endif
        pPainter->translate(0.0, waveHeight);
        pPainter->scale(width() / desiredWidth,
                -drawHeight / (2.0 * kDesiredChannelHeight) * amplitudeScale);
    } else {
        switch (static_cast<int>(m_channels)) {
        case static_cast<int>(ChannelFlag::LeftChannel):
            pPainter->translate(0.0, height());
            pPainter->scale(width() / desiredWidth,
                    height() / kDesiredChannelHeight * amplitudeScale);
            break;
        case static_cast<int>(ChannelFlag::RightChannel):
            pPainter->scale(width() / desiredWidth,
                    height() / kDesiredChannelHeight * amplitudeScale);
            break;
        default:
            pPainter->translate(0.0, height() / 2.0);
            pPainter->scale(width() / desiredWidth,
                    height() / (2.0 * kDesiredChannelHeight) * amplitudeScale);
            break;
        }
    }

#ifdef FLXXX3
    // 0 = BLUE (type Simple), 1 = RGB, 2 = 3BAND (type Filtered): as selected
    // for the scrolling waveform.
    int scheme = 1;
    if (auto* pConfig = qobject_cast<QmlConfigProxy*>(QmlConfigProxyBase::s_pInstance)) {
        const auto type = pConfig->waveformType();
        scheme = type == QmlWaveformDisplayType::Simple
                ? 0
                : (type == QmlWaveformDisplayType::Filtered ? 2 : 1);
    }
#endif
    for (int currentCompletion = 0;
            currentCompletion < waveformCompletion;
            currentCompletion += 2) {
#ifdef FLXXX3
        if (!m_stereo) {
            drawScheme(pPainter, pWaveform, currentCompletion, scheme);
            continue;
        }
#endif
        switch (m_renderer) {
        case Renderer::Filtered:
            drawFiltered(pPainter, m_channels, pWaveform, currentCompletion);
            break;
        case Renderer::HSV:
            drawHsv(pPainter, m_channels, pWaveform, currentCompletion);
            break;
        default:
            drawRgb(pPainter, m_channels, pWaveform, currentCompletion);
        }
    }
    pPainter->restore();

    if (m_minuteMarkers) {
        drawMinuteMarkers(pPainter, pTrack->getDuration());
    }
#ifdef FLXXX3
    if (m_showCues) {
        drawCues(pPainter, pTrack);
    }
#endif
}

#ifdef FLXXX3
// Hot cues (and saved loops) as squares in their colour at the top edge with a thin line down,
// memory cues as small red triangles at the top edge (like the Pioneer players and the scrolling
// waveform).
void QmlWaveformOverview::drawCues(QPainter* pPainter, const TrackPointer& pTrack) const {
    const double duration = pTrack->getDuration();
    const double sampleRate = pTrack->getSampleRate();
    if (!(duration > 0.0) || !(sampleRate > 0.0) || width() <= 0.0) {
        return;
    }
    const double size = std::max(6.0, std::round(height() * m_cueSize));
    pPainter->save();
    pPainter->setRenderHint(QPainter::Antialiasing, true);
    const QList<CuePointer> cues = pTrack->getCuePoints();
    // memory cues first: the hot cues lie over them
    for (int pass = 0; pass < 2; ++pass) {
        for (const CuePointer& pCue : cues) {
            const mixxx::CueType type = pCue->getType();
            if (type != mixxx::CueType::HotCue && type != mixxx::CueType::Loop) {
                continue;
            }
            const int index = pCue->getHotCue();
            if (index < 0) {
                continue;
            }
            const bool memory = index >= 16;
            if ((pass == 0) != memory) {
                continue;
            }
            const mixxx::audio::FramePos position = pCue->getPosition();
            if (!position.isValid()) {
                continue;
            }
            const double seconds = position.value() / sampleRate;
            const double x = std::clamp(seconds / duration, 0.0, 1.0) * width();
            // the symbol stays whole at the edges (a cue at the start of the track)
            const double symbolX = std::clamp(x, size / 2.0, std::max(size / 2.0, width() - size / 2.0));
            if (memory) {
                QPolygonF triangle;
                triangle << QPointF(symbolX - size / 2.0, 0.0) << QPointF(symbolX + size / 2.0, 0.0)
                         << QPointF(symbolX, size * 0.9);
                // black outline, like Rekordbox
                pPainter->setPen(QPen(Qt::black, 1.0));
                pPainter->setBrush(QColor(255, 50, 50));
                pPainter->drawPolygon(triangle);
            } else {
                const QColor color = QColor::fromRgb(pCue->getColor());
                QColor lineColor = color;
                lineColor.setAlpha(150);
                pPainter->setPen(QPen(lineColor, 1.0));
                pPainter->drawLine(QPointF(x, size), QPointF(x, height()));
                pPainter->setPen(Qt::NoPen);
                pPainter->setBrush(color);
                const QRectF box(symbolX - size / 2.0, 0.0, size, size);
                pPainter->drawRect(box);
                // the letter of the hot cue (A, B, ...) inside, always black
                QFont font = pPainter->font();
                font.setBold(true);
                font.setPixelSize(std::max(5, static_cast<int>(std::round(size * 0.78))));
                pPainter->setFont(font);
                pPainter->setPen(Qt::black);
                pPainter->drawText(box, Qt::AlignCenter, QString(QChar('A' + std::min(index, 25))));
            }
        }
    }
    pPainter->restore();
}
#endif

void QmlWaveformOverview::drawRgb(QPainter* pPainter,
        Channels channels,
        ConstWaveformPointer pWaveform,
        int completion) const {
    const double offsetX = completion / 2.0;

    if (!m_stereo) {
        const uint8_t leftValue = pWaveform->getAll(completion);
        const uint8_t rightValue = pWaveform->getAll(completion + 1);
        const QColor color = getRgbPenColor(
                static_cast<qreal>(pWaveform->getLow(completion)) +
                        pWaveform->getLow(completion + 1),
                static_cast<qreal>(pWaveform->getMid(completion)) +
                        pWaveform->getMid(completion + 1),
                static_cast<qreal>(pWaveform->getHigh(completion)) +
                        pWaveform->getHigh(completion + 1));
        if (color.isValid()) {
            pPainter->setPen(color);
            pPainter->drawLine(QPointF(offsetX, 0),
                    QPointF(offsetX, leftValue + rightValue));
        }
        return;
    }

    if (channels.testFlag(ChannelFlag::LeftChannel)) {
        // Draw left channel
        const QColor leftColor = getRgbPenColor(pWaveform, completion);
        if (leftColor.isValid()) {
            const uint8_t leftValue = pWaveform->getAll(completion);
            pPainter->setPen(leftColor);
            pPainter->drawLine(QPointF(offsetX, -leftValue), QPointF(offsetX, 0.0));
        }
    }

    if (channels.testFlag(ChannelFlag::RightChannel)) {
        // Draw right channel
        QColor rightColor = getRgbPenColor(pWaveform, completion + 1);
        if (rightColor.isValid()) {
            const uint8_t rightValue = pWaveform->getAll(completion + 1);
            pPainter->setPen(rightColor);
            pPainter->drawLine(QPointF(offsetX, 0.0), QPointF(offsetX, rightValue));
        }
    }
}

void QmlWaveformOverview::drawFiltered(QPainter* pPainter,
        Channels channels,
        ConstWaveformPointer pWaveform,
        int completion) const {
    const double offsetX = completion / 2.0;

    if (!m_stereo) {
        const uint8_t leftHigh = pWaveform->getHigh(completion);
        const uint8_t rightHigh = pWaveform->getHigh(completion + 1);
        const uint8_t leftMid = pWaveform->getMid(completion);
        const uint8_t rightMid = pWaveform->getMid(completion + 1);
        const uint8_t leftLow = pWaveform->getLow(completion);
        const uint8_t rightLow = pWaveform->getLow(completion + 1);
        pPainter->setPen(m_colorHigh);
        pPainter->drawLine(QPointF(offsetX, 0),
                QPointF(offsetX, 2 * (leftHigh + rightHigh)));
        pPainter->setPen(m_colorMid);
        pPainter->drawLine(QPointF(offsetX, 0),
                QPointF(offsetX, 1.5 * (leftMid + rightMid)));
        pPainter->setPen(m_colorLow);
        pPainter->drawLine(QPointF(offsetX, 0),
                QPointF(offsetX, leftLow + rightLow));
        return;
    }

    if (channels.testFlag(ChannelFlag::LeftChannel)) {
        const uint8_t leftHigh = pWaveform->getHigh(completion);
        pPainter->setPen(m_colorHigh);
        pPainter->drawLine(QPointF(offsetX, 2 * -leftHigh), QPointF(offsetX, 0.0));

        const uint8_t leftMid = pWaveform->getMid(completion);
        pPainter->setPen(m_colorMid);
        pPainter->drawLine(QPointF(offsetX, 1.5 * -leftMid), QPointF(offsetX, 0.0));

        const uint8_t leftLow = pWaveform->getLow(completion);
        pPainter->setPen(m_colorLow);
        pPainter->drawLine(QPointF(offsetX, -leftLow), QPointF(offsetX, 0.0));
    }

    if (channels.testFlag(ChannelFlag::RightChannel)) {
        const uint8_t rightHigh = pWaveform->getHigh(completion + 1);
        pPainter->setPen(m_colorHigh);
        pPainter->drawLine(QPointF(offsetX, 0), QPointF(offsetX, 2 * rightHigh));

        const uint8_t rightMid = pWaveform->getMid(completion + 1) * 2;
        pPainter->setPen(m_colorMid);
        pPainter->drawLine(QPointF(offsetX, 0), QPointF(offsetX, 1.5 * rightMid));

        const uint8_t rightLow = pWaveform->getLow(completion + 1);
        pPainter->setPen(m_colorLow);
        pPainter->drawLine(QPointF(offsetX, 0), QPointF(offsetX, rightLow));
    }
}

void QmlWaveformOverview::drawHsv(QPainter* pPainter,
        Channels channels,
        ConstWaveformPointer pWaveform,
        int completion) const {
    const double offsetX = completion / 2.0;
    float hue = 0;
    float saturation = 0;
    float value = 0;
    m_colorLow.getHsvF(&hue, &saturation, &value);
    const int leftAll = pWaveform->getAll(completion);
    const int rightAll = pWaveform->getAll(completion + 1);
    const int leftLow = pWaveform->getLow(completion);
    const int rightLow = pWaveform->getLow(completion + 1);
    const int leftHigh = pWaveform->getHigh(completion);
    const int rightHigh = pWaveform->getHigh(completion + 1);
    const int total = leftLow + rightLow + pWaveform->getMid(completion) +
            pWaveform->getMid(completion + 1) + leftHigh + rightHigh;
    if (total == 0) {
        return;
    }
    QColor color;
    color.setHsvF(hue,
            1.0f - static_cast<float>(leftHigh + rightHigh) / (1.2f * total),
            1.0f - static_cast<float>(leftLow + rightLow) / (1.2f * total));

    pPainter->setPen(color);
    if (!m_stereo) {
        pPainter->drawLine(QPointF(offsetX, 0), QPointF(offsetX, leftAll + rightAll));
    } else {
        if (channels.testFlag(ChannelFlag::LeftChannel)) {
            pPainter->drawLine(QPointF(offsetX, -leftAll), QPointF(offsetX, 0));
        }
        if (channels.testFlag(ChannelFlag::RightChannel)) {
            pPainter->drawLine(QPointF(offsetX, 0), QPointF(offsetX, rightAll));
        }
    }
}

void QmlWaveformOverview::drawMinuteMarkers(QPainter* pPainter, double duration) const {
    if (duration <= 60.0 || width() <= 0) {
        return;
    }
    pPainter->save();
#ifdef FLXXX3
    if (!m_stereo) {
        // Thick ticks in the strip below the waveform.
        const QColor markerColor(235, 235, 235, 230);
        const double stripTop = height() * 0.84;
        for (double seconds = 60.0; seconds < duration; seconds += 60.0) {
            const double x = width() * seconds / duration;
            pPainter->fillRect(QRectF(x - 1.5, stripTop, 3.0, height() - stripTop), markerColor);
        }
        pPainter->restore();
        return;
    }
#endif
    pPainter->setPen(QPen(QColor(245, 245, 245, 180), 1));
    const double markerHeight = height() * 0.08;
    for (double seconds = 60.0; seconds < duration; seconds += 60.0) {
        const double x = width() * seconds / duration;
        pPainter->drawLine(QPointF(x, 0), QPointF(x, markerHeight));
        if (m_stereo) {
            pPainter->drawLine(QPointF(x, height() - markerHeight),
                    QPointF(x, height()));
        }
    }
    pPainter->restore();
}

QColor QmlWaveformOverview::getRgbPenColor(
        ConstWaveformPointer pWaveform, int completion) const {
    // Retrieve "raw" LMH values from waveform
    return getRgbPenColor(
            pWaveform->getLow(completion),
            pWaveform->getMid(completion),
            pWaveform->getHigh(completion));
}

QColor QmlWaveformOverview::getRgbPenColor(
        qreal low, qreal mid, qreal high) const {
    // Do matrix multiplication
    qreal red = low * m_colorLow.redF() + mid * m_colorMid.redF() + high * m_colorHigh.redF();
    qreal green = low * m_colorLow.greenF() + mid * m_colorMid.greenF() +
            high * m_colorHigh.greenF();
    qreal blue = low * m_colorLow.blueF() + mid * m_colorMid.blueF() + high * m_colorHigh.blueF();

    // Normalize and draw
    qreal max = math_max3(red, green, blue);
    if (max > 0.0) {
        QColor color;
        color.setRgbF(
                static_cast<float>(red / max),
                static_cast<float>(green / max),
                static_cast<float>(blue / max));
        return color;
    }
    return QColor();
}

#ifdef FLXXX3
void QmlWaveformOverview::drawScheme(QPainter* pPainter,
        ConstWaveformPointer pWaveform,
        int completion,
        int scheme) const {
    // low / mid / high colours, identical to the scrolling waveform
    static const QColor kColors[3][3] = {
            {QColor(0x2a78c8), QColor(0x7cbcf0), QColor(0xd8ecff)},
            {QColor(0xff2d2d), QColor(0x2fe05a), QColor(0x2f7bff)},
            {QColor(0x1e5bff), QColor(0xa8672a), QColor(0xf6e8d2)},
    };

    const double offsetX = completion / 2.0;
    const double all = static_cast<double>(pWaveform->getAll(completion)) +
            pWaveform->getAll(completion + 1);
    const double band[3] = {
            static_cast<double>(pWaveform->getLow(completion)) + pWaveform->getLow(completion + 1),
            static_cast<double>(pWaveform->getMid(completion)) + pWaveform->getMid(completion + 1),
            static_cast<double>(pWaveform->getHigh(completion)) + pWaveform->getHigh(completion + 1)};
    const double strongest = std::max({band[0], band[1], band[2]});
    if (all <= 0.0 || strongest <= 0.0) {
        return;
    }
    const QColor* palette = kColors[scheme == 0 ? 0 : (scheme == 1 ? 1 : 2)];

    if (scheme == 2) {
        // 3BAND overview (RX3 style): the bands are stacked on the baseline,
        // blue (low) at the bottom, orange (mid) on top of it and white
        // (high) at the tip; together they are as high as the column.
        const double sum = band[0] + band[1] + band[2];
        const double lowHeight = all * band[0] / sum;
        const double midHeight = all * band[1] / sum;
        pPainter->setPen(QColor(0x1f64f0));
        pPainter->drawLine(QPointF(offsetX, 0), QPointF(offsetX, lowHeight));
        pPainter->setPen(QColor(0xffa21f));
        pPainter->drawLine(QPointF(offsetX, lowHeight), QPointF(offsetX, lowHeight + midHeight));
        pPainter->setPen(QColor(0xffffff));
        pPainter->drawLine(QPointF(offsetX, lowHeight + midHeight), QPointF(offsetX, all));
        return;
    }
    // BLUE / RGB: one colour per column, mixed from the three bands with
    // contrast (strong colours like in Rekordbox) and drawn as a gradient:
    // bright at the baseline, darker towards the tip (three segments).
    double red = 0;
    double green = 0;
    double blue = 0;
    for (int b = 0; b < 3; ++b) {
        const double w = std::pow(band[b] / strongest, 2.5);
        red += w * palette[b].redF();
        green += w * palette[b].greenF();
        blue += w * palette[b].blueF();
    }
    const double maxComponent = std::max({red, green, blue});
    if (maxComponent <= 0.0) {
        return;
    }
    red /= maxComponent;
    green /= maxComponent;
    blue /= maxComponent;
    static const double kShade[3] = {1.0, 0.72, 0.45};
    static const double kSplit[4] = {0.0, 0.4, 0.75, 1.0};
    for (int segment = 0; segment < 3; ++segment) {
        const double f = kShade[segment];
        pPainter->setPen(QColor::fromRgbF(red * f, green * f, blue * f));
        pPainter->drawLine(QPointF(offsetX, all * kSplit[segment]),
                QPointF(offsetX, all * kSplit[segment + 1]));
    }
    if (scheme == 0) {
        // BLUE: light rim on the tip of the column
        pPainter->setPen(QColor(0x9c, 0xc8, 0xf0));
        pPainter->drawLine(QPointF(offsetX, all * 0.94), QPointF(offsetX, all));
    }
}
#endif

} // namespace qml
} // namespace mixxx
