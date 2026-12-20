#include "host_names.hpp"
#include "host_member_cache.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace opendrip {
namespace {

std::atomic<HostProfile> active_profile{HostProfile{}};

struct RevisionAlias {
    HostMapping mapping;
    uint8_t first;
    uint8_t last;
    const char* source;
    const char* target;

    bool matches(HostProfile profile) const noexcept {
        return mapping == profile.mapping && first <= profile.selector && profile.selector <= last;
    }
};

#include "host_revision_data.inc"

template<std::size_t N>
const char* alias(const RevisionAlias (&table)[N], HostProfile profile, std::string_view source) noexcept {
    auto row = std::lower_bound(table, table + N, source,
        [](const RevisionAlias& r, std::string_view name) { return r.source < name; });
    for (; row != table + N && row->source == source; ++row) {
        if (row->matches(profile)) return row->target;
    }
    return nullptr;
}

bool capture_names(HostProfile profile) noexcept {
    return (profile.mapping == HostMapping::legacy_notch && profile.selector == 15) ||
           (profile.mapping == HostMapping::modern_notch && profile.selector == 54);
}

bool require_alias(HostProfile profile) noexcept {
    return profile.mapping == HostMapping::modern_intermediary ||
           (!capture_names(profile) && (profile.mapping == HostMapping::legacy_notch ||
                                        profile.mapping == HostMapping::modern_notch));
}

const HostNameRow* find_class(bool legacy, std::string_view name) noexcept {
    const auto* rows = legacy ? kLegacyNames : kModernNames;
    const auto* end = rows + (legacy ? kLegacyNameCount : kModernNameCount);
    const auto* it = std::lower_bound(rows, end, name,
        [](const HostNameRow& row, std::string_view key) { return row.name < key; });
    return it != end && it->name == name ? it : nullptr;
}

const char* class_name(HostProfile profile, const HostNameRow& row, bool canonical) noexcept {
    const bool legacy = host_is_legacy(profile.mapping);
    const char* named = legacy ? kLegacyClasses[row.id].mcp : kModernClasses[row.id].official;
    if (canonical) return named;
    const char* base = legacy ? kLegacyClasses[row.id].notch : kModernClasses[row.id].obf;
    if (capture_names(profile)) return base;
    if (base) {
        if (const auto* mapped = alias(revision_classes, profile, base)) return mapped;
    }
    return require_alias(profile) ? nullptr : named;
}

// All call sites supply names in the 15/54 tables. Never feed short names
// from another version back into that namespace while translating a signature.
std::string descriptor(HostProfile profile, const char* desc, bool canonical) {
    if (!desc) return {};
    std::string result;
    const char* cursor = desc;
    while (const char* start = std::strchr(cursor, 'L')) {
        const auto* end = std::strchr(start + 1, ';');
        if (!end) return {};
        result.append(cursor, start + 1);
        std::string name(start + 1, end);
        std::replace(name.begin(), name.end(), '.', '/');
        if (const auto* row = find_class(host_is_legacy(profile.mapping), name)) {
            const auto* target = class_name(profile, *row, canonical);
            if (!target) return {};
            result.append(target);
        } else {
            result.append(name);
        }
        result.push_back(';');
        cursor = end + 1;
    }
    return result.append(cursor);
}

std::string runtime_class_name(JNIEnv* env, jclass owner) {
    if (!env || !owner) return {};
    thread_local jmethodID name_method = nullptr;
    if (!name_method) {
        const auto cls = env->FindClass("java/lang/Class");
        if (!cls) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return {};
        }
        name_method = env->GetMethodID(cls, "getName", "()Ljava/lang/String;");
        env->DeleteLocalRef(cls);
        if (!name_method) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return {};
        }
    }
    const auto value = static_cast<jstring>(env->CallObjectMethod(owner, name_method));
    if (env->ExceptionCheck() || !value) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return {};
    }
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(value);
        return {};
    }
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    env->DeleteLocalRef(value);
    for (char& ch : result) {
        if (ch == '.') ch = '/';
    }
    return result;
}

