#include "KDumpSystem.hh"

#include "host/SceneCreatorDynamic.hh"

#include <abstract/File.hh>
#include <egg/core/Heap.hh>

#include <game/kart/KartCollide.hh>
#include <game/kart/KartMove.hh>
#include <game/kart/KartObject.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/kart/KartState.hh>
#include <game/system/RaceManager.hh>

#include <cstring>
#include <iomanip>
#include <sstream>

namespace Kinoko {

// Version 2: columns 0-66 are EXACTLY the 67-field Dolphin recorder layout
// (mkw-racer train/features.py STATE_FIELDS), so the training feature code consumes
// Kinoko dumps and Dolphin captures interchangeably. Columns 67-74 are Kinoko extras:
// stage, rm_timer, countdown, wrong_way, jugem, speed_ratio_capped, hop_stick_x, ext_vel_norm.
static constexpr u32 KDMP_VERSION = 2;
static constexpr u32 KDMP_ROW_FLOATS = 75;

/// @brief Initializes the system.
void KDumpSystem::init() {
    ASSERT(m_currentGhostFileName);
    ASSERT(m_currentRawGhost);
    ASSERT(m_currentGhost);
    ASSERT(m_outFile);

    auto *sceneCreator = EGG::egg_new<Host::SceneCreatorDynamic>();
    m_sceneMgr = EGG::egg_new<EGG::SceneManager>(sceneCreator);

    System::RaceConfig::RegisterInitCallback(OnInit, nullptr);

    m_sceneMgr->changeScene(0);
}

/// @brief Executes a frame, then records the post-frame state.
void KDumpSystem::calc() {
    m_sceneMgr->calc();
    writeFrameRow();
    ++m_frameIdx;
}

/// @brief Executes a run: replay the ghost, dumping state each frame.
bool KDumpSystem::run() {
    // Header: magic, version, floats per row, reserved
    fwrite("KDMP", 1, 4, m_outFile);
    u32 header[3] = {KDMP_VERSION, KDMP_ROW_FLOATS, 0};
    fwrite(header, sizeof(u32), 3, m_outFile);

    while (!calcEnd()) {
        calc();
    }

    bool ok = success();

    fflush(m_outFile);
    fclose(m_outFile);
    m_outFile = nullptr;

    return ok;
}

/// @brief Parses options: -g <ghost.rkg> -o <out.bin>
void KDumpSystem::parseOptions(int argc, char **argv) {
    for (int i = 0; i < argc; ++i) {
        if (::strcmp(argv[i], "-g") == 0 && i + 1 < argc) {
            m_currentGhostFileName = argv[++i];
            m_currentRawGhost = Abstract::File::Load(m_currentGhostFileName, m_currentRawGhostSize);

            if (m_currentRawGhostSize < System::RKG_HEADER_SIZE ||
                    m_currentRawGhostSize > sizeof(System::RawGhostFile)) {
                PANIC("File cannot be a ghost! Check the file size.");
            }

            // Creating the raw ghost file validates it
            System::RawGhostFile file = System::RawGhostFile(m_currentRawGhost);

            m_currentGhost = EGG::egg_new<System::GhostFile>(file);
            ASSERT(m_currentGhost);
        } else if (::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            m_outFileName = argv[++i];
        } else {
            WARN("Unknown dump option: %s", argv[i]);
        }
    }

    if (!m_currentGhostFileName) {
        PANIC("Expected -g <ghost.rkg>!");
    }
    if (!m_outFileName) {
        PANIC("Expected -o <out.bin>!");
    }

    // Open now (before any scene runs) so no allocation happens mid-race beyond stdio's buffer.
    m_outFile = fopen(m_outFileName, "wb");
    if (!m_outFile) {
        PANIC("Cannot open output file: %s", m_outFileName);
    }
}

KDumpSystem *KDumpSystem::CreateInstance() {
    ASSERT(!s_instance);
    s_instance = EGG::egg_new<KDumpSystem>();
    return static_cast<KDumpSystem *>(s_instance);
}

void KDumpSystem::DestroyInstance() {
    ASSERT(s_instance);
    auto *instance = s_instance;
    s_instance = nullptr;
    EGG::egg_delete(instance);
}

KDumpSystem::KDumpSystem()
    : m_currentGhostFileName(nullptr), m_currentGhost(nullptr), m_currentRawGhost(nullptr),
      m_currentRawGhostSize(0), m_outFileName(nullptr), m_outFile(nullptr), m_frameIdx(0),
      m_rowsWritten(0), m_lastItemBit(false), m_itemUses(0) {}

KDumpSystem::~KDumpSystem() {
    if (s_instance) {
        s_instance = nullptr;
        WARN("KDumpSystem instance not explicitly handled!");
    }

    if (m_outFile) {
        fclose(m_outFile);
    }

    EGG::egg_delete(m_sceneMgr);
    EGG::egg_delete(m_currentGhost);
    EGG::egg_free(const_cast<u8 *>(m_currentRawGhost));
}

/// @brief Same termination condition as KReplaySystem.
bool KDumpSystem::calcEnd() const {
    constexpr u16 MAX_MINUTE_COUNT = 10;

    const auto *raceManager = System::RaceManager::Instance();
    if (raceManager->stage() == System::RaceManager::Stage::FinishGlobal) {
        return true;
    }

    if (raceManager->timerManager().currentTimer().min >= MAX_MINUTE_COUNT) {
        return true;
    }

    return false;
}

/// @brief Validates the replay finished and the final/lap timers match the ghost header.
bool KDumpSystem::success() const {
    auto format = [](const System::Timer &timer) {
        std::ostringstream oss;
        oss << std::setw(2) << std::setfill('0') << static_cast<u32>(timer.min) << ":"
            << std::setw(2) << std::setfill('0') << static_cast<u32>(timer.sec) << "."
            << std::setw(3) << std::setfill('0') << static_cast<u32>(timer.mil);
        return oss.str();
    };

    m_sceneMgr->currentScene()->heap()->enableAllocation();

    const auto *raceManager = System::RaceManager::Instance();
    if (raceManager->stage() != System::RaceManager::Stage::FinishGlobal) {
        REPORT("KDMP fail frames=%u rows=%u reason=unfinished", m_frameIdx, m_rowsWritten);
        return false;
    }

    const auto &player = raceManager->player();
    if (m_currentGhost->raceTimer() != player.raceTimer()) {
        REPORT("KDMP fail frames=%u rows=%u reason=final_timer_desync expected=%s got=%s",
                m_frameIdx, m_rowsWritten, format(m_currentGhost->raceTimer()).c_str(),
                format(player.raceTimer()).c_str());
        return false;
    }

    for (size_t i = 0; i < 3; ++i) {
        if (m_currentGhost->lapTimer(i) != player.getLapSplit(i + 1)) {
            REPORT("KDMP fail frames=%u rows=%u reason=lap%zu_timer_desync", m_frameIdx,
                    m_rowsWritten, i + 1);
            return false;
        }
    }

    REPORT("KDMP ok frames=%u rows=%u finish=%s", m_frameIdx, m_rowsWritten,
            format(player.raceTimer()).c_str());
    return true;
}

/// @brief Appends one state row for the frame that just executed. No-op until race actors exist.
void KDumpSystem::writeFrameRow() {
    const auto *raceManager = System::RaceManager::Instance();
    const auto *objectManager = Kart::KartObjectManager::Instance();
    if (!raceManager || !objectManager) {
        return;
    }

    const Kart::KartObject *obj = objectManager->object(0);
    if (!obj) {
        return;
    }

    const auto &player = raceManager->player();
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

    // surface_properties in the GAME's raw bit layout (what the Dolphin recorder stores and
    // train/features.py SURF_BITS decodes), rebuilt from Kinoko signals. Calibrated against a
    // Dolphin capture of the same ghost (LC canonical, 4688 frames):
    //   0x1000 <- surfaceFlags raw bit 12: exact match (1.0000)
    //   0x40   <- BoostOffroadInvincibility | kclSpeedFactor < 0.999: 0.996 match
    //   0x100  <- no matching Kinoko signal found (their GroundBoostPanelOrRamp is a different
    //            bit); left 0 pending calibration on a boost-panel track
    // Wall / SolidOOB / BoostRamp / Trickable map by semantics (never set in the LC probe).
    u32 surface = 0;
    surface |= surf(Kart::KartCollide::eSurfaceFlags::Wall) ? 0x1 : 0;
    surface |= surf(Kart::KartCollide::eSurfaceFlags::SolidOOB) ? 0x2 : 0;
    surface |= surf(Kart::KartCollide::eSurfaceFlags::BoostRamp) ? 0x10 : 0;
    constexpr Field::KCLTypeMask OFFROAD_MASK = KCL_TYPE_BIT(COL_TYPE_WEAK_OFF_ROAD) |
            KCL_TYPE_BIT(COL_TYPE_OFF_ROAD) | KCL_TYPE_BIT(COL_TYPE_HEAVY_OFF_ROAD);
    surface |= (obj->collisionData().closestFloorFlags & OFFROAD_MASK) ? 0x40 : 0;
    surface |= surf(Kart::KartCollide::eSurfaceFlags::Trickable) ? 0x800 : 0;
    surface |= (collide->surfaceFlags().getDirect() & (1u << 12)) ? 0x1000 : 0;

    // "none" sentinels: the Dolphin field is u32 0xFFFFFFFF, which features.py folds into the
    // same bucket as 0. f32 cannot hold 0xFFFFFFFF exactly, so emit 0 for none (same feature).
    s32 rampType = state->boostRampType();
    s32 jumpPad = state->jumpPadVariant();

    // Inputs the engine consumed this frame. The processed `buttons` word carries the rkg
    // bit meanings (calibrated: bit0 accel 0.9996, bit2 item 0.9985 vs the Dolphin capture's
    // decode_RKG columns); buttonsRaw stays 0 during ghost playback. brakedrift is the
    // controller byte's derived brake bit: B & !A (decision 0005).
    u32 buttons = 0;
    u32 buttonsRaw = 0;
    f32 sxRaw = 7.0f, syRaw = 7.0f, trick = 0.0f;
    if (pad) {
        const auto &in = pad->currentState();
        buttons = in.buttons;
        buttonsRaw = in.buttonsRaw;
        sxRaw = static_cast<f32>(in.stickXRaw);
        syRaw = static_cast<f32>(in.stickYRaw);
        trick = static_cast<f32>(static_cast<u32>(in.trick));
    }
    u32 inAccel = buttons & 1;
    u32 inBrake = (buttons >> 1) & 1;
    u32 inItem = (buttons >> 2) & 1;
    u32 inDrift = (buttons >> 3) & 1;
    u32 inBrakeDrift = inBrake & (1 - inAccel);

    // TT loadout: 3 mushrooms; count falls on each item press edge (matches the recorder).
    if (inItem && !m_lastItemBit && m_itemUses < 3) {
        ++m_itemUses;
    }
    m_lastItemBit = inItem != 0;
    f32 itemCount = static_cast<f32>(3 - m_itemUses);
    f32 itemType = m_itemUses < 3 ? 5.0f : 20.0f;

    u32 boostType = (boost.active(Kart::KartBoost::Type::AllMt) ? 1u : 0u) |
            (boost.active(Kart::KartBoost::Type::MushroomAndBoostPanel) ? 2u : 0u) |
            (boost.active(Kart::KartBoost::Type::TrickAndZipper) ? 4u : 0u);

    f32 row[KDMP_ROW_FLOATS] = {
            // [0-3] n, foi, race_state, frame_counter
            static_cast<f32>(m_rowsWritten),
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
            // [34-38] spare slots (ks_bitfield* is not consumed by features): calibration
            // probes — packed ground/collision candidates, raw surface flags, both button words
            static_cast<f32>((status.onBit(Kart::eStatus::TouchingGround) ? 1u : 0u) |
                    (status.onBit(Kart::eStatus::AnyWheelCollision) ? 2u : 0u) |
                    (status.onBit(Kart::eStatus::AllWheelsCollision) ? 4u : 0u) |
                    (status.onBit(Kart::eStatus::VehicleBodyFloorCollision) ? 8u : 0u) |
                    (status.onBit(Kart::eStatus::Hop) ? 16u : 0u) |
                    (status.onBit(Kart::eStatus::MushroomBoost) ? 32u : 0u)),
            static_cast<f32>(collide->surfaceFlags().getDirect()),
            pad ? static_cast<f32>(pad->currentState().buttons) : 0.0f,
            static_cast<f32>(buttonsRaw),
            static_cast<f32>((status.onBit(Kart::eStatus::CollidingOffroad) ? 1u : 0u) |
                    (status.onBit(Kart::eStatus::StickyRoad) ? 2u : 0u) |
                    (status.onBit(Kart::eStatus::RejectRoad) ? 4u : 0u) |
                    (status.onBit(Kart::eStatus::Trickable) ? 8u : 0u) |
                    (status.onBit(Kart::eStatus::BoostOffroadInvincibility) ? 16u : 0u) |
                    (status.onBit(Kart::eStatus::Boost) ? 32u : 0u) |
                    (move->kclRotFactor() < 0.999f ? 64u : 0u)),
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
            // [49-55] race progress; rank/respawn constants for TT
            player.raceCompletion(),
            player.raceCompletion(),
            player.lapCompletion(),
            static_cast<f32>(player.currentLap()),
            static_cast<f32>(player.checkpointId()),
            1.0f,
            obj->isInRespawn() ? 1.0f : 0.0f,
            // [56-58] rmp_flags, item_type, item_count
            0.0f, itemType, itemCount,
            // [59-66] in_*: rkg-bit meanings + raw stick as -7..7 + trick as dpad
            static_cast<f32>(inAccel),
            static_cast<f32>(inBrake),
            static_cast<f32>(inItem),
            static_cast<f32>(inDrift),
            static_cast<f32>(inBrakeDrift),
            sxRaw - 7.0f,
            syRaw - 7.0f,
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

    fwrite(row, sizeof(f32), KDMP_ROW_FLOATS, m_outFile);
    ++m_rowsWritten;
}

/// @brief Initializes the race configuration as needed for replays.
void KDumpSystem::OnInit(System::RaceConfig *config, void * /* arg */) {
    config->setGhost(Instance()->m_currentRawGhost);
    config->raceScenario().players[0].type = System::RaceConfig::Player::Type::Ghost;
}

} // namespace Kinoko
