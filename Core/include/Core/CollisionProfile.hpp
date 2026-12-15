#pragma once

#include "Core/Types.hpp"
#include <array>
#include <cstddef>
#include <string>

namespace StrataEngine {

enum class CollisionChannel : u8 {
    WorldStatic  = 0,
    WorldDynamic = 1,
    Pawn         = 2,
    PhysicsBody  = 3,
    Trigger      = 4,
    Projectile   = 5,
    Visibility   = 6,
    Interactable = 7,
    Count        = 8
};

static constexpr size_t kCollisionChannelCount = static_cast<size_t>(CollisionChannel::Count);

enum class CollisionResponse : u8 {
    Ignore  = 0,
    Overlap = 1,
    Block   = 2
};

enum class CollisionPreset : u8 {
    BlockAll          = 0,
    BlockAllDynamic   = 1,
    OverlapAllDynamic = 2,
    TriggerVolume     = 3,
    Pawn              = 4,
    PhysicsProp       = 5,
    Projectile        = 6,
    NoCollision       = 7,
    Custom            = 8
};

inline const char* CollisionChannelName(CollisionChannel ch) noexcept {
    switch (ch) {
        case CollisionChannel::WorldStatic:  return "WorldStatic";
        case CollisionChannel::WorldDynamic: return "WorldDynamic";
        case CollisionChannel::Pawn:         return "Pawn";
        case CollisionChannel::PhysicsBody:  return "PhysicsBody";
        case CollisionChannel::Trigger:      return "Trigger";
        case CollisionChannel::Projectile:   return "Projectile";
        case CollisionChannel::Visibility:   return "Visibility";
        case CollisionChannel::Interactable: return "Interactable";
        default:                             return "WorldStatic";
    }
}

inline const char* CollisionResponseName(CollisionResponse r) noexcept {
    switch (r) {
        case CollisionResponse::Ignore:  return "Ignore";
        case CollisionResponse::Overlap: return "Overlap";
        case CollisionResponse::Block:   return "Block";
        default:                         return "Block";
    }
}

inline const char* CollisionPresetName(CollisionPreset p) noexcept {
    switch (p) {
        case CollisionPreset::BlockAll:          return "BlockAll";
        case CollisionPreset::BlockAllDynamic:   return "BlockAllDynamic";
        case CollisionPreset::OverlapAllDynamic: return "OverlapAllDynamic";
        case CollisionPreset::TriggerVolume:     return "TriggerVolume";
        case CollisionPreset::Pawn:              return "Pawn";
        case CollisionPreset::PhysicsProp:       return "PhysicsProp";
        case CollisionPreset::Projectile:        return "Projectile";
        case CollisionPreset::NoCollision:       return "NoCollision";
        case CollisionPreset::Custom:            return "Custom";
        default:                                 return "BlockAll";
    }
}

struct CollisionProfile {
    CollisionPreset  preset                   = CollisionPreset::BlockAll;
    CollisionChannel objectChannel            = CollisionChannel::WorldDynamic;
    bool             generateOverlapEvents    = true;
    bool             notifyRigidBodyCollision = true;

    std::array<CollisionResponse, kCollisionChannelCount> responses = {
        CollisionResponse::Block,   // WorldStatic
        CollisionResponse::Block,   // WorldDynamic
        CollisionResponse::Block,   // Pawn
        CollisionResponse::Block,   // PhysicsBody
        CollisionResponse::Overlap, // Trigger
        CollisionResponse::Block,   // Projectile
        CollisionResponse::Block,   // Visibility
        CollisionResponse::Ignore   // Interactable
    };

    CollisionResponse GetResponse(CollisionChannel ch) const noexcept {
        const size_t idx = static_cast<size_t>(ch);
        if (idx >= kCollisionChannelCount) return CollisionResponse::Ignore;
        return responses[idx];
    }

