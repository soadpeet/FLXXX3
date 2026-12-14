#include "waveform/renderers/allshader/waveformrenderbeat.h"

#include <QDomNode>
#include <algorithm>

#include "engine/engine.h"
#include "moc_waveformrenderbeat.cpp"
#include "rendergraph/geometry.h"
#include "rendergraph/material/unicolormaterial.h"
#include "rendergraph/vertexupdaters/vertexupdater.h"
#include "skin/legacy/skincontext.h"
#include "track/track.h"
#include "waveform/renderers/waveformwidgetrenderer.h"
#include "waveform/waveform.h"
#include "waveform/waveformwidgetfactory.h"
#include "widget/wskincolor.h"

using namespace rendergraph;

namespace allshader {

#ifdef FLXXX3
namespace {

/// Many files have a little silence (or faint noise) before the music starts. A constant
/// tempo grid goes on into it, so that up to three beats stood before the first bar line
/// without any music. Returns where the beats to draw start: a beat before the first bar line
/// only counts if it can be heard, compared with the bar that follows. A real upbeat
/// keeps its beats. Only the drawing is concerned, not the grid itself.
mixxx::audio::FramePos firstVisibleBeat(const mixxx::Beats& beats,
        const ConstWaveformPointer& pWaveform,
        mixxx::audio::FramePos startPosition) {
    constexpr int kBeatsPerBar = 4;
    // Of the loudest place in the following bar (-14 dB).
    constexpr double kAudibleRatio = 0.2;
    // The attack of the next beat can begin a little before its line.
    constexpr double kBeatPart = 0.85;
    if (!pWaveform || pWaveform->getAudioVisualRatio() <= 0.0) {
        return startPosition;
    }
    auto it = beats.iteratorFrom(startPosition);
    const int firstIndex = it - beats.cbegin();
    const int beatsBeforeBar = (kBeatsPerBar - firstIndex % kBeatsPerBar) % kBeatsPerBar;
    if (beatsBeforeBar == 0 || beatsBeforeBar >= kBeatsPerBar) {
        return startPosition;
    }
    const auto loudest = [&](double from, double to) {
        const double ratio = pWaveform->getAudioVisualRatio() / mixxx::kEngineChannelOutputCount;
        const int begin = std::max(0, static_cast<int>(from / ratio));
        const int end = std::min(static_cast<int>(to / ratio), pWaveform->getDataSize());
        int value = 0;
        for (int i = begin; i < end; ++i) {
            value = std::max({value,
                    static_cast<int>(pWaveform->getLow(i)),
                    static_cast<int>(pWaveform->getMid(i)),
                    static_cast<int>(pWaveform->getHigh(i))});
        }
        return value;
    };
    const double barStart = (*(it + beatsBeforeBar)).value();
    const double barEnd = (*(it + beatsBeforeBar + kBeatsPerBar)).value();
    const double ratio = pWaveform->getAudioVisualRatio() / mixxx::kEngineChannelOutputCount;
    if (pWaveform->getCompletion() < std::min(static_cast<int>(barEnd / ratio),
                pWaveform->getDataSize())) {
        return startPosition; // not analysed yet
    }
    const double audible = kAudibleRatio * loudest(barStart, barEnd);
    for (int i = 0; i < beatsBeforeBar; ++i, ++it) {
        const double begin = (*it).value();
        const double end = (*(it + 1)).value();
        if (loudest(begin, begin + (end - begin) * kBeatPart) > audible) {
            break;
        }
    }
    return *it - 1.0; // surely before the beat
}

} // namespace
#endif

WaveformRenderBeat::WaveformRenderBeat(WaveformWidgetRenderer* waveformWidget,
        ::WaveformRendererAbstract::PositionSource type)
        : ::WaveformRendererAbstract(waveformWidget),
          m_isSlipRenderer(type == ::WaveformRendererAbstract::Slip) {
    initForRectangles<UniColorMaterial>(0);
    setUsePreprocess(true);
#ifdef FLXXX3
    auto pBarNode = std::make_unique<GeometryNode>();
    m_pBarNode = pBarNode.get();
    m_pBarNode->initForRectangles<UniColorMaterial>(0);
    appendChildNode(std::move(pBarNode));
#endif
}

void WaveformRenderBeat::setup(const QDomNode& node, const SkinContext& skinContext) {
    m_color = QColor(skinContext.selectString(node, QStringLiteral("BeatColor")));
    m_color = WSkinColor::getCorrectColor(m_color).toRgb();
}

void WaveformRenderBeat::draw(QPainter* painter, QPaintEvent* event) {
    Q_UNUSED(painter);
    Q_UNUSED(event);
    DEBUG_ASSERT(false);
}

void WaveformRenderBeat::preprocess() {
    if (!preprocessInner()) {
        geometry().allocate(0);
        markDirtyGeometry();
#ifdef FLXXX3
        m_pBarNode->geometry().allocate(0);
        m_pBarNode->markDirtyGeometry();
#endif
    }
}

bool WaveformRenderBeat::preprocessInner() {
    const TrackPointer trackInfo = m_waveformRenderer->getTrackInfo();

    if (!trackInfo || (m_isSlipRenderer && !m_waveformRenderer->isSlipActive())) {
        return false;
    }

    const bool isStemTrack = trackInfo && trackInfo->hasStem() &&
            trackInfo->getWaveform() && trackInfo->getWaveform()->hasStem();
    const bool splitStemTracks = isStemTrack && WaveformWidgetFactory::isCreated() &&
            WaveformWidgetFactory::instance()->isStemSplitTracks();

    auto positionType = m_isSlipRenderer ? ::WaveformRendererAbstract::Slip
                                         : ::WaveformRendererAbstract::Play;

    mixxx::BeatsPointer trackBeats = trackInfo->getBeats();
    if (!trackBeats) {
        return false;
    }

#ifndef __SCENEGRAPH__
    int alpha = m_waveformRenderer->getBeatGridAlpha();
    if (alpha == 0) {
        return false;
    }
    m_color.setAlphaF(alpha / 100.0f);
#endif

    if (!m_color.alpha()) {
        // Don't render the beatgrid lines is there are fully transparent
        return false;
    }

    const float devicePixelRatio = m_waveformRenderer->getDevicePixelRatio();

    const double trackSamples = m_waveformRenderer->getTrackSamples();
    if (trackSamples <= 0.0) {
        return false;
    }

    const double firstDisplayedPosition =
            m_waveformRenderer->getFirstDisplayedPosition(positionType);
    const double lastDisplayedPosition =
            m_waveformRenderer->getLastDisplayedPosition(positionType);

    // The beat grid is only drawn inside the track: a constant tempo grid
    // extends infinitely before the start and behind the end.
    auto startPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            firstDisplayedPosition * trackSamples);
    auto endPosition = mixxx::audio::FramePos::fromEngineSamplePos(
            lastDisplayedPosition * trackSamples);

