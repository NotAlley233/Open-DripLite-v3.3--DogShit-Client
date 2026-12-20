#pragma once

namespace opendrip {

inline constexpr char player_compute[] = R"glsl(#version 430 core
layout(local_size_x = 64) in;

struct Player {
    vec4 model_color, box_color, skeleton_color;
    vec4 position, previous, angles;
    vec4 body_yaw, motion, age_and_walk;
    float height;
    uint sneaking, left_hand, right_hand, aiming_bow;
    uint scoreboard, tag_scale, reserved;
};

layout(std430, binding = 0) readonly buffer Players { Player players[]; };
layout(std430, binding = 1) writeonly buffer ModelTransforms { mat4 model_transforms[]; };
layout(std430, binding = 2) writeonly buffer ModelColors { vec4 model_colors[]; };
layout(std430, binding = 3) writeonly buffer BoxTransforms { mat4 box_transforms[]; };
layout(std430, binding = 4) writeonly buffer BoxColors { vec4 box_colors[]; };
layout(std430, binding = 5) writeonly buffer SkeletonTransforms { mat4 skeleton_transforms[]; };
layout(std430, binding = 6) writeonly buffer SkeletonColors { vec4 skeleton_colors[]; };
#ifndef OPENDRIP_NO_TAG_BACKGROUNDS
layout(std430, binding = 7) writeonly buffer TagTransforms { mat4 tag_transforms[]; };
layout(std430, binding = 8) writeonly buffer TagColors { vec4 tag_colors[]; };

uniform int tag_enabled;
uniform float tag_range_squared, tag_yaw, tag_pitch;
uniform float tag_alpha = 1.0;
#endif

uniform int player_count, protocol_version;
uniform int model_enabled, box_enabled, skeleton_enabled;
uniform float partial, eye_height, previous_eye_height, box_range_squared, skeleton_range_squared;
uniform vec4 frustum[6];

const float pi = acos(-1.0);
const float degrees = 180.0 / pi;
const float radians_per_degree = pi / 180.0;
const vec3 x_axis = vec3(1, 0, 0), y_axis = vec3(0, 1, 0), z_axis = vec3(0, 0, 1);
const float pixel = 0.0625;
const vec3 limb_size = vec3(0.28125, 0.78125, 0.28125);

mat4 translate(vec3 delta) {
    return mat4(1.0, 0.0, 0.0, 0.0,
                0.0, 1.0, 0.0, 0.0,
                0.0, 0.0, 1.0, 0.0,
                delta.x, delta.y, delta.z, 1.0);
}

mat4 scale(vec3 extent) {
    return mat4(extent.x, 0.0, 0.0, 0.0,
                0.0, extent.y, 0.0, 0.0,
                0.0, 0.0, extent.z, 0.0,
                0.0, 0.0, 0.0, 1.0);
}

mat4 rotate(float angle, vec3 axis) {
    float radians = angle * radians_per_degree;
    float c = cos(radians);
    float s = sin(radians);
    float x = axis.x, y = axis.y, z = axis.z;
    return mat4(x*x + c*(1.0 - x*x), x*y*(1.0 - c) - z*s, x*z*(1.0 - c) + y*s, 0.0,
                x*y*(1.0 - c) + z*s, y*y + c*(1.0 - y*y), y*z*(1.0 - c) - x*s, 0.0,
                x*z*(1.0 - c) - y*s, y*z*(1.0 - c) + x*s, z*z + c*(1.0 - z*z), 0.0,
                0.0, 0.0, 0.0, 1.0);
}

void write_model(uint index, Player player, vec3 center, bool sneaking, float body_yaw,
                 float age_pitch, float age_roll, float speed, float walk) {
    mat4 base = translate(center) * rotate(body_yaw, y_axis) * scale(vec3(-1, -1, 1))
                                  * scale(vec3(0.9375)) * translate(vec3(0, -1.5078125, 0));
    if (sneaking) {
        base *= translate(vec3(0, 0.2, 0));
    }

    // The original GPU input carries attackAnim/oAttackAnim as its swing phase.
    float phase_delta = player.motion.z - player.motion.w;
    if (phase_delta < 0.0) {
        phase_delta += 1.0;
    }
    float phase = player.motion.w + phase_delta * partial;
    bool swings_arms = phase > -9990.0;
    float torso_yaw = swings_arms ? sin(sqrt(phase) * pi * 2.0) * 0.2 : 0.0;
    float shoulder_sin = sin(torso_yaw), shoulder_cos = cos(torso_yaw);
    float head_pitch = player.angles.y + (player.angles.x - player.angles.y) * partial;
    float relative_yaw = body_yaw - player.angles.w - (player.angles.z - player.angles.w) * partial;
    bool modern_sneak = protocol_version >= 37;

    for (int part = 0; part < 6; ++part) {
        mat4 model = base;
        if (part == 0) {
            if (sneaking) {
                model *= translate(vec3(0, pixel, 0));
            }
            model = model * rotate(relative_yaw, y_axis) * rotate(head_pitch, x_axis)
                          * translate(vec3(-0.28125, -0.53125, -0.28125)) * scale(vec3(0.5625));
        } else if (part == 1) {
            if (swings_arms) {
                model *= rotate(-torso_yaw * degrees, y_axis);
            }
            if (sneaking) {
                model *= rotate(0.5 * degrees, x_axis);
            }
            model = model * translate(vec3(-0.265625, -0.015625, -0.140625))
                          * scale(vec3(0.53125, 0.78125, 0.28125));
        } else if (part == 2) {
            float shoulder_x = -5.0, shoulder_z = 0.0;
            float pitch = cos(walk * 0.6662 + pi) * 2.0 * speed * 0.5;
            float yaw = 0.0, roll = 0.0;
            if (player.right_hand == 1u) {
                pitch = pitch * 0.5 - pi / 10.0;
            }
            if (swings_arms) {
                shoulder_x = shoulder_cos * 5.0;
                shoulder_z = -shoulder_sin * 5.0;
                yaw -= torso_yaw;
                float ease = 1.0 - phase;
                ease *= ease;
                ease = 1.0 - ease * ease;
                float swing = sin(phase * pi);
                ease = sin(ease * pi);
                pitch -= ease * 1.2 + swing * (-head_pitch * radians_per_degree + 0.7) * 0.75;
                yaw -= torso_yaw * 2.0;
                roll += swing * -0.4;
            }
            if (!modern_sneak && sneaking) {
                pitch += 0.4;
            }
            pitch += age_pitch;
            roll += age_roll;
            if (player.aiming_bow == 1u) {
                yaw = 0.1 + relative_yaw * radians_per_degree;
                pitch = -pi / 2.0 + head_pitch * radians_per_degree + age_pitch;
            }
            if (modern_sneak && sneaking) {
                pitch += 0.4;
            }
            model *= translate(vec3(shoulder_x * pixel, 0.125, shoulder_z * pixel));
            if (roll != 0.0) {
                model *= rotate(roll * degrees, z_axis);
            }
            if (yaw != 0.0) {
                model *= rotate(yaw * degrees, y_axis);
            }
            if (pitch != 0.0) {
                model *= rotate(pitch * degrees, x_axis);
            }
            model = model * translate(vec3(-0.078125, -0.140625, -0.140625)) * scale(limb_size);
        } else if (part == 3) {
            float shoulder_x = 5.0, shoulder_z = 0.0;
            float pitch = cos(walk * 0.6662) * 2.0 * speed * 0.5;
            float yaw = 0.0, roll = 0.0;
            if (player.left_hand == 1u) {
                pitch = pitch * 0.5 - pi / 10.0;
            }
            if (swings_arms) {
                shoulder_x = -shoulder_cos * 5.0;
                shoulder_z = shoulder_sin * 5.0;
                yaw -= torso_yaw;
                pitch += torso_yaw;
            }
            if (!modern_sneak && sneaking) {
                pitch += 0.4;
            }
            pitch -= age_pitch;
            roll -= age_roll;
            if (player.aiming_bow == 1u) {
                yaw = -0.1 + relative_yaw * radians_per_degree - 0.4;
                pitch = -pi / 2.0 + head_pitch / degrees - age_pitch;
            }
            if (modern_sneak && sneaking) {
                pitch += 0.4;
            }
            model *= translate(vec3(shoulder_x * pixel, 0.125, shoulder_z * pixel));
            if (roll != 0.0) {
                model *= rotate(roll * degrees, z_axis);
            }
            if (yaw != 0.0) {
                model *= rotate(yaw * degrees, y_axis);
            }
            if (pitch != 0.0) {
                model *= rotate(pitch * degrees, x_axis);
            }
            model = model * translate(vec3(-0.203125, -0.140625, -0.140625)) * scale(limb_size);
        } else {
            bool right = part == 4;
            float height = 12.0, depth = right ? 0.0 : 0.1;
            if (sneaking) {
                height = 8.0;
                depth = -4.0;
            }
            float side = (right ? -1.9 : 1.9) * pixel;
            float pitch = cos(walk * 0.6662 + (right ? pi : 0.0)) * 1.4 * speed * degrees;
            model = model * translate(vec3(side, height * pixel, depth * pixel)) * rotate(pitch, x_axis)
                          * translate(vec3(-0.140625, 0.015625, -0.140625)) * scale(limb_size);
        }
        model_transforms[index * 6u + uint(part)] = model;
    }
}

void write_skeleton(uint index, Player player, vec3 center, bool sneaking, float body_yaw,
                    float arm_pitch, float arm_roll, float speed, float walk) {
    float pitch = player.angles.y + (player.angles.x - player.angles.y) * partial;
    float relative_yaw = body_yaw - player.angles.w - (player.angles.z - player.angles.w) * partial;

    mat4 base = translate(center) * rotate(body_yaw, vec3(0, 1, 0));
    if (sneaking) {
        base *= translate(vec3(0.0, -0.2, 0.0));
    }
    for (int part = 0; part < 7; ++part) {
        mat4 model = base;
        vec3 first, second;
        if (part == 0) {
            if (sneaking) {
                model = model * translate(vec3(0.0, 0.1, -0.65)) * rotate(0.5 * degrees, vec3(-1, 0, 0));
            }
            first = vec3(-0.01, 0.8, -0.01);
            second = vec3(0.01, 1.52, 0.01);
        } else if (part == 1) {
            first = vec3(-0.35, 1.29, -0.01);
            second = vec3(0.35, 1.31, 0.01);
        } else if (part == 2) {
            if (sneaking) {
                model *= translate(vec3(0.0, 0.0, -0.25));
            }
            first = vec3(-0.15, 0.79, -0.01);
            second = vec3(0.15, 0.81, 0.01);
        } else if (part < 5) {
            bool left = part == 3;
            float side = left ? 1.0 : -1.0;
            model *= translate(vec3(side * 0.35, 1.3, 0.0));
            float swing = cos(walk * 0.6662 + (left ? 0.0 : pi)) * 2.0 * speed * 0.5;
            if ((left ? player.left_hand : player.right_hand) != 0u) {
                swing = swing * 0.5 - pi / 10.0;
            }
            if (protocol_version < 37 && sneaking) {
                swing += 0.4;
            }
            swing -= side * arm_pitch;
            float yaw = 0.0;
            if (player.aiming_bow != 0u) {
                float yaw_radians = relative_yaw * (pi / 180.0);
                yaw = left ? -0.1 + yaw_radians - 0.4 : 0.1 + yaw_radians;
                swing = left ? -pi / 2.0 + pitch / degrees - arm_pitch
                             : -pi / 2.0 + pitch * (pi / 180.0) + arm_pitch;
            }
            if (protocol_version >= 37 && sneaking) {
                swing += 0.4;
            }
            float roll = -side * arm_roll;
            if (roll != 0.0) {
                model *= rotate(roll * degrees, vec3(0, 0, 1));
            }
            if (yaw != 0.0) {
                model *= rotate(yaw * degrees, vec3(0, -1, 0));
            }
            if (swing != 0.0) {
                model *= rotate(swing * degrees, vec3(-1, 0, 0));
            }
            first = vec3(-0.01, 0.01, -0.01);
            second = vec3(0.01, -0.4, 0.01);
        } else {
            bool left = part == 5;
            if (sneaking) {
                model *= translate(vec3(0.0, 0.0, -0.25));
            }
            float swing = cos(walk * 0.6662 + (left ? 0.0 : pi)) * 1.4 * speed;
            model = model * translate(vec3(left ? 0.15 : -0.15, 0.8, 0.0))
                          * rotate(swing * degrees, vec3(-1, 0, 0));
            first = vec3(-0.01, 0.01, -0.01);
            second = vec3(0.01, -0.6, 0.01);
        }
        skeleton_transforms[index * 7u + uint(part)] = model * translate(first) * scale(second - first);
    }
}

bool exceeds_range(float squared_distance, float squared_limit) {
    return squared_limit > 0.0 && squared_distance > squared_limit;
}

bool outside_frustum(vec3 center) {
    for (int side = 0; side < 6; ++side) {
        if (dot(vec4(center, 1.0), frustum[side]) <= -2.0) {
            return true;
        }
    }
    return false;
}

#ifndef OPENDRIP_NO_TAG_BACKGROUNDS
void write_tag_background(uint index, Player player, vec3 center, float distance_squared) {
    if (exceeds_range(distance_squared / 16.0, tag_range_squared)) {
        tag_colors[index] = vec4(0.0);
        return;
    }
    mat4 model = translate(center);
    if (player.scoreboard == 1u && distance_squared < 100.0) {
        model *= translate(vec3(0, 0.2760000345, 0));
    }
    model = model * translate(vec3(0, player.height + 0.5 - 0.25 * float(player.sneaking), 0))
                  * rotate(tag_yaw, y_axis) * rotate(-tag_pitch, x_axis) * scale(vec3(-0.025));
    if (player.tag_scale == 0u && distance_squared > 56.25) {
        model *= scale(vec3(sqrt(distance_squared) / 7.5));
    }
    float half_width = player.age_and_walk.z, half_height = player.age_and_walk.w;
    tag_transforms[index] = model * translate(vec3(-0.5, half_height - 2.0, 0))
                                  * scale(vec3(half_width, half_height, 1));
    tag_colors[index] = vec4(0.1, 0.1, 0.1, tag_alpha);
}
#endif

void main() {
    uint index = gl_GlobalInvocationID.x;
    if (index >= uint(player_count)) {
        return;
    }
    Player player = players[index];
    bool sneaking = player.sneaking == 1u;
    vec3 center = player.previous.xyz + (player.position.xyz - player.previous.xyz) * partial;
    if (protocol_version > 25) {
        center.y -= previous_eye_height + (eye_height - previous_eye_height) * partial;
    }
    if (sneaking) {
        center.y -= 0.125;
    }
    if (outside_frustum(center)) {
        model_colors[index] = vec4(0.0);
        box_colors[index] = vec4(0.0);
        skeleton_colors[index] = vec4(0.0);
#ifndef OPENDRIP_NO_TAG_BACKGROUNDS
        tag_colors[index] = vec4(0.0);
#endif
        return;
    }

    float distance_squared = dot(center, center);
    float distance = distance_squared / 16.0;
#ifndef OPENDRIP_NO_TAG_BACKGROUNDS
    if (tag_enabled == 1) {
        write_tag_background(index, player, center, distance_squared);
    }
#endif
    if (box_enabled == 1) {
        if (exceeds_range(distance, box_range_squared)) {
            box_colors[index] = vec4(0.0);
        } else {
            box_transforms[index] = mat4(vec4(0.8, 0.0, 0.0, 0.0), vec4(0.0, 2.0, 0.0, 0.0),
                                         vec4(0.0, 0.0, 0.8, 0.0), vec4(center + vec3(-0.4, 0, -0.4), 1.0));
            box_colors[index] = player.box_color;
        }
    }
    if (model_enabled == 0 && skeleton_enabled == 0) {
        return;
    }
    float speed = player.motion.y + (player.motion.x - player.motion.y) * partial;
    if (speed > 1.0) {
        speed = 1.0;
    }
    float walk = player.age_and_walk.y - player.motion.x * (1.0 - partial);
    float age = player.age_and_walk.x + partial;
    float arm_pitch = sin(age * 0.067) * 0.05;
    float arm_roll = cos(age * 0.09) * 0.05 + 0.05;
    float body_yaw = player.body_yaw.y + (player.body_yaw.x - player.body_yaw.y) * partial;
    if (model_enabled == 1) {
        write_model(index, player, center, sneaking, body_yaw, arm_pitch, arm_roll, speed, walk);
        model_colors[index] = player.model_color;
    }
    if (skeleton_enabled == 1) {
        if (exceeds_range(distance, skeleton_range_squared)) {
            skeleton_colors[index] = vec4(0.0);
        } else {
            write_skeleton(index, player, center, sneaking, body_yaw, arm_pitch, arm_roll, speed, walk);
            skeleton_colors[index] = player.skeleton_color;
        }
    }
}
)glsl";

}
