// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_state.h"

#include <string>

namespace corep4x {

class EngineSuite {
public:
    EngineSuite();
    ~EngineSuite();

    // Load all 6 engines from 'chibi' and 'assets' flash partitions into PSRAM.
    void init_all(bool &chibi_pie_ok, bool &sano_pie_ok);

    const EngineMeta &meta(EngineId id) const { return meta_[id]; }
    bool is_loaded(EngineId id) const { return meta_[id].loaded; }

    // Synthesize text with specified engine & variant.
    // Returns 16-bit mono PCM in res.pcm (if keep_pcm == true).
    void synthesize(EngineId id, const std::string &variant, const std::string &text,
                    bool keep_pcm, SynthResult &res);

    // Cycle to next variant for an engine.
    std::string next_variant(EngineId id, const std::string &current) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::array<EngineMeta, ENG_COUNT> meta_;

    void init_chibi();
    void init_sano();
    void init_nonki();
    void init_koyori();
    void init_mame();
    void init_kome();

    void run_sano(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res);
    void run_nonki(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res);
    void run_chibi(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res);
    void run_koyori(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res);
    void run_mame(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res);
    void run_kome(const std::string &variant, const std::string &text, bool keep_pcm, SynthResult &res);
};

}  // namespace corep4x
