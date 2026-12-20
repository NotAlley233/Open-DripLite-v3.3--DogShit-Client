#include <opendrip/client.h>

#include <mutex>
#include <thread>

#include "modules/settings/options_brightness.hpp"

namespace {

struct Client {
    OpenDripHostV1 host{};
    opendrip::Brightness brightness;
    std::thread::id owner;
    bool in_callback = false;
};

std::mutex client_mutex;
Client client;

int check_owner() {
    if (client.owner == std::thread::id{}) {
        return OPENDRIP_NOT_STARTED;
    }
    if (client.owner != std::this_thread::get_id()) {
        return OPENDRIP_WRONG_THREAD;
    }
    return client.in_callback ? OPENDRIP_BUSY : OPENDRIP_OK;
}

class CallbackScope {
public:
    explicit CallbackScope(std::unique_lock<std::mutex>& lock) : lock_(lock) {
        client.in_callback = true;
        lock_.unlock();
    }

    ~CallbackScope() {
        lock_.lock();
        client.in_callback = false;
    }

private:
    std::unique_lock<std::mutex>& lock_;
};

}

int opendrip_start(const OpenDripHostV1* host) {
    if (!host || host->size != sizeof(OpenDripHostV1) || !host->read_gamma || !host->write_gamma) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::unique_lock lock(client_mutex);
    if (client.owner != std::thread::id{}) {
        return OPENDRIP_ALREADY_STARTED;
    }
    client.host = *host;
    client.owner = std::this_thread::get_id();
    return OPENDRIP_OK;
}

int opendrip_frame(const OpenDripFrameV1* frame) {
    if (!frame || frame->size != sizeof(OpenDripFrameV1)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::unique_lock lock(client_mutex);
    const int result = check_owner();
    if (result != OPENDRIP_OK) {
        return result;
    }
    if (frame->phase != 3 || !frame->has_player || !frame->has_world || !frame->has_settings) {
        return OPENDRIP_OK;
    }
    const CallbackScope scope(lock);
    return client.brightness.frame(client.host, frame->brightness != 0, frame->elapsed_seconds)
           ? OPENDRIP_OK : OPENDRIP_HOST_FAILURE;
}

int opendrip_stop() {
    std::unique_lock lock(client_mutex);
    const int result = check_owner();
    if (result != OPENDRIP_OK) {
        return result;
    }
    {
        const CallbackScope scope(lock);
        if (!client.brightness.stop(client.host)) {
            return OPENDRIP_HOST_FAILURE;
        }
    }
    client = {};
    return OPENDRIP_OK;
}
