#include "analyzer/plugins/analyzerflxkey.h"

#include <keyfinder/constants.h>

#include <QFile>
#include <QtDebug>
#include <algorithm>
#include <string>
#include <vector>

#include "analyzer/constants.h"
#include "analyzer/plugins/flxkeymodel.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

using mixxx::track::io::key::ChromaticKey;

namespace {

std::string readModel(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : std::string();
}

const flxkey::OwnModel* ownModel() {
    static const auto pModel =
            flxkey::OwnModel::load(readModel(QStringLiteral(":/flxkey/own.bin")));
    return pModel.get();
}

// Not in every build (its licence): then the own network decides alone.
const flxkey::KeyshModel* keyshModel() {
    static const auto pModel =
            flxkey::KeyshModel::load(readModel(QStringLiteral(":/flxkey/keysh.bin")));
    return pModel.get();
}

int best(const flxkey::Keys& keys) {
    return static_cast<int>(std::max_element(keys.begin(), keys.end()) - keys.begin());
}

} // anonymous namespace

namespace mixxx {

AnalyzerFlxKey::AnalyzerFlxKey() = default;
AnalyzerFlxKey::~AnalyzerFlxKey() = default;

AnalyzerPluginInfo AnalyzerFlxKey::pluginInfo() {
    return AnalyzerPluginInfo(QStringLiteral("flxkey:1"),
            QStringLiteral("FLXXX3"),
            QStringLiteral("FLXXX3 (neural networks)"),
            false);
}

bool AnalyzerFlxKey::initialize(mixxx::audio::SampleRate sampleRate) {
    if (!ownModel()) {
        qWarning() << "FLXXX3 key detection: the model is missing";
        return false;
    }
    m_audioData.setFrameRate(sampleRate);
    m_audioData.setChannels(kAnalysisChannels);
    if (keyshModel()) {
        m_pSound = std::make_unique<flxkey::Sound>(sampleRate.toDouble());
    }
    return true;
}

bool AnalyzerFlxKey::processSamples(const CSAMPLE* pIn, SINT iLen) {
    DEBUG_ASSERT(iLen % kAnalysisChannels == 0);
    const SINT frames = iLen / kAnalysisChannels;
    m_currentFrame += frames;
    if (m_pSound) {
        m_pSound->add(pIn, static_cast<std::size_t>(frames));
    }
    if (m_audioData.getSampleCount() == 0) {
        m_audioData.addToSampleCount(iLen);
    }
    if (static_cast<SINT>(m_audioData.getSampleCount()) != iLen) {
        return true; // the short rest at the end
    }
    for (SINT i = 0; i < iLen; ++i) {
        m_audioData.setSample(i, pIn[i]);
    }
    m_keyFinder.progressiveChromagram(m_audioData, m_workspace);
    return true;
}

bool AnalyzerFlxKey::finalize() {
    m_keyFinder.finalChromagram(m_workspace);
    constexpr int kParts = flxkey::OwnModel::kParts;
    constexpr int kTones = flxkey::OwnModel::kTones;
    static_assert(kTones == BANDS);
    const unsigned int hops = m_workspace.chromagram ? m_workspace.chromagram->getHops() : 0;
    ChromaticKey key = mixxx::track::io::key::INVALID;
    if (hops >= kParts) {
        std::vector<float> chroma(kParts * kTones);
        double total = 0.0;
        for (int part = 0; part < kParts; ++part) {
            const unsigned int from = hops * part / kParts;
            const unsigned int to = hops * (part + 1) / kParts;
            for (int tone = 0; tone < kTones; ++tone) {
                double sum = 0.0;
                for (unsigned int hop = from; hop < to; ++hop) {
                    sum += m_workspace.chromagram->getMagnitude(hop, tone);
                }
                chroma[part * kTones + tone] = static_cast<float>(sum / (to - from));
                total += sum;
            }
        }
        // Nothing to hear: no key.
        if (total > 1e-3) {
            flxkey::Keys keys = ownModel()->keys(chroma);
            const int own = best(keys);
            flxkey::Keys other;
            if (m_pSound && keyshModel()->keys(m_pSound->samples(), &other)) {
                for (std::size_t i = 0; i < keys.size(); ++i) {
                    keys[i] = 0.5f * (keys[i] + other[i]);
                }
                m_unsure = best(other) != own;
            } else {
                m_unsure = keys[own] < 0.6f;
            }
            // The same order: C major .. B major, C minor .. B minor.
            key = static_cast<ChromaticKey>(mixxx::track::io::key::C_MAJOR + best(keys));
        }
    }
    m_pSound.reset();
    m_resultKeys.push_back(qMakePair(key, static_cast<double>(m_currentFrame)));
    return true;
}

} // namespace mixxx
