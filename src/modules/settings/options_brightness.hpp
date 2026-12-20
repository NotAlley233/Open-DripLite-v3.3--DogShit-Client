#pragma once

#include <opendrip/client.h>

namespace opendrip {

class Brightness {
public:
    bool frame(const OpenDripHostV1& host, bool enabled, double elapsed_seconds);
    bool stop(const OpenDripHostV1& host);

private:
    bool restore(const OpenDripHostV1& host);

    float original_ = -1.0f;
    float current_ = -1.0f;
};

}