    void SetResponse(CollisionChannel ch, CollisionResponse resp) noexcept {
        const size_t idx = static_cast<size_t>(ch);
        if (idx < kCollisionChannelCount) {
            responses[idx] = resp;
            preset = CollisionPreset::Custom;
        }
    }

    void SetAllResponses(CollisionResponse resp) noexcept {
        responses.fill(resp);
    }

    void ApplyPreset(CollisionPreset newPreset) noexcept {
        preset = newPreset;
        switch (newPreset) {
            case CollisionPreset::BlockAll:
                objectChannel = CollisionChannel::WorldStatic;
                SetAllResponses(CollisionResponse::Block);
                responses[static_cast<size_t>(CollisionChannel::Trigger)]      = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Interactable)] = CollisionResponse::Ignore;
                break;

            case CollisionPreset::BlockAllDynamic:
                objectChannel = CollisionChannel::WorldDynamic;
                SetAllResponses(CollisionResponse::Block);
                responses[static_cast<size_t>(CollisionChannel::Trigger)]      = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Interactable)] = CollisionResponse::Ignore;
                break;

            case CollisionPreset::OverlapAllDynamic:
                objectChannel = CollisionChannel::WorldDynamic;
                SetAllResponses(CollisionResponse::Overlap);
                responses[static_cast<size_t>(CollisionChannel::Visibility)]   = CollisionResponse::Ignore;
                responses[static_cast<size_t>(CollisionChannel::Interactable)] = CollisionResponse::Ignore;
                generateOverlapEvents = true;
                break;

            case CollisionPreset::TriggerVolume:
                objectChannel = CollisionChannel::Trigger;
                SetAllResponses(CollisionResponse::Ignore);
                responses[static_cast<size_t>(CollisionChannel::WorldDynamic)] = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Pawn)]         = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::PhysicsBody)]  = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Projectile)]   = CollisionResponse::Overlap;
                generateOverlapEvents = true;
                notifyRigidBodyCollision = false;
                break;

            case CollisionPreset::Pawn:
                objectChannel = CollisionChannel::Pawn;
                SetAllResponses(CollisionResponse::Block);
                responses[static_cast<size_t>(CollisionChannel::Trigger)]      = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Interactable)] = CollisionResponse::Overlap;
                break;

            case CollisionPreset::PhysicsProp:
                objectChannel = CollisionChannel::PhysicsBody;
                SetAllResponses(CollisionResponse::Block);
                responses[static_cast<size_t>(CollisionChannel::Trigger)]      = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Interactable)] = CollisionResponse::Block;
                break;

            case CollisionPreset::Projectile:
                objectChannel = CollisionChannel::Projectile;
                SetAllResponses(CollisionResponse::Block);
                responses[static_cast<size_t>(CollisionChannel::Trigger)]      = CollisionResponse::Overlap;
                responses[static_cast<size_t>(CollisionChannel::Visibility)]   = CollisionResponse::Ignore;
                responses[static_cast<size_t>(CollisionChannel::Interactable)] = CollisionResponse::Ignore;
                break;

            case CollisionPreset::NoCollision:
                SetAllResponses(CollisionResponse::Ignore);
                generateOverlapEvents = false;
                notifyRigidBodyCollision = false;
                break;

            case CollisionPreset::Custom:
            default:
                break;
        }
    }

    static CollisionResponse ResolvePairResponse(const CollisionProfile& a, const CollisionProfile& b) noexcept {
        const CollisionResponse rA = a.GetResponse(b.objectChannel);
        const CollisionResponse rB = b.GetResponse(a.objectChannel);
        if (rA == CollisionResponse::Ignore || rB == CollisionResponse::Ignore) {
            return CollisionResponse::Ignore;
        }
        if (rA == CollisionResponse::Overlap || rB == CollisionResponse::Overlap) {
            return CollisionResponse::Overlap;
        }
        return CollisionResponse::Block;
    }
};

} // namespace StrataEngine
