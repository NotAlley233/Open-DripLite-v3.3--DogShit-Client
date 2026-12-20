#include "block_in_targets.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <string>

using namespace opendrip;

namespace {

struct World {
    std::vector<Module39Cell> blocks;
    std::vector<Module39Cell> beds;

    static bool air(void* context, Module39Cell cell) {
        const auto& world = *static_cast<World*>(context);
        return std::find(world.blocks.begin(), world.blocks.end(), cell) == world.blocks.end() &&
               std::find(world.beds.begin(), world.beds.end(), cell) == world.beds.end();
    }

    static bool bed(void* context, Module39Cell cell) {
        const auto& cells = static_cast<World*>(context)->beds;
        return std::find(cells.begin(), cells.end(), cell) != cells.end();
    }
};

struct Interaction {
    enum class Read { crosshair, face, ray, ray_point, eye, entity_point };
    Module39Crosshair hit{Module39HitKind::block, {}};
    int32_t face = 0;
    std::optional<Module39Cell> ray;
    std::optional<TrajectoryPosition> ray_point;
    TrajectoryPosition entity_point{};
    TrajectoryPosition eye{};
    int blocking = 0;
    std::vector<Read> reads;

    static Module39Crosshair crosshair(void* context) {
        auto& self = *static_cast<Interaction*>(context);
        self.reads.push_back(Read::crosshair);
        return self.hit;
    }

    static std::optional<int32_t> crosshair_face(void* context) {
        auto& self = *static_cast<Interaction*>(context);
        self.reads.push_back(Read::face);
        return self.face;
    }

    static std::optional<TrajectoryPosition> crosshair_point(void* context) {
        auto& self = *static_cast<Interaction*>(context);
        self.reads.push_back(Read::entity_point);
        return self.entity_point;
    }

    static std::optional<Module39Cell> block_ray(void* context, double distance) {
        auto& self = *static_cast<Interaction*>(context);
        self.reads.push_back(Read::ray);
        return distance == 4.5 ? self.ray : std::nullopt;
    }

    static std::optional<TrajectoryPosition> block_ray_point(void* context) {
        auto& self = *static_cast<Interaction*>(context);
        self.reads.push_back(Read::ray_point);
        return self.ray_point;
    }

    static std::optional<TrajectoryPosition> eye_position(void* context) {
        auto& self = *static_cast<Interaction*>(context);
        self.reads.push_back(Read::eye);
        return self.eye;
    }

    static int obstruction(void* context, const Module39Target&) {
        return static_cast<Interaction*>(context)->blocking;
    }
};

bool verify_query_order(Interaction& interaction, const Module39PhaseOneQueries& queries) {
    using Read = Interaction::Read;
    World world;
    const Module39BlockQueries blocks{&world, World::air, World::bed};
    Module39Targets targets;
    targets.start({}, {}, false, blocks, 1);
    if (!targets.select(true, blocks)) {
        return false;
    }
    const auto target = *targets.current();
    const auto step_reads = [&](std::vector<Read> expected) {
        interaction.reads.clear();
        return targets.phase_one(queries, {}, true) == Module39TargetStep::wait && interaction.reads == expected;
    };
    interaction.hit = {Module39HitKind::block, {8, 9, 10}};
    if (!step_reads({Read::crosshair})) {
        return false;
    }
    interaction.hit.cell = target.cell;
    interaction.face = target.face;
    if (!step_reads({Read::crosshair, Read::face})) {
        return false;
    }
    interaction.hit.kind = Module39HitKind::entity;
    interaction.ray = Module39Cell{8, 9, 10};
    if (!step_reads({Read::crosshair, Read::ray})) {
        return false;
    }
    interaction.ray = target.cell;
    if (!step_reads({Read::crosshair, Read::ray, Read::ray_point})) {
        return false;
    }
    interaction.ray_point = TrajectoryPosition{};
    interaction.entity_point = {8, 9, 10};
    return step_reads({Read::crosshair, Read::ray, Read::ray_point, Read::eye, Read::entity_point});
}

void print_cell(Module39Cell cell) {
    std::cout << cell[0] << ' ' << cell[1] << ' ' << cell[2];
}

void print_target(const std::optional<Module39Target>& target) {
    if (!target) {
        std::cout << "none";
        return;
    }
    print_cell(target->cell);
    std::cout << ' ' << target->face;
    for (auto axis : target->local_hit) {
        std::cout << ' ' << axis;
    }
}

} // namespace

