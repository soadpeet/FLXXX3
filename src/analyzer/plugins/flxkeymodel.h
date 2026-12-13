#pragma once

// FLXXX3: the musical key of a track, found by two small neural networks.
//
//  - "own": trained on the keys of a techno library, listens to the chromagram of libkeyfinder
//    (16 parts of the track, 72 semitones each).
//  - "keysh": the network of Keysh 1.2.0 (code MIT, weights CC BY-NC-SA 4.0). Its weights are
//    not part of the repository; without the file only the own network is used.
//
// Plain C++ without Qt, so that it can be checked on its own against the Python originals.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace flxkey {

/// Probabilities of C major .. B major, C minor .. B minor.
using Keys = std::array<float, 24>;

/// The sound of the track, mono at 22050 Hz (at most 20 minutes are kept).
class Sound {
  public:
    explicit Sound(double sampleRate);
    void add(const float* pStereo, std::size_t frames);
    const std::vector<std::int16_t>& samples() const {
        return m_out;
    }

  private:
    double m_step;
    int m_half;
    double m_next = 0.0;         // position of the next output sample in the input
    std::int64_t m_start = 0;    // position of m_in[0] in the input
    std::vector<float> m_in;
    std::vector<float> m_table;
    std::vector<std::int16_t> m_out;
};

class KeyshModel {
  public:
    static std::unique_ptr<KeyshModel> load(const std::string& bytes);
    /// False when there is less than a second of sound.
    bool keys(const std::vector<std::int16_t>& sound, Keys* pKeys) const;

  private:
    std::vector<float> m_weights;
};

class OwnModel {
  public:
    static constexpr int kParts = 16;
    static constexpr int kTones = 72;
    static std::unique_ptr<OwnModel> load(const std::string& bytes);
    /// `chroma`: kParts * kTones values, the mean magnitudes of libkeyfinder.
    Keys keys(const std::vector<float>& chroma) const;

  private:
    int m_nets = 0;
    int m_hidden = 0;
    std::vector<float> m_weights;
};

} // namespace flxkey