const HostNameRow* runtime_row(HostProfile profile, std::string_view name) {
    const bool legacy = host_is_legacy(profile.mapping);
    // For the two ordinary named captures the runtime names are canonical.
    if (profile.selector != (legacy ? 15 : 54) || require_alias(profile)) {
        for (const auto& row : revision_classes) {
            if (row.matches(profile) && row.target == name) return find_class(legacy, row.source);
        }
    }
    if (require_alias(profile)) return nullptr;
    const auto* row = find_class(legacy, name);
    const char* target = row ? class_name(profile, *row, false) : nullptr;
    return target && target == name ? row : nullptr;
}

const HostNameRow* runtime_owner(JNIEnv* env, jclass owner, HostProfile profile) {
    // JNI permits looking up an inherited member on a mod's subclass. Walk
    // Java superclasses until the first known owner, then use its typed table.
    jclass type = owner;
    while (type) {
        const auto name = runtime_class_name(env, type);
        const auto* row = runtime_row(profile, name);
        const bool done = row || name.empty() || name.compare(0, 5, "java/") == 0;
        auto parent = done ? nullptr : env->GetSuperclass(type);
        if (type != owner) env->DeleteLocalRef(type);
        if (done) return row;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return nullptr;
        }
        type = parent;
    }
    return nullptr;
}

struct Member {
    const char* base;
    const char* named;
    const char* srg;
    const char* signature;
};

Member member_at(bool legacy, bool method, uint32_t index) noexcept {
    if (legacy) {
        const auto& row = (method ? kLegacyMethods : kLegacyFields)[index];
        return {row.notch, row.mcp, row.srg, row.desc};
    }
    const auto& row = (method ? kModernMethods : kModernFields)[index];
    return {row.obf, row.official, row.srg, row.desc_m};
}

const char* member_name(HostProfile profile, Member member) noexcept {
    if (member.srg) {
        if (const auto* target = alias(revision_members, profile, member.srg)) return target;
    }
    if (require_alias(profile)) return nullptr;
    if (profile.mapping == HostMapping::legacy_srg || profile.mapping == HostMapping::modern_srg) {
        if (member.srg) return member.srg;
    }
    return member.named ? member.named : member.base;
}

} // namespace

void set_host_profile(HostProfile profile) noexcept {
    active_profile.store(profile, std::memory_order_relaxed);
}

HostProfile host_profile() noexcept {
    return active_profile.load(std::memory_order_relaxed);
}

int host_selection() noexcept {
    return host_profile().selector;
}

void set_host_mapping(HostMapping mapping) noexcept {
    set_host_profile({mapping, static_cast<uint8_t>(host_is_legacy(mapping) ? 15 : 54)});
}

HostMapping host_mapping() noexcept {
    return host_profile().mapping;
}

bool host_is_legacy() noexcept {
    return host_is_legacy(host_mapping());
}

std::string host_descriptor(const char* desc) {
    return descriptor(host_profile(), desc, false);
}

const char* host_translate_class_name(const char* name) {
    if (!name) return nullptr;
    const auto profile = host_profile();
    thread_local std::string normalized;
    if (*name == '[') {
        normalized = descriptor(profile, name, false);
        return normalized.empty() ? nullptr : normalized.c_str();
    }
    if (std::strchr(name, '.')) {
        normalized.assign(name);
        std::replace(normalized.begin(), normalized.end(), '.', '/');
        name = normalized.c_str();
    }
    const auto* row = find_class(host_is_legacy(profile.mapping), name);
    const auto resolved = row ? class_name(profile, *row, false) : name;
    if (const auto path = std::getenv("OPENDRIP_FIXTURE_LOOKUPS")) {
        if (auto* log = std::fopen(path, "a")) {
            std::fprintf(log, "TYPE %s -> %s\n", name, resolved ? resolved : "-");
            std::fclose(log);
        }
    }
    return resolved;
}

