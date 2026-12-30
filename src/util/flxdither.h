#pragma once

#include <QtGlobal>

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

/// Triangular dither of +-1 of the last bit: rounding makes no distortion. Always the same
/// numbers, so the same change of the same file gives the same file.
class FlxDither {
  public:
    double next() {
        return uniform() - uniform();
    }

  private:
    double uniform() {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 7;
        m_state ^= m_state << 17;
        return static_cast<double>(m_state >> 11) * 0x1.0p-53;
    }
    quint64 m_state = 0x9E3779B97F4A7C15ULL;
};
