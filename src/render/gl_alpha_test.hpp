#pragma once

namespace opendrip {

bool fixed_alpha_test_available();

class LegacyAlphaPause {
public:
    explicit LegacyAlphaPause(bool available);
    ~LegacyAlphaPause();

    LegacyAlphaPause(const LegacyAlphaPause&) = delete;
    LegacyAlphaPause& operator=(const LegacyAlphaPause&) = delete;

private:
    const bool available_;
    const bool enabled_;
    int comparison_ = 0;
    float reference_ = 0.0f;
};

}