    if (!startPosition.isValid() || !endPosition.isValid()) {
        return false;
    }
    const auto trackEndPosition = mixxx::audio::FramePos::fromEngineSamplePos(trackSamples);
    // A grid whose first beat lies a few ms before the start of the track
    // (Rekordbox) still shows that beat.
    constexpr double kFirstBeatToleranceFrames = -3000.0;
    if (startPosition < mixxx::audio::FramePos(kFirstBeatToleranceFrames)) {
        startPosition = mixxx::audio::FramePos(kFirstBeatToleranceFrames);
    }
    if (endPosition > trackEndPosition) {
        endPosition = trackEndPosition;
    }
#ifdef FLXXX3
    // Only in the first seconds of the track; also when the start is scrolled out a little.
    constexpr double kLeadInSeconds = 4.0;
    if (startPosition.value() < kLeadInSeconds * trackBeats->getSampleRate().toDouble()) {
        startPosition = std::max(startPosition,
                firstVisibleBeat(*trackBeats,
                        trackInfo->getWaveform(),
                        mixxx::audio::FramePos(kFirstBeatToleranceFrames)));
    }
#endif
    if (startPosition > endPosition) {
        return false;
    }

    const float rendererBreadth = m_waveformRenderer->getBreadth();

    const int numVerticesPerLine = 6; // 2 triangles

    // Count the number of beats in the range to reserve space in the m_vertices vector.
    // Note that we could also use
    //   int numBearsInRange = trackBeats->numBeatsInRange(startPosition, endPosition);
    // for this, but there have been reports of that method failing with a DEBUG_ASSERT.
    int numBeatsInRange = 0;
#ifdef FLXXX3
    int numBarsInRange = 0;
#endif
#ifdef FLXXX3
    // Index of the first beat: computed once (the difference of two iterators
    // is not free), then counted up.
    const int firstBeatIndex = trackBeats->iteratorFrom(startPosition) - trackBeats->cbegin();
    int beatIndex = firstBeatIndex;
#endif
    for (auto it = trackBeats->iteratorFrom(startPosition);
            it != trackBeats->cend() && *it <= endPosition;
            ++it) {
        numBeatsInRange++;
#ifdef FLXXX3
        if (beatIndex++ % 4 == 0) {
            numBarsInRange++;
        }
#endif
    }

