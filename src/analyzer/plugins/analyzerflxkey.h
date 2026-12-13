#pragma once

#include <keyfinder/audiodata.h>
#include <keyfinder/keyfinder.h>
#include <keyfinder/workspace.h>

#include <QObject>
#include <memory>

#include "analyzer/plugins/analyzerplugin.h"

namespace flxkey {
class Sound;
}

namespace mixxx {

/// FLXXX3: the key found by two small neural networks (see flxkeymodel.h).
class AnalyzerFlxKey : public AnalyzerKeyPlugin {
  public:
    AnalyzerFlxKey();
    ~AnalyzerFlxKey() override;

    static AnalyzerPluginInfo pluginInfo();
    AnalyzerPluginInfo info() const override {
        return pluginInfo();
    }

    bool initialize(mixxx::audio::SampleRate sampleRate) override;
    bool processSamples(const CSAMPLE* pIn, SINT iLen) override;
    bool finalize() override;

    KeyChangeList getKeyChanges() const override {
        return m_resultKeys;
    }
    /// The two networks do not agree.
    bool isUnsure() const override {
        return m_unsure;
    }

  private:
    KeyFinder::KeyFinder m_keyFinder;
    KeyFinder::Workspace m_workspace;
    KeyFinder::AudioData m_audioData;
    std::unique_ptr<flxkey::Sound> m_pSound;
    SINT m_currentFrame = 0;
    KeyChangeList m_resultKeys;
    bool m_unsure = false;
};

} // namespace mixxx
