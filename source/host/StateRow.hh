#pragma once

#include <Common.hh>

#include <cmath>

#include <game/kart/KartCollide.hh>
#include <game/kart/KartMove.hh>
#include <game/kart/KartObject.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/kart/KartState.hh>
#include <game/system/RaceManager.hh>

namespace Kinoko::Host {

// Row layout shared by the dump and race host modes ("KDMP"/"KRCE" v2):
// columns 0-66 are EXACTLY the 67-field Dolphin recorder layout (mkw-racer
// train/features.py STATE_FIELDS); columns 67-74 are Kinoko extras:
// stage, rm_timer, countdown, wrong_way, jugem, speed_ratio_capped, hop_stick_x, ext_vel_norm.
// Field calibrations are documented in mkw-racer docs/decisions/0007-kinoko-parity-gate.md.
static constexpr u32 STATE_ROW_FLOATS = 75;

/// @brief Fills per-frame state rows; carries the tiny bit of cross-frame state (row count,
/// TT mushroom tracking) the row needs.
struct StateRowWriter {
    u32 rows = 0;
    bool lastItemBit = false;
    u32 itemUses = 0;

    /// @return false while race actors don't exist yet (menu/setup frames).
    bool fill(f32 *row, size_t kartIdx = 0) {
        const auto *raceManager = System::RaceManager::Instance();
        const auto *objectManager = Kart::KartObjectManager::Instance();
        if (!raceManager || !objectManager) {
            return false;
        }

        const Kart::KartObject *obj = objectManager->object(kartIdx);
        if (!obj) {
            return false;
        }

        const auto &player = raceManager->player(kartIdx);
        const auto &status = obj->status();
        const Kart::KartMove *move = obj->move();
        const Kart::KartState *state = obj->state();
        const Kart::KartCollide *collide = obj->collide();
        const auto &boost = move->boost();
        const System::KPad *pad = player.inputs();

        auto surf = [&](Kart::KartCollide::eSurfaceFlags bit) -> bool {
            return collide->surfaceFlags().onBit(bit);
        };

        const EGG::Vector3f &pos = obj->pos();
        const EGG::Quatf &rot = obj->mainRot();
        const EGG::Vector3f &vel = obj->velocity();
        const EGG::Vector3f &intVel = obj->intVel();
        const EGG::Vector3f &extVel = obj->extVel();

        // surface_properties in the GAME's raw bit layout; see decision 0007 for calibration.
        u32 surface = 0;
        surface |= surf(Kart::KartCollide::eSurfaceFlags::Wall) ? 0x1 : 0;
        surface |= surf(Kart::KartCollide::eSurfaceFlags::SolidOOB) ? 0x2 : 0;
        surface |= surf(Kart::KartCollide::eSurfaceFlags::BoostRamp) ? 0x10 : 0;
        constexpr Field::KCLTypeMask OFFROAD_MASK = KCL_TYPE_BIT(COL_TYPE_WEAK_OFF_ROAD) |
                KCL_TYPE_BIT(COL_TYPE_OFF_ROAD) | KCL_TYPE_BIT(COL_TYPE_HEAVY_OFF_ROAD);
        surface |= (obj->collisionData().closestFloorFlags & OFFROAD_MASK) ? 0x40 : 0;
        surface |= surf(Kart::KartCollide::eSurfaceFlags::Trickable) ? 0x800 : 0;
        surface |= (collide->surfaceFlags().getDirect() & (1u << 12)) ? 0x1000 : 0;

        // "none" sentinels (u32 -1 in the game) fold to 0: features.py treats both as none.
        s32 rampType = state->boostRampType();
        s32 jumpPad = state->jumpPadVariant();

        // Stick as -7..7 comes from the processed float (exact: raw grid is n/7), because the
        // host controller path never fills the raw byte fields the ghost streams populate.
        u32 buttons = 0;
        f32 sx = 0.0f, sy = 0.0f, trick = 0.0f;
        if (pad) {
            const auto &in = pad->currentState();
            buttons = in.buttons;
            sx = std::round(in.stick.x * 7.0f);
            sy = std::round(in.stick.y * 7.0f);
            trick = static_cast<f32>(static_cast<u32>(in.trick));
        }
        u32 inAccel = buttons & 1;
        u32 inBrake = (buttons >> 1) & 1;
        u32 inItem = (buttons >> 2) & 1;
        u32 inDrift = (buttons >> 3) & 1;
        u32 inBrakeDrift = inBrake & (1 - inAccel);

        // TT loadout: 3 mushrooms; count falls on each item press edge.
        if (inItem && !lastItemBit && itemUses < 3) {
            ++itemUses;
        }
        lastItemBit = inItem != 0;

        u32 boostType = (boost.active(Kart::KartBoost::Type::AllMt) ? 1u : 0u) |
                (boost.active(Kart::KartBoost::Type::MushroomAndBoostPanel) ? 2u : 0u) |
                (boost.active(Kart::KartBoost::Type::TrickAndZipper) ? 4u : 0u);

        f32 vals[STATE_ROW_FLOATS] = {
                // [0-3] n, foi, race_state, frame_counter
                static_cast<f32>(rows),
                static_cast<f32>(raceManager->timer()),
                static_cast<f32>(static_cast<u32>(raceManager->stage())),
                static_cast<f32>(raceManager->timer()),
                // [4-10] pos, rot quaternion (x, y, z, w)
                pos.x, pos.y, pos.z,
                rot.v.x, rot.v.y, rot.v.z, rot.w,
                // [11-17] speed_norm, vel, int_vel
                vel.length(),
                vel.x, vel.y, vel.z,
                intVel.x, intVel.y, intVel.z,
                // [18-28] KartMove scalars
                obj->speed(),
                obj->softSpeedLimit(),
                move->kclSpeedFactor(),
                static_cast<f32>(static_cast<u32>(move->driftState())),
                static_cast<f32>(move->mtCharge()),
                static_cast<f32>(move->smtCharge()),
                static_cast<f32>(move->ssmtCharge()),
                static_cast<f32>(boost.timer(Kart::KartBoost::Type::AllMt)),
                static_cast<f32>(move->mushroomBoostTimer()),
                static_cast<f32>(move->wheelieFrames()),
                static_cast<f32>(move->wheelieCooldown()),
                // [29-33] airtime, turns, offroad invincibility, slipstream (TT: none)
                static_cast<f32>(state->airtime()),
                move->rawTurn(),
                move->realTurn(),
                static_cast<f32>(move->offroadInvincibility()),
                0.0f,
                // [34-38] spare/calibration slots (ks_bitfield*, unread by features)
                static_cast<f32>((status.onBit(Kart::eStatus::TouchingGround) ? 1u : 0u) |
                        (status.onBit(Kart::eStatus::AnyWheelCollision) ? 2u : 0u) |
                        (status.onBit(Kart::eStatus::AllWheelsCollision) ? 4u : 0u) |
                        (status.onBit(Kart::eStatus::VehicleBodyFloorCollision) ? 8u : 0u) |
                        (status.onBit(Kart::eStatus::Hop) ? 16u : 0u) |
                        (status.onBit(Kart::eStatus::MushroomBoost) ? 32u : 0u)),
                static_cast<f32>(collide->surfaceFlags().getDirect()),
                static_cast<f32>(buttons),
                static_cast<f32>((status.onBit(Kart::eStatus::CollidingOffroad) ? 1u : 0u) |
                        (status.onBit(Kart::eStatus::StickyRoad) ? 2u : 0u) |
                        (status.onBit(Kart::eStatus::RejectRoad) ? 4u : 0u) |
                        (status.onBit(Kart::eStatus::Trickable) ? 8u : 0u) |
                        (status.onBit(Kart::eStatus::BoostOffroadInvincibility) ? 16u : 0u) |
                        (status.onBit(Kart::eStatus::Boost) ? 32u : 0u)),
                0.0f,
                // [39-44] start boost, ramp/jump-pad types, trickable timer, surface, respawn
                state->startBoostCharge(),
                static_cast<f32>(rampType < 0 ? 0 : rampType),
                static_cast<f32>(jumpPad < 0 ? 0 : jumpPad),
                static_cast<f32>(state->trickableTimer()),
                static_cast<f32>(surface),
                static_cast<f32>(move->respawnTimer()),
                // [45-48] boost timers by type + active mask
                static_cast<f32>(boost.timer(Kart::KartBoost::Type::AllMt)),
                static_cast<f32>(boost.timer(Kart::KartBoost::Type::MushroomAndBoostPanel)),
                static_cast<f32>(boost.timer(Kart::KartBoost::Type::TrickAndZipper)),
                static_cast<f32>(boostType),
                // [49-55] race progress; rank/respawn conventions for TT
                player.raceCompletion(),
                player.raceCompletion(),
                player.lapCompletion(),
                static_cast<f32>(player.currentLap()),
                static_cast<f32>(player.checkpointId()),
                1.0f,
                obj->isInRespawn() ? 1.0f : 0.0f,
                // [56-58] rmp_flags, item_type, item_count
                0.0f,
                itemUses < 3 ? 5.0f : 20.0f,
                static_cast<f32>(3 - itemUses),
                // [59-66] in_*: rkg-bit meanings + raw stick as -7..7 + trick as dpad
                static_cast<f32>(inAccel),
                static_cast<f32>(inBrake),
                static_cast<f32>(inItem),
                static_cast<f32>(inDrift),
                static_cast<f32>(inBrakeDrift),
                sx,
                sy,
                trick,
                // [67-74] Kinoko extras
                static_cast<f32>(static_cast<u32>(raceManager->stage())),
                static_cast<f32>(raceManager->timer()),
                static_cast<f32>(raceManager->getCountdownTimer()),
                player.drivingWrongWay() ? 1.0f : 0.0f,
                static_cast<f32>(player.jugemId()),
                obj->speedRatioCapped(),
                static_cast<f32>(obj->hopStickX()),
                extVel.length(),
        };

        for (u32 i = 0; i < STATE_ROW_FLOATS; ++i) {
            row[i] = vals[i];
        }
        ++rows;
        return true;
    }
};

} // namespace Kinoko::Host
