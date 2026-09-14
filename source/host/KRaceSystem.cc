#include "KRaceSystem.hh"

#include "host/SceneCreatorDynamic.hh"

#include <abstract/File.hh>
#include <egg/core/Heap.hh>

#include <game/kart/KartObjectManager.hh>

#include <game/system/KPadDirector.hh>
#include <game/system/RaceManager.hh>

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace Kinoko {

/// @brief Initializes the system.
void KRaceSystem::init() {
    ASSERT(m_baseGhostFileName);
    ASSERT(m_baseRawGhost);

    auto *sceneCreator = EGG::egg_new<Host::SceneCreatorDynamic>();
    m_sceneMgr = EGG::egg_new<EGG::SceneManager>(sceneCreator);

    System::RaceConfig::RegisterInitCallback(OnInit, nullptr);

    m_sceneMgr->changeScene(0);
}

/// @brief Executes a frame, then refreshes the cached post-frame state row for every kart.
void KRaceSystem::calc() {
    m_sceneMgr->calc();

    // Kart 0 gates the batch: if the policy's row is not ready the frame is not reportable,
    // and a partial batch would desynchronise the parent's fixed-size read.
    m_haveRow = m_writers[0].fill(m_rows[0], 0);
    if (!m_haveRow) {
        return;
    }
    for (size_t i = 1; i <= m_opponentCount; ++i) {
        if (!m_writers[i].fill(m_rows[i], i)) {
            m_haveRow = false;
            return;
        }
    }
}

/// @brief Runs one episode over the stdin/stdout protocol.
bool KRaceSystem::run() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    const u32 kartCount = static_cast<u32>(m_opponentCount + 1);
    u64 contactFrames = 0;
    u64 contactPairs = 0;

    fwrite("KRCE", 1, 4, stdout);
    u32 header[3] = {3, Host::STATE_ROW_FLOATS, kartCount};
    fwrite(header, sizeof(u32), 3, stdout);
    fflush(stdout);

    u32 prefixCount = 0;
    if (fread(&prefixCount, sizeof(u32), 1, stdin) != 1) {
        return false;
    }
    if (prefixCount > 60 * 60 * 10) {   // ten minutes of frames; anything more is a bad parent
        PANIC("Unreasonable prefix count: %u", prefixCount);
    }

    u32 prefixUsed = 0;
    s8 a[8];
    while (!calcEnd()) {
        if (raceReady()) {
            if (prefixUsed < prefixCount) {
                if (fread(a, 1, 8, stdin) != 8) {
                    return false;       // parent died mid-prefix
                }
                ++prefixUsed;
                applyAction(a);
            } else {
                if (m_haveRow) {
                    fwrite(m_rows, sizeof(f32), Host::STATE_ROW_FLOATS * kartCount, stdout);
                    fflush(stdout);
                }
                if (fread(a, 1, 8, stdin) != 8) {
                    break;              // EOF: parent is done with this episode
                }
                applyAction(a);
            }
        }
        calc();
        if (Kart::KartObjectManager::ContactEnabled()) {
            size_t n = Kart::KartObjectManager::Instance()->contactCount();
            if (n > 0) {
                ++contactFrames;
                contactPairs += n;
            }
        }
    }

    if (Kart::KartObjectManager::ContactEnabled()) {
        fprintf(stderr, "KRCE contact: %llu frames with an overlap, %llu pair-overlaps total\n",
                static_cast<unsigned long long>(contactFrames),
                static_cast<unsigned long long>(contactPairs));
        fflush(stderr);
    }

    // Final post-race batch so the parent sees the terminal state.
    if (m_haveRow) {
        fwrite(m_rows, sizeof(f32), Host::STATE_ROW_FLOATS * kartCount, stdout);
        fflush(stdout);
    }
    return true;
}

/// @brief Parses options: -g <base.rkg> (course/character/vehicle source), -o <ghost.rkg>
/// repeated for each ghost opponent (up to MAX_KARTS - 1).
void KRaceSystem::parseOptions(int argc, char **argv) {
    for (int i = 0; i < argc; ++i) {
        if (::strcmp(argv[i], "-g") == 0 && i + 1 < argc) {
            m_baseGhostFileName = argv[++i];
            m_baseRawGhost = Abstract::File::Load(m_baseGhostFileName, m_baseRawGhostSize);

            if (m_baseRawGhostSize < System::RKG_HEADER_SIZE ||
                    m_baseRawGhostSize > sizeof(System::RawGhostFile)) {
                PANIC("File cannot be a ghost! Check the file size.");
            }
        } else if (::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            if (m_opponentCount >= MAX_KARTS - 1) {
                PANIC("Too many opponents: max %zu", MAX_KARTS - 1);
            }
            size_t k = m_opponentCount++;
            m_opponentFileNames[k] = argv[++i];
            size_t size = 0;
            m_rawOpponents[k] = Abstract::File::Load(m_opponentFileNames[k], size);

            if (size < System::RKG_HEADER_SIZE || size > sizeof(System::RawGhostFile)) {
                PANIC("Opponent file cannot be a ghost! Check the file size: %s",
                        m_opponentFileNames[k]);
            }
        } else if (::strcmp(argv[i], "--solo-spawn") == 0) {
            m_soloSpawn = true;
        } else if (::strcmp(argv[i], "--contact") == 0) {
            // Kart-vs-kart contact (decision 0060). DETECTION ONLY so far: overlapping pairs are
            // counted and reported, no force is applied, so this must NOT change any trajectory.
            Kart::KartObjectManager::SetContactEnabled(true);
        } else {
            WARN("Unknown race option: %s", argv[i]);
        }
    }

    if (!m_baseGhostFileName) {
        PANIC("Expected -g <base.rkg>!");
    }
}

