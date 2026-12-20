#pragma once

#include <jni.h>

namespace opendrip {

enum class GameVersion;

bool set_panel_cursor(JNIEnv* env, jobject client, GameVersion version, bool capture);

}
