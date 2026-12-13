#include "analyzer/plugins/flxkeymodel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace flxkey {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 22050;
constexpr int kHop = 4096;
constexpr int kBins = 144;
constexpr int kBinsPerOctave = 24;
constexpr double kLowest = 41.2;
constexpr std::size_t kMaxSamples = static_cast<std::size_t>(kRate) * 60 * 20;
// Positions of the filter between two input samples.
constexpr int kFine = 256;

Keys softmax(const float* p, float scale) {
    Keys out;
    const float top = *std::max_element(p, p + 24);
    float sum = 0.0f;
    for (int i = 0; i < 24; ++i) {
        out[i] = std::exp((p[i] - top) * scale);
        sum += out[i];
    }
    for (float& value : out) {
        value /= sum;
    }
    return out;
}

bool readFloats(const std::string& bytes,
        std::size_t offset,
        std::size_t count,
        std::vector<float>* pOut) {
    if (bytes.size() != offset + count * sizeof(float)) {
        return false;
    }
    pOut->resize(count);
    std::memcpy(pOut->data(), bytes.data() + offset, count * sizeof(float));
    return true;
}

// ---- constant-Q spectrogram, like librosa.cqt() ----

struct Filter {
    int from; // first sample, relative to the middle
    std::vector<float> re;
    std::vector<float> im;
};

const std::vector<Filter>& filters() {
    static const std::vector<Filter> list = [] {
        std::vector<Filter> result;
        const double r = std::pow(2.0, 1.0 / kBinsPerOctave);
        const double alpha = (r * r - 1) / (r * r + 1);
        for (int bin = 0; bin < kBins; ++bin) {
            const double frequency = kLowest * std::pow(2.0, bin / double(kBinsPerOctave));
            const double length = kRate / (frequency * alpha);
            const int from = static_cast<int>(std::floor(-length / 2));
            const int to = static_cast<int>(std::floor(length / 2));
            const int n = to - from;
            const int windowed = std::min(n, static_cast<int>(std::floor(length)));
            Filter filter;
            filter.from = from;
            filter.re.assign(n, 0.0f);
            filter.im.assign(n, 0.0f);
            double sum = 0.0;
            for (int i = 0; i < windowed; ++i) {
                sum += 0.5 - 0.5 * std::cos(2 * kPi * i / windowed);
            }
            const double scale = std::sqrt(length) / sum;
            for (int i = 0; i < windowed; ++i) {
                const double w = scale * (0.5 - 0.5 * std::cos(2 * kPi * i / windowed));
                const double phase = 2 * kPi * frequency * (from + i) / kRate;
                filter.re[i] = static_cast<float>(w * std::cos(phase));
                filter.im[i] = static_cast<float>(w * std::sin(phase));
            }
            result.push_back(std::move(filter));
        }
        return result;
    }();
    return list;
}

// Eight sums side by side: the compiler can use vector instructions for them.
float dot(const float* a, const float* b, int n) {
    float s[8] = {};
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        for (int k = 0; k < 8; ++k) {
            s[k] += a[i + k] * b[i + k];
        }
    }
    float sum = 0.0f;
    for (; i < n; ++i) {
        sum += a[i] * b[i];
    }
    for (float value : s) {
        sum += value;
    }
    return sum;
}

// Appends the columns of one excerpt to `pRows` (one list per bin).
void addSpectrogram(const std::int16_t* pSound, std::size_t length, std::vector<std::vector<float>>* pRows) {
    const auto& list = filters();
    const std::size_t room = static_cast<std::size_t>(-list.front().from) + 1;
    std::vector<float> x(length + 2 * room, 0.0f);
    for (std::size_t i = 0; i < length; ++i) {
        x[room + i] = pSound[i] * (1.0f / 32767.0f);
    }
    const std::size_t columns = 1 + length / kHop;
    for (int bin = 0; bin < kBins; ++bin) {
        const Filter& filter = list[bin];
        const int n = static_cast<int>(filter.re.size());
        for (std::size_t column = 0; column < columns; ++column) {
            const float* p = x.data() + room + column * kHop + filter.from;
            const float re = dot(p, filter.re.data(), n);
            const float im = dot(p, filter.im.data(), n);
            (*pRows)[bin].push_back(std::log1p(std::sqrt(re * re + im * im)));
        }
    }
}

