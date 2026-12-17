#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace undying {

enum class StatId : std::uint8_t {
    MaxHealth = 0,
    WalkSpeed,
    SprintSpeed,
    WeaponDamage,
    ReloadTime,
    MagazineCapacity,
    ReserveCapacity,
    ShoveCooldown,
    ShoveKnockback,
    ReviveTime,
    GrenadeRadius,
    SkillCooldown,
    Count
};

enum class ModifierSource : std::uint8_t {
    BaseConfig = 0,
    TemporaryBuff,
    SkillNode,
    Equipment,
    Difficulty
};

struct StatModifier {
    std::string id;
    StatId stat = StatId::MaxHealth;
    ModifierSource source = ModifierSource::TemporaryBuff;
    float flat = 0.0f;
    float multiplier = 1.0f;
};

/// Evaluates effective gameplay stats as:
///   effective = (base + sum(flat_bonuses)) * product(multipliers)
/// Shared by base YAML configs, temporary buffs (e.g., Pain Pills),
/// difficulty scaling, and future skill-tree nodes.
class StatBlock {
public:
    void set_base(StatId stat, float value) noexcept {
        base_[index(stat)] = value;
    }

    float base(StatId stat) const noexcept {
        return base_[index(stat)];
    }

    void add_modifier(StatModifier mod) {
        remove_modifier(mod.id);
        modifiers_.push_back(std::move(mod));
    }

    bool remove_modifier(std::string_view id) {
        const auto prev_size = modifiers_.size();
        std::erase_if(modifiers_, [id](const StatModifier& m) { return m.id == id; });
        return modifiers_.size() != prev_size;
    }

    void remove_by_source(ModifierSource source) {
        std::erase_if(modifiers_, [source](const StatModifier& m) { return m.source == source; });
    }

    void clear_modifiers() noexcept {
        modifiers_.clear();
    }

    float evaluate(StatId stat) const noexcept {
        float flat_sum = 0.0f;
        float mult_prod = 1.0f;
        for (const auto& m : modifiers_) {
            if (m.stat == stat) {
                flat_sum += m.flat;
                mult_prod *= m.multiplier;
            }
        }
        return (base_[index(stat)] + flat_sum) * mult_prod;
    }

    const std::vector<StatModifier>& modifiers() const noexcept {
        return modifiers_;
    }

private:
    static constexpr std::size_t index(StatId stat) noexcept {
        return static_cast<std::size_t>(stat);
    }

    std::array<float, static_cast<std::size_t>(StatId::Count)> base_{};
    std::vector<StatModifier> modifiers_;
};

} // namespace undying