bool host_translate_member(JNIEnv* env, jclass owner, const char* name, const char* desc, bool is_method,
                           const char** out_name, const char** out_desc) {
    if (!env || !owner || !name || !desc || !out_name || !out_desc) return false;
    const auto profile = host_profile();
    if (capture_names(profile)) return false;
    const bool legacy = host_is_legacy(profile.mapping);
    const auto* row = runtime_owner(env, owner, profile);
    const char* target = name;
    const char* special = nullptr;
    // Constructors and external declarations still need their argument and
    // return types translated, even if no member table entry exists.
    if (row && *name != '<') {
        const auto signature = descriptor(profile, desc, true);
        const auto* ancestors = legacy ? kLegacyAncestors : kModernMAncestors;
        const auto* ancestor_offsets = legacy ? kLegacyAncestorOffsets : kModernMAncestorOffsets;
        const auto* offsets = legacy ? (is_method ? kLegacyMethodOffsets : kLegacyFieldOffsets)
                                     : (is_method ? kModernMethodOffsets : kModernFieldOffsets);
        const std::string_view input(name);
        bool found = false;
        for (auto i = ancestor_offsets[row->id]; !found && i < ancestor_offsets[row->id + 1]; ++i) {
            const auto id = ancestors[i];
            for (auto j = offsets[id]; j < offsets[id + 1]; ++j) {
                const auto member = member_at(legacy, is_method, j);
                if ((!member.base || input != member.base) && (!member.named || input != member.named) &&
                    (!member.srg || input != member.srg)) continue;
                if (!member.signature || signature != member.signature) continue;
                target = member_name(profile, member);
                if (member.srg) special = alias(revision_descriptors, profile, member.srg);
                found = true;
                break;
            }
        }
        if (!found && require_alias(profile)) target = nullptr;
    }
    thread_local std::string translated;
    translated = special ? std::string(special) : descriptor(profile, desc, false);
    if (translated.empty()) target = nullptr;
    if (target == name && translated == desc) return false;
    *out_name = target;
    *out_desc = translated.c_str();
    return true;
}

jclass host_find_class(JNIEnv* env, const char* name) {
    const auto* translated = host_translate_class_name(name);
    return env && translated ? env->FindClass(translated) : nullptr;
}

namespace {
using Kind = HostMemberCache::Kind;

template<Kind kind, auto getter>
auto member_id(JNIEnv* env, jclass owner, const char* name, const char* desc) {
    using Id = decltype((env->*getter)(owner, name, desc));
    if (!env || !owner || !name || !desc || env->ExceptionCheck()) return Id{};
    const auto lookup = [&]() -> Id {
        constexpr bool method = kind == Kind::method || kind == Kind::static_method;
        const char* resolved_name = name;
        const char* resolved_desc = desc;
        host_translate_member(env, owner, name, desc, method, &resolved_name, &resolved_desc);
        const auto path = std::getenv("OPENDRIP_FIXTURE_LOOKUPS");
        const auto runtime = path ? runtime_class_name(env, owner) : std::string();
        const auto id = resolved_name ? (env->*getter)(owner, resolved_name, resolved_desc) : nullptr;
        if (path) {
            if (auto* log = std::fopen(path, "a")) {
                std::fprintf(log, "%s %s %s %s -> %s %s\n", id ? "OK" : "MISS", runtime.c_str(), name, desc,
                             resolved_name ? resolved_name : "-", resolved_desc ? resolved_desc : "-");
                std::fclose(log);
            }
        }
        return id;
    };
    auto* cache = HostMemberScope::current();
    return cache ? cache->resolve(env, owner, name, desc, kind, lookup) : lookup();
}
} // namespace

jfieldID host_get_field_id(JNIEnv* env, jclass owner, const char* name, const char* desc) {
    return member_id<Kind::field, &JNIEnv::GetFieldID>(env, owner, name, desc);
}

jfieldID host_get_static_field_id(JNIEnv* env, jclass owner, const char* name, const char* desc) {
    return member_id<Kind::static_field, &JNIEnv::GetStaticFieldID>(env, owner, name, desc);
}

jmethodID host_get_method_id(JNIEnv* env, jclass owner, const char* name, const char* desc) {
    return member_id<Kind::method, &JNIEnv::GetMethodID>(env, owner, name, desc);
}

jmethodID host_get_static_method_id(JNIEnv* env, jclass owner, const char* name, const char* desc) {
    return member_id<Kind::static_method, &JNIEnv::GetStaticMethodID>(env, owner, name, desc);
}

const char* map_class_name(const char* name) noexcept {
    try {
        const char* mapped = host_translate_class_name(name);
        if (!mapped) return nullptr;
        thread_local std::string dotted;
        dotted.assign(mapped);
        std::replace(dotted.begin(), dotted.end(), '/', '.');
        return dotted.c_str();
    } catch (...) {
        return nullptr;
    }
}

} // namespace opendrip