// ---- the layers of Keysh; data in the order [channel][row][time] ----

struct Map {
    int channels, rows, times;
    std::vector<float> v;
    Map(int c, int r, int t)
            : channels(c),
              rows(r),
              times(t),
              v(static_cast<std::size_t>(c) * r * t, 0.0f) {
    }
    float* row(int c, int r) {
        return v.data() + (static_cast<std::size_t>(c) * rows + r) * times;
    }
    const float* row(int c, int r) const {
        return v.data() + (static_cast<std::size_t>(c) * rows + r) * times;
    }
};

class Weights {
  public:
    explicit Weights(const float* p)
            : m_p(p) {
    }
    const float* take(std::size_t n) {
        const float* p = m_p;
        m_p += n;
        return p;
    }

  private:
    const float* m_p;
};

// Convolution, normalisation in 4 groups, ELU. `circular`: the 12 rows are the notes, the
// filter (12 rows high) goes around; otherwise zeros outside.
Map layer(const Map& in, int channels, int height, int width, bool circular, Weights* pWeights) {
    const float* pW = pWeights->take(static_cast<std::size_t>(channels) * in.channels * height * width);
    const float* pBias = pWeights->take(channels);
    const float* pScale = pWeights->take(channels);
    const float* pShift = pWeights->take(channels);
    Map out(channels, in.rows, in.times);
    const int up = circular ? 0 : height / 2;
    const int left = width / 2;
    for (int c = 0; c < channels; ++c) {
        for (int r = 0; r < in.rows; ++r) {
            float* pOut = out.row(c, r);
            std::fill(pOut, pOut + in.times, pBias[c]);
            for (int d = 0; d < in.channels; ++d) {
                for (int h = 0; h < height; ++h) {
                    int from = r + h - up;
                    if (circular) {
                        from %= in.rows;
                    } else if (from < 0 || from >= in.rows) {
                        continue;
                    }
                    const float* pIn = in.row(d, from);
                    const float* w = pW + ((static_cast<std::size_t>(c) * in.channels + d) * height + h) * width;
                    for (int k = 0; k < width; ++k) {
                        const int shift = k - left;
                        const int t0 = std::max(0, -shift);
                        const int t1 = std::min(in.times, in.times - shift);
                        const float weight = w[k];
                        const float* pFrom = pIn + shift;
                        for (int t = t0; t < t1; ++t) {
                            pOut[t] += weight * pFrom[t];
                        }
                    }
                }
            }
        }
    }
    const int group = channels / 4;
    const std::size_t size = static_cast<std::size_t>(group) * out.rows * out.times;
    for (int g = 0; g < 4; ++g) {
        float* p = out.row(g * group, 0);
        double sum = 0.0;
        for (std::size_t i = 0; i < size; ++i) {
            sum += p[i];
        }
        const double mean = sum / size;
        double squares = 0.0;
        for (std::size_t i = 0; i < size; ++i) {
            squares += (p[i] - mean) * (p[i] - mean);
        }
        const float factor = static_cast<float>(1.0 / std::sqrt(squares / size + 1e-5));
        for (int c = g * group; c < (g + 1) * group; ++c) {
            float* q = out.row(c, 0);
            const std::size_t n = static_cast<std::size_t>(out.rows) * out.times;
            for (std::size_t i = 0; i < n; ++i) {
                const float value = (q[i] - static_cast<float>(mean)) * factor * pScale[c] + pShift[c];
                q[i] = value < 0 ? std::exp(value) - 1.0f : value;
            }
        }
    }
    return out;
}

constexpr std::size_t layerSize(int in, int out, int height, int width) {
    return static_cast<std::size_t>(in) * out * height * width + 3 * static_cast<std::size_t>(out);
}
constexpr std::size_t kKeyshSize = layerSize(1, 16, 5, 5) + layerSize(16, 24, 3, 3) +
        layerSize(24, 24, 3, 3) + 3 * 72 + layerSize(72, 36, 1, 1) + 2 * layerSize(36, 36, 12, 3) +
        64 * 36 * 12 + 64 + 2 * 64 + 2;
