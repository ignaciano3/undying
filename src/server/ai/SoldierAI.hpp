#pragma once

#include "SimTypes.hpp"

namespace undying::server::ai {

/// Pure decision output produced by an `ISoldierController` for one simulation tick.
struct SoldierIntent {
    float move_x = 0.0f;
    float move_y = 0.0f;
    bool sprint = false;

    bool has_facing = false;
    bool facing_right = true;
    bool lock_facing_after_move = false;

    bool heal_self = false;

    bool shove = false;
    bool has_shove_facing = false;
    bool shove_facing_right = true;

    bool interact = false;
    bool shoot = false;

    bool use_ability = false;
    bool has_smoke_selection = false;
    bool select_smoke = false;
    float throw_charge = 0.0f;

    bool track_stuck = false;
    bool allow_stuck_teleport = false;
    Vec3 stuck_teleport_dest{};
};

/// Interface for soldier bot decision policies (heuristic, scripted, or learned).
class ISoldierController {
public:
    virtual ~ISoldierController() = default;

    /// Computes this tick's action intent for `bot` from read-only `world` state.
    virtual SoldierIntent decide(const SimWorldView& world, const SimActor& bot, ActorAIState& ai_state, float dt,
                                 float depth_ratio) = 0;
};

/// Default rule-based soldier bot controller preserving co-op formation, rescue, revive,
/// combat engagement, and signature ability heuristics.
class HeuristicSoldierAI final : public ISoldierController {
public:
    SoldierIntent decide(const SimWorldView& world, const SimActor& bot, ActorAIState& ai_state, float dt,
                         float depth_ratio) override;

private:
    bool try_smoke_for_revive(const SimWorldView& world, const SimActor& bot, const SimActor& downed_ally,
                              ActorAIState& ai_state, SoldierIntent& intent) const;
    bool try_use_ability(const SimWorldView& world, const SimActor& bot, const SimActor* primary_target,
                         ActorAIState& ai_state, SoldierIntent& intent) const;
};

} // namespace undying::server::ai
