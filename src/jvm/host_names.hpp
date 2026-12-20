#pragma once

#include "host_profile.hpp"

#include <jni.h>
#include <string>

namespace opendrip {

// Standalone probes select a capture by family. Binding selects both parts
// together so that an older layout cannot reuse IDs from a different one.
void set_host_profile(HostProfile profile) noexcept;
HostProfile host_profile() noexcept;
int host_selection() noexcept;
void set_host_mapping(HostMapping mapping) noexcept;
HostMapping host_mapping() noexcept;
bool host_is_legacy() noexcept;

// Select a symbol name for the matched host naming scheme. Callers pass their
// legacy and modern names; the active profile picks the matching variant.
inline const char* host_name(const char* legacy_notch, const char* legacy_mojang, const char* legacy_srg,
                             const char* modern_notch, const char* modern_mojang,
                             const char* modern_srg = nullptr) noexcept {
    switch (host_mapping()) {
        case HostMapping::legacy_notch: return legacy_notch;
        case HostMapping::legacy_mojang: return legacy_mojang ? legacy_mojang : legacy_notch;
        case HostMapping::legacy_srg: return legacy_srg ? legacy_srg : legacy_mojang ? legacy_mojang : legacy_notch;
        case HostMapping::modern_intermediary:
        case HostMapping::modern_notch: return modern_notch;
        case HostMapping::modern_mojang: return modern_mojang ? modern_mojang : modern_notch;
        case HostMapping::modern_srg:
            return modern_srg ? modern_srg : modern_mojang ? modern_mojang : modern_notch;
    }
    return legacy_notch;
}

struct HostNameRow {
    const char* name;
    uint32_t id;
};

struct HostLegacyClass {
    const char* notch;
    const char* mcp;
};

struct HostModernClass {
    const char* obf;
    const char* official;
    const char* official26;
};

struct HostLegacyMember {
    uint32_t class_id;
    const char* notch;
    const char* mcp;
    const char* srg;
    const char* desc;
};

struct HostModernMember {
    uint32_t class_id;
    const char* obf;
    const char* official;
    const char* srg;
    const char* official26;
    const char* desc_m;
    const char* desc_n;
};

extern const uint32_t kLegacyClassCount;
extern const HostLegacyClass kLegacyClasses[];
extern const uint32_t kLegacyNameCount;
extern const HostNameRow kLegacyNames[];
extern const uint32_t kLegacyAncestorCount;
extern const uint32_t kLegacyAncestors[];
extern const uint32_t kLegacyAncestorOffsets[];
extern const uint32_t kLegacyFieldCount;
extern const HostLegacyMember kLegacyFields[];
extern const uint32_t kLegacyFieldOffsets[];
extern const uint32_t kLegacyMethodCount;
extern const HostLegacyMember kLegacyMethods[];
extern const uint32_t kLegacyMethodOffsets[];

extern const uint32_t kModernClassCount;
extern const HostModernClass kModernClasses[];
extern const uint32_t kModernNameCount;
extern const HostNameRow kModernNames[];
extern const uint32_t kModernMAncestorCount;
extern const uint32_t kModernMAncestors[];
extern const uint32_t kModernMAncestorOffsets[];
extern const uint32_t kModernNAncestorCount;
extern const uint32_t kModernNAncestors[];
extern const uint32_t kModernNAncestorOffsets[];
extern const uint32_t kModernFieldCount;
extern const HostModernMember kModernFields[];
extern const uint32_t kModernFieldOffsets[];
extern const uint32_t kModernMethodCount;
extern const HostModernMember kModernMethods[];
extern const uint32_t kModernMethodOffsets[];

// Translates a class name (slashes or dots) to the active profile's internal
// slash-separated name. Unknown external classes are returned as-is.
// A missing short-name mapping for another revision returns null.
const char* host_translate_class_name(const char* name);
std::string host_descriptor(const char* descriptor);

// Translates one JNI member lookup. Returns false when no translation is
// needed. A known member with no safe translation yields a null output name.
bool host_translate_member(JNIEnv* env, jclass owner, const char* name, const char* desc, bool is_method,
                           const char** out_name, const char** out_desc);

// Drop-in JNI lookup helpers that apply host_translate_member before asking
// the VM. They keep the original JNI exception behaviour for the caller.
jclass host_find_class(JNIEnv* env, const char* name);
jfieldID host_get_field_id(JNIEnv* env, jclass owner, const char* name, const char* desc);
jfieldID host_get_static_field_id(JNIEnv* env, jclass owner, const char* name, const char* desc);
jmethodID host_get_method_id(JNIEnv* env, jclass owner, const char* name, const char* desc);
jmethodID host_get_static_method_id(JNIEnv* env, jclass owner, const char* name, const char* desc);

// Legacy alias kept for JniClassLookup.
const char* map_class_name(const char* name) noexcept;

} // namespace opendrip