constexpr float kKeyshTemperature = 0.9f;
constexpr char kKeyshMagic[] = "FLXKSH01";
constexpr char kOwnMagic[] = "FLXOWN01";
constexpr std::size_t kMagicSize = 8;

} // namespace

// ============================== the sound ==============================

Sound::Sound(double sampleRate)
        : m_step(sampleRate / kRate) {
    // Only what is below 3 kHz is listened to, so a short filter is enough.
    const double cutoff = 0.5 / std::max(1.0, m_step); // in cycles per input sample
    m_half = static_cast<int>(std::ceil(8.0 * std::max(1.0, m_step)));
    // One filter for each of the kFine positions between two input samples.
    const int taps = 2 * m_half;
    m_table.resize(static_cast<std::size_t>(kFine) * taps);
    for (int fine = 0; fine < kFine; ++fine) {
        for (int i = 0; i < taps; ++i) {
            const double t = i - m_half + 1 - (fine + 0.5) / kFine;
            const double a = 2 * kPi * cutoff * t;
            const double window = std::abs(t) < m_half ? 0.5 + 0.5 * std::cos(kPi * t / m_half) : 0.0;
            m_table[static_cast<std::size_t>(fine) * taps + i] = static_cast<float>(
                    window * 2 * cutoff * (std::abs(a) < 1e-9 ? 1.0 : std::sin(a) / a));
        }
    }
    m_in.assign(m_half, 0.0f);
    m_start = -m_half;
}

void Sound::add(const float* pStereo, std::size_t frames) {
    if (m_out.size() >= kMaxSamples) {
        return;
    }
    for (std::size_t i = 0; i < frames; ++i) {
        m_in.push_back(0.5f * (pStereo[2 * i] + pStereo[2 * i + 1]));
    }
    const std::int64_t end = m_start + static_cast<std::int64_t>(m_in.size());
    while (m_next + m_half + 1 < end && m_out.size() < kMaxSamples) {
        const double whole = std::floor(m_next);
        const int fine = std::min(kFine - 1, static_cast<int>((m_next - whole) * kFine));
        const std::int64_t first = static_cast<std::int64_t>(whole) - m_half + 1;
        const float value = dot(m_in.data() + (first - m_start),
                m_table.data() + static_cast<std::size_t>(fine) * 2 * m_half,
                2 * m_half);
        m_out.push_back(static_cast<std::int16_t>(
                std::lround(std::clamp(value, -1.0f, 1.0f) * 32767.0f)));
        m_next += m_step;
    }
    const std::int64_t keep = static_cast<std::int64_t>(std::floor(m_next)) - m_half;
    if (keep > m_start) {
        const std::int64_t gone =
                std::min<std::int64_t>(keep - m_start, static_cast<std::int64_t>(m_in.size()));
        m_in.erase(m_in.begin(), m_in.begin() + gone);
        m_start += gone;
    }
}

// ============================== Keysh ==============================

std::unique_ptr<KeyshModel> KeyshModel::load(const std::string& bytes) {
    auto pModel = std::make_unique<KeyshModel>();
    if (bytes.compare(0, kMagicSize, kKeyshMagic) != 0 ||
            !readFloats(bytes, kMagicSize, kKeyshSize, &pModel->m_weights)) {
        return nullptr;
    }
    return pModel;
}

