#pragma once

#include "../../modules/combat/triggerbot.hpp"

#include <jni.h>

namespace opendrip {

enum class GameVersion;

bool read_secondary_association_readiness(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                          jobject player, const SecondaryAssociationPolicy& policy,
                                          SecondaryAssociationReadiness& frame);

}
