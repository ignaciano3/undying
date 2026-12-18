#pragma once

#include "SimTypes.hpp"

#include <cstdint>

namespace undying::server::ai {

/// Discrete tactical action emitted by an `IEnemyController` for one simulation tick.
enum class EnemyActionKind : std::uint8_t {
    Idle = 0,
    Patrol,
    Move,
    MeleeAttack,
    WitchScream,
    StartLeapTelegraph,
    ContinueLeapTelegraph,
    StartChargeTelegraph,
    ContinueChargeTelegraph,
    ChargeStep,
    VenomSpray,
    VenomSpit,
};

/// Pure decision output produced by an `IEnemyController` for one simulation tick.
struct EnemyIntent {
    EnemyActionKind action = EnemyActionKind::Idle;
    bool become_alerted = false;
    bool has_facing = false;
    bool facing_right = true;
    bool guarding = false;

    float move_x = 0.0f;
    float move_y = 0.0f;
    bool use_run_speed = false;

    std::uint32_t target_entity_id = 0;
    float target_dx = 0.0f;
    float target_dy = 0.0f;
    float telegraph_duration = 0.0f;
    bool target_depth_aligned = false;
    float target_abs_dx = 0.0f;
};

/// Interface for enemy AI decision policies (heuristic, scripted, or learned).
class IEnemyController {
public:
    virtual ~IEnemyController() = default;

    /// Computes this tick's action intent for `enemy` from read-only `world` state.
    virtual EnemyIntent decide(const SimWorldView& world, const SimActor& enemy, const EnemyDef& edef,
                               ActorAIState& ai_state, float dt, float depth_ratio) = 0;
};

/// Default rule-based enemy AI controller covering common infected and all special profiles.
class HeuristicEnemyAI final : public IEnemyController {
public:
    EnemyIntent decide(const SimWorldView& world, const SimActor& enemy, const EnemyDef& edef,
                       ActorAIState& ai_state, float dt, float depth_ratio) override;
};

} // namespace undying::server::ai