bool KeyshModel::keys(const std::vector<std::int16_t>& sound, Keys* pKeys) const {
    // The music without silence (-60 dB) at both ends.
    constexpr int kSilence = 33;
    std::int64_t start = 0;
    std::int64_t end = static_cast<std::int64_t>(sound.size());
    const auto loud = [](std::int16_t value) {
        return std::abs(static_cast<int>(value)) >= kSilence;
    };
    const auto first = std::find_if(sound.begin(), sound.end(), loud);
    if (first != sound.end()) {
        start = first - sound.begin();
        end = sound.rend() - std::find_if(sound.rbegin(), sound.rend(), loud);
    }
    // Four times 30 seconds: the beginning, the end and two in between.
    constexpr std::int64_t kPart = 30 * kRate;
    std::vector<std::pair<std::int64_t, std::int64_t>> parts;
    if (end - start <= 2 * kPart) {
        parts.emplace_back(start, end);
    } else {
        std::vector<std::pair<std::int64_t, std::int64_t>> all{
                {start, start + kPart}, {end - kPart, end}};
        for (int i = 1; i <= 2; ++i) {
            const std::int64_t middle = start + kPart + (end - start - 2 * kPart) * i / 3;
            all.emplace_back(std::max(start, middle - kPart / 2), std::min(end, middle + kPart / 2));
        }
        std::sort(all.begin(), all.end());
        for (const auto& part : all) {
            if (!parts.empty() && part.first <= parts.back().second) {
                parts.back().second = std::max(parts.back().second, part.second);
            } else {
                parts.push_back(part);
            }
        }
    }
    std::vector<std::vector<float>> rows(kBins);
    for (const auto& part : parts) {
        if (part.second - part.first >= kRate) {
            addSpectrogram(sound.data() + part.first,
                    static_cast<std::size_t>(part.second - part.first),
                    &rows);
        }
    }
    const int times = static_cast<int>(rows.front().size());
    if (times == 0) {
        return false;
    }
    Map x(1, kBins, times);
    for (int bin = 0; bin < kBins; ++bin) {
        std::copy(rows[bin].begin(), rows[bin].end(), x.row(0, bin));
    }

    Weights weights(m_weights.data());
    x = layer(x, 16, 5, 5, false, &weights);
    {
        Map pooled(16, kBins / 2, times);
        for (int c = 0; c < 16; ++c) {
            for (int r = 0; r < kBins / 2; ++r) {
                const float* a = x.row(c, 2 * r);
                const float* b = x.row(c, 2 * r + 1);
                float* o = pooled.row(c, r);
                for (int t = 0; t < times; ++t) {
                    o[t] = std::max(a[t], b[t]);
                }
            }
        }
        x = std::move(pooled);
    }
    x = layer(x, 24, 3, 3, false, &weights);
    x = layer(x, 24, 3, 3, false, &weights);
    {
        // The six octaves on top of each other (in three different mixtures), from C on.
        const float* pMix = weights.take(3 * 72);
        Map notes(72, 12, times);
        for (int c = 0; c < 24; ++c) {
            for (int m = 0; m < 3; ++m) {
                for (int r = 0; r < 72; ++r) {
                    const float w = pMix[m * 72 + r];
                    const float* p = x.row(c, r);
                    float* o = notes.row(c * 3 + m, (r % 12 + 4) % 12);
                    for (int t = 0; t < times; ++t) {
                        o[t] += w * p[t];
                    }
                }
            }
        }
        x = std::move(notes);
    }
    x = layer(x, 36, 1, 1, false, &weights);
    const Map first12 = layer(x, 36, 12, 3, true, &weights);
    const Map second12 = layer(first12, 36, 12, 3, true, &weights);
    float mean[36][12];
    for (int c = 0; c < 36; ++c) {
        for (int r = 0; r < 12; ++r) {
            const float* a = first12.row(c, r);
            const float* b = second12.row(c, r);
            double sum = 0.0;
            for (int t = 0; t < times; ++t) {
                sum += a[t] + b[t];
            }
            mean[c][r] = static_cast<float>(sum / times);
        }
    }
    const float* pA = weights.take(64 * 36 * 12);
    const float* pABias = weights.take(64);
    const float* pB = weights.take(2 * 64);
    const float* pBBias = weights.take(2);
    float result[24];
    for (int note = 0; note < 12; ++note) {
        float a[64];
        for (int h = 0; h < 64; ++h) {
            float sum = pABias[h];
            for (int c = 0; c < 36; ++c) {
                for (int r = 0; r < 12; ++r) {
                    sum += pA[(h * 36 + c) * 12 + r] * mean[c][(note + r) % 12];
                }
            }
            a[h] = sum < 0 ? std::exp(sum) - 1.0f : sum;
        }
        for (int mode = 0; mode < 2; ++mode) {
            float sum = pBBias[mode];
            for (int h = 0; h < 64; ++h) {
                sum += pB[mode * 64 + h] * a[h];
            }
            result[mode * 12 + note] = sum;
        }
    }
    *pKeys = softmax(result, 1.0f / kKeyshTemperature);
    return true;
}

