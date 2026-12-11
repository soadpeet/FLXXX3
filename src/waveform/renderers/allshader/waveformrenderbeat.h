#pragma once

#include <QColor>

#include "rendergraph/geometrynode.h"
#include "util/class.h"
#include "waveform/renderers/waveformrendererabstract.h"

class QDomNode;
class SkinContext;

namespace allshader {
class WaveformRenderBeat;
} // namespace allshader

class allshader::WaveformRenderBeat final
        : public QObject,
          public ::WaveformRendererAbstract,
          public rendergraph::GeometryNode {
    Q_OBJECT
  public:
    explicit WaveformRenderBeat(WaveformWidgetRenderer* waveformWidget,
            ::WaveformRendererAbstract::PositionSource type =
                    ::WaveformRendererAbstract::Play);

    // Pure virtual from WaveformRendererAbstract, not used
    void draw(QPainter* painter, QPaintEvent* event) override final;

    void setup(const QDomNode& node, const SkinContext& skinContext) override;

    // Virtuals for rendergraph::Node
    void preprocess() override;

  public slots:
#ifdef FLXXX3
    /// PREPARATION: thin lines over the whole height instead of the short ticks.
    void setFullLines(bool fullLines) {
        m_fullLines = fullLines;
    }
#endif
    void setColor(const QColor& color) {
        m_color = color;
    }

  private:
    QColor m_color;
#ifdef FLXXX3
    bool m_fullLines{false};
#endif
    bool m_isSlipRenderer;
#ifdef FLXXX3
    // Orange marks of every 4th beat (RX3 style), a child of this node.
    rendergraph::GeometryNode* m_pBarNode{nullptr};
#endif

    bool preprocessInner();

    DISALLOW_COPY_AND_ASSIGN(WaveformRenderBeat);
};