KRaceSystem *KRaceSystem::CreateInstance() {
    ASSERT(!s_instance);
    s_instance = EGG::egg_new<KRaceSystem>();
    return static_cast<KRaceSystem *>(s_instance);
}

void KRaceSystem::DestroyInstance() {
    ASSERT(s_instance);
    auto *instance = s_instance;
    s_instance = nullptr;
    EGG::egg_delete(instance);
}

KRaceSystem::KRaceSystem()
    : m_baseGhostFileName(nullptr), m_baseRawGhost(nullptr), m_baseRawGhostSize(0),
      m_opponentCount(0), m_soloSpawn(false), m_haveRow(false) {
    m_opponentFileNames.fill(nullptr);
    m_rawOpponents.fill(nullptr);
}

KRaceSystem::~KRaceSystem() {
    if (s_instance) {
        s_instance = nullptr;
        WARN("KRaceSystem instance not explicitly handled!");
    }

    EGG::egg_delete(m_sceneMgr);
    EGG::egg_free(const_cast<u8 *>(m_baseRawGhost));
    for (size_t i = 0; i < m_opponentCount; ++i) {
        EGG::egg_free(const_cast<u8 *>(m_rawOpponents[i]));
    }
}

/// @brief Same termination condition as the replay/dump systems.
/// @warning With opponents this fires on FinishGlobal, i.e. once the SLOWEST kart is done.
/// Per-kart termination for the policy is the parent's job for now (it EOFs stdin); making
/// that native is tracked in decision 0058 as a follow-up.
bool KRaceSystem::calcEnd() const {
    constexpr u16 MAX_MINUTE_COUNT = 10;

    const auto *raceManager = System::RaceManager::Instance();
    if (!raceManager) {
        return false;
    }
    if (raceManager->stage() == System::RaceManager::Stage::FinishGlobal) {
        return true;
    }

    if (raceManager->timerManager().currentTimer().min >= MAX_MINUTE_COUNT) {
        return true;
    }

    return false;
}

/// @brief Inputs are consumed from the same frame ghost streams would start (stage >= Countdown).
bool KRaceSystem::raceReady() const {
    const auto *raceManager = System::RaceManager::Instance();
    return raceManager &&
            raceManager->isStageReached(System::RaceManager::Stage::Countdown) &&
            System::KPadDirector::Instance();
}

/// @brief Applies one action tuple to the host controller.
void KRaceSystem::applyAction(const s8 *a) {
    // (A, B, item, driftHold, brakeDrift, sx, sy, dpad) -> processed buttons + stick + trick.
    u16 buttons = static_cast<u16>((a[0] ? 0x1 : 0) | (a[1] ? 0x2 : 0) | (a[2] ? 0x4 : 0) |
            (a[3] ? 0x8 : 0));
    EGG::Vector2f stick(static_cast<f32>(a[5]) / 7.0f, static_cast<f32>(a[6]) / 7.0f);
    s8 dpad = a[7];
    if (dpad < 0 || dpad > 4) {
        dpad = 0;
    }
    auto trick = static_cast<System::Trick>(dpad);

    auto *director = System::KPadDirector::Instance();
    if (!director->hostController()->setInputs(buttons, stick, trick)) {
        WARN("Rejected inputs: buttons=%u stick=(%f, %f) trick=%d", buttons,
                static_cast<double>(stick.x), static_cast<double>(stick.y),
                static_cast<s32>(dpad));
    }
}

/// @brief Race config: course/character/vehicle from the base ghost header, kart 0 is Local
/// (the policy), karts 1..n are Ghost opponents replayed from their own -o files.
void KRaceSystem::OnInit(System::RaceConfig *config, void * /* arg */) {
    auto *self = Instance();
    System::GhostFile ghost(System::RawGhostFile(self->m_baseRawGhost));

    config->raceScenario().course = ghost.course();
    config->raceScenario().playerCount = static_cast<u8>(self->m_opponentCount + 1);

    // Real grid slots by default: an opponent stacked on the policy's spawn is not a race.
    // --solo-spawn forces KMultiSystem's parity trick instead, which is the ONLY configuration
    // in which a with-opponents run can be diffed against a solo run: at a real grid slot the
    // policy starts 800 units away and identical inputs legitimately diverge.
    config->setSoloSpawnOverride(self->m_soloSpawn);

    auto &player = config->raceScenario().players[0];
    player.character = ghost.character();
    player.vehicle = ghost.vehicle();
    player.driftIsAuto = ghost.driftIsAuto();
    player.type = System::RaceConfig::Player::Type::Local;

    for (size_t i = 0; i < self->m_opponentCount; ++i) {
        config->setGhost(i + 1, self->m_rawOpponents[i]);
        config->raceScenario().players[i + 1].type = System::RaceConfig::Player::Type::Ghost;
    }
}

} // namespace Kinoko