int main() {
    Module39Targets targets;
    World world;
    Module39BlockQueries blocks{&world, World::air, World::bed};
    Interaction interaction;
    Module39PhaseOneQueries queries{
        &interaction, Interaction::crosshair, Interaction::crosshair_face, Interaction::crosshair_point,
        Interaction::block_ray, Interaction::block_ray_point, Interaction::eye_position, Interaction::obstruction,
    };
    if (!verify_query_order(interaction, queries)) {
        return 2;
    }
    std::cout << std::setprecision(17);
    std::string action;
    while (std::cin >> action) {
        if (action == "world") {
            size_t solid_count;
            size_t bed_count;
            std::cin >> solid_count >> bed_count;
            world.blocks.resize(solid_count);
            world.beds.resize(bed_count);
            for (auto* cells : {&world.blocks, &world.beds}) {
                for (auto& cell : *cells) {
                    std::cin >> cell[0] >> cell[1] >> cell[2];
                }
            }
        } else if (action == "start") {
            TrajectoryPosition player;
            Module39Angles angles;
            bool orient;
            int32_t aim, post;
            std::cin >> player[0] >> player[1] >> player[2] >> angles.yaw >> angles.pitch >> orient >> aim >> post;
            targets.start(player, angles, orient, blocks, aim, post);
            angles = targets.restore_angles();
            print_cell(targets.center());
            std::cout << ' ' << angles.yaw << ' ' << angles.pitch << '\n';
        } else if (action == "select") {
            bool finishing;
            std::cin >> finishing;
            targets.select(finishing, blocks);
            print_target(targets.current());
            std::cout << '\n';
        } else if (action == "discard") {
            targets.discard();
            print_target(targets.current());
            std::cout << '\n';
        } else if (action == "aim") {
            int32_t ticks;
            std::cin >> ticks;
            targets.set_aim_delay(ticks);
        } else if (action == "step") {
            int kind;
            int32_t aim, post;
            bool modern;
            TrajectoryPosition player;
            TrajectoryPosition point;
            Module39Cell ray_cell;
            bool ray_present;
            std::cin >> kind >> interaction.hit.cell[0] >> interaction.hit.cell[1] >> interaction.hit.cell[2]
                     >> interaction.face >> interaction.blocking >> modern
                     >> player[0] >> player[1] >> player[2]
                     >> interaction.eye[0] >> interaction.eye[1] >> interaction.eye[2]
                     >> ray_present >> ray_cell[0] >> ray_cell[1] >> ray_cell[2] >> point[0] >> point[1] >> point[2]
                     >> interaction.entity_point[0] >> interaction.entity_point[1] >> interaction.entity_point[2]
                     >> aim >> post;
            interaction.hit.kind = static_cast<Module39HitKind>(kind);
            interaction.ray.reset();
            interaction.ray_point.reset();
            interaction.reads.clear();
            if (ray_present) {
                interaction.ray = ray_cell;
                interaction.ray_point = point;
            }
            bool obstruction_skipped;
            const auto result = targets.phase_one(queries, player, modern, &obstruction_skipped);
            bool advanced = result == Module39TargetStep::advance;
            if (result == Module39TargetStep::use) {
                advanced = !targets.finish_use(aim, post);
            }
            std::cout << static_cast<int>(result) << ' ' << targets.post_use_pending() << ' '
                      << obstruction_skipped << ' ' << advanced << ' ';
            print_target(targets.current());
            std::cout << '\n';
        } else if (action == "obstruction") {
            Module39Target target{};
            size_t actor_count;
            std::cin >> target.cell[0] >> target.cell[1] >> target.cell[2] >> target.face >> actor_count;
            std::vector<Module39ActorBounds> actors(actor_count);
            for (auto& actor : actors) {
                for (auto* point : {&actor.bounds.minimum, &actor.bounds.maximum}) {
                    std::cin >> (*point)[0] >> (*point)[1] >> (*point)[2];
                }
                std::cin >> actor.related_to_player;
            }
            std::cout << module39_target_obstruction(target, actors) << '\n';
        } else {
            return 1;
        }
    }
}
