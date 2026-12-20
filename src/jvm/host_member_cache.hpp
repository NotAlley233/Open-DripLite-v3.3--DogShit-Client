#pragma once

#include "host_names.hpp"

#include <array>
#include <cstring>
#include <functional>
#include <string_view>
#include <utility>

namespace opendrip {

// One client session, used only under runtime_mutex. Entries hold IDs, never
// field values. A live local/global owner keeps its class alive during a hit.
class HostMemberCache {
public:
    enum class Kind { field, static_field, method, static_method };

    template<class Lookup>
    auto resolve(JNIEnv* env, jclass owner, const char* name, const char* desc, Kind kind, Lookup lookup) {
        using Id = decltype(lookup());
        const std::string_view member(name), signature(desc);
        const auto key = std::hash<std::string_view>{}(member) ^
                         (std::hash<std::string_view>{}(signature) << 1) ^ static_cast<size_t>(kind);
        auto& bucket = buckets_[key % buckets_.size()];
        const auto profile = host_profile();
        Entry* vacant = nullptr;
        for (auto& entry : bucket) {
            if (!entry.owner) {
                vacant = &entry;
                break;
            }
            if (entry.kind == kind && entry.profile == profile && member == entry.symbol &&
                signature == entry.symbol + member.size() + 1 && env->IsSameObject(owner, entry.owner)) {
                return static_cast<Id>(entry.id);
            }
        }

        const auto id = lookup();
        // Leave lookup failures pending for the existing fallback/retry code.
        // Cap retention and bypass saturated buckets instead of churning JNI references.
        if (id && vacant && !vacant->owner && member.size() + signature.size() + 2 <= sizeof(vacant->symbol) &&
            !env->ExceptionCheck()) {
            const auto weak = env->NewWeakGlobalRef(owner);
            if (weak) {
                vacant->owner = weak;
                vacant->id = id;
                vacant->kind = kind;
                vacant->profile = profile;
                std::memcpy(vacant->symbol, name, member.size() + 1);
                std::memcpy(vacant->symbol + member.size() + 1, desc, signature.size() + 1);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        return id;
    }

    void clear(JNIEnv* env) noexcept {
        for (auto& bucket : buckets_) {
            for (auto& entry : bucket) {
                if (entry.owner) env->DeleteWeakGlobalRef(std::exchange(entry.owner, nullptr));
            }
        }
    }

private:
    struct Entry {
        jweak owner = nullptr;
        void* id = nullptr;
        Kind kind{};
        HostProfile profile{};
        char symbol[96]{};
    };
    std::array<std::array<Entry, 8>, 128> buckets_{};
};

// Standalone probes and binding/startup calls don't participate in frame caching.
class HostMemberScope {
public:
    explicit HostMemberScope(HostMemberCache& cache) noexcept : previous_(std::exchange(active_, &cache)) {}
    ~HostMemberScope() { active_ = previous_; }
    static HostMemberCache* current() noexcept { return active_; }

private:
    inline static thread_local HostMemberCache* active_ = nullptr;
    HostMemberCache* previous_;
};

} // namespace opendrip