// ============================== the own network ==============================

std::unique_ptr<OwnModel> OwnModel::load(const std::string& bytes) {
    constexpr std::size_t kHead = kMagicSize + 2 * sizeof(std::int32_t);
    if (bytes.size() < kHead || bytes.compare(0, kMagicSize, kOwnMagic) != 0) {
        return nullptr;
    }
    std::int32_t head[2];
    std::memcpy(head, bytes.data() + kMagicSize, sizeof(head));
    if (head[0] < 1 || head[0] > 64 || head[1] < 1 || head[1] > 256) {
        return nullptr;
    }
    auto pModel = std::make_unique<OwnModel>();
    pModel->m_nets = head[0];
    pModel->m_hidden = head[1];
    const std::size_t h = head[1];
    if (!readFloats(bytes,
                kHead,
                head[0] * (h * 145 + h * (h * 12 + 1) + 2 * (h * 12 + 1)),
                &pModel->m_weights)) {
        return nullptr;
    }
    return pModel;
}

Keys OwnModel::keys(const std::vector<float>& chroma) const {
    // The whole track and the mean of its parts, each on a logarithmic scale.
    float x[144] = {};
    float all[kTones] = {};
    for (int g = 0; g < kParts; ++g) {
        const float* v = chroma.data() + g * kTones;
        float total = 1e-6f;
        for (int k = 0; k < kTones; ++k) {
            total += v[k];
        }
        for (int k = 0; k < kTones; ++k) {
            all[k] += v[k];
            x[72 + k] += std::log1p(200 * v[k] / total) / kParts;
        }
    }
    float total = 1e-6f;
    for (float value : all) {
        total += value;
    }
    for (int k = 0; k < kTones; ++k) {
        x[k] = std::log1p(200 * all[k] / total);
    }
    for (int octave = 0; octave < 12; ++octave) {
        float mean = 0.0f;
        for (int k = 0; k < 12; ++k) {
            mean += x[octave * 12 + k] / 12;
        }
        for (int k = 0; k < 12; ++k) {
            x[octave * 12 + k] -= mean;
        }
    }
    float power = 0.0f;
    for (float value : x) {
        power += value * value;
    }
    power = std::sqrt(power / 144) + 1e-6f;
    for (float& value : x) {
        value /= power;
    }

    const auto layer12 = [](const float* w, const float* in, int channels, int hidden, bool relu) {
        std::vector<float> out(static_cast<std::size_t>(hidden) * 12);
        for (int k = 0; k < 12; ++k) {
            for (int h = 0; h < hidden; ++h) {
                const float* q = w + h * (channels * 12 + 1);
                float sum = q[channels * 12];
                for (int c = 0; c < channels; ++c) {
                    for (int d = 0; d < 12; ++d) {
                        sum += q[c * 12 + d] * in[c * 12 + (d + k) % 12];
                    }
                }
                out[h * 12 + k] = relu && sum < 0 ? 0.0f : sum;
            }
        }
        return out;
    };
    Keys result{};
    const float* w = m_weights.data();
    const int h = m_hidden;
    for (int net = 0; net < m_nets; ++net) {
        const auto a = layer12(w, x, 12, h, true);
        w += h * 145;
        const auto b = layer12(w, a.data(), h, h, true);
        w += h * (h * 12 + 1);
        const auto c = layer12(w, b.data(), h, 2, false);
        w += 2 * (h * 12 + 1);
        const Keys part = softmax(c.data(), 1.0f);
        for (int i = 0; i < 24; ++i) {
            result[i] += part[i] / m_nets;
        }
    }
    return result;
}

} // namespace flxkey