    [[maybe_unused]] const int numBoxesPerBeat = (m_isSlipRenderer && splitStemTracks)
            ? mixxx::kMaxSupportedStems
            : 1;
#ifdef FLXXX3
    // RX3 style: only short ticks at the top and at the bottom of the waveform.
    const int reserved = (numBeatsInRange - numBarsInRange) * numVerticesPerLine * 2;
    geometry().allocate(reserved);
    m_pBarNode->geometry().allocate(numBarsInRange * numVerticesPerLine * 2);
    VertexUpdater barVertexUpdater{m_pBarNode->geometry().vertexDataAs<Geometry::Point2D>()};
    // Orange, with the opacity of the grey ticks (ADVANCED SETTINGS).
    QColor barColor(255, 122, 26);
    barColor.setAlphaF(m_color.alphaF());
    // Every 4th beat (the bar) is drawn orange: 120% as high as the grey ticks, 30% wider.
    const float tickHeight = std::max(3.f, rendererBreadth * 0.05f);
    const float barTickHeight = tickHeight * 1.2f;
    const float barHalfWidth = 1.3f;
#else
    const int reserved = numBeatsInRange * numVerticesPerLine * numBoxesPerBeat;
    geometry().allocate(reserved);
#endif

    VertexUpdater vertexUpdater{geometry().vertexDataAs<Geometry::Point2D>()};

    [[maybe_unused]] const float boxBreadth = splitStemTracks
            ? rendererBreadth / static_cast<float>(mixxx::kMaxSupportedStems)
            : rendererBreadth;

#ifdef FLXXX3
    beatIndex = firstBeatIndex;
#endif
    for (auto it = trackBeats->iteratorFrom(startPosition);
            it != trackBeats->cend() && *it <= endPosition;
            ++it) {
        double beatPosition = it->toEngineSamplePos();
        double xBeatPoint =
                m_waveformRenderer->transformSamplePositionInRendererWorld(
                        beatPosition, positionType);

        xBeatPoint = qRound(xBeatPoint * devicePixelRatio) / devicePixelRatio;

        const float x1 = static_cast<float>(xBeatPoint);
        const float x2 = x1 + 1.f;

#ifdef FLXXX3
        if (m_fullLines) {
            // Thin lines over the whole height (one rectangle where the ticks take two; the
            // second one is drawn empty so the vertex counts stay as reserved).
            if (beatIndex++ % 4 == 0) {
                barVertexUpdater.addRectangle({x1 - 0.25f, 0.f}, {x1 + 1.25f, rendererBreadth});
                barVertexUpdater.addRectangle({x1, 0.f}, {x1, 0.f});
            } else {
                vertexUpdater.addRectangle({x1, 0.f}, {x1 + 1.f, rendererBreadth});
                vertexUpdater.addRectangle({x1, 0.f}, {x1, 0.f});
            }
        } else if (beatIndex++ % 4 == 0) {
            barVertexUpdater.addRectangle({x1 + 0.5f - barHalfWidth, 0.f}, {x1 + 0.5f + barHalfWidth, barTickHeight});
            barVertexUpdater.addRectangle({x1 + 0.5f - barHalfWidth, rendererBreadth - barTickHeight},
                    {x1 + 0.5f + barHalfWidth, rendererBreadth});
        } else {
            vertexUpdater.addRectangle({x1 - 0.5f, 0.f}, {x2 + 0.5f, tickHeight});
            vertexUpdater.addRectangle({x1 - 0.5f, rendererBreadth - tickHeight},
                    {x2 + 0.5f, rendererBreadth});
        }
#else
        if (m_isSlipRenderer && splitStemTracks) {
            for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; ++stemIdx) {
                const float posy1 = stemIdx * boxBreadth;
                const float posy2 = posy1 + boxBreadth / 2.f;
                vertexUpdater.addRectangle({x1, posy1}, {x2, posy2});
            }
        } else {
            vertexUpdater.addRectangle({x1, 0.f},
                    {x2, m_isSlipRenderer ? rendererBreadth / 2 : rendererBreadth});
        }
#endif
    }
    markDirtyGeometry();
#ifdef FLXXX3
    m_pBarNode->markDirtyGeometry();
#endif

    DEBUG_ASSERT(reserved == vertexUpdater.index());

    material().setUniform(1, m_color);
    markDirtyMaterial();
#ifdef FLXXX3
    m_pBarNode->material().setUniform(1, barColor);
    m_pBarNode->markDirtyMaterial();
#endif

    return true;
}

} // namespace allshader
