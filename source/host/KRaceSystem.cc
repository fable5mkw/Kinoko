#include "KRaceSystem.hh"

#include "host/SceneCreatorDynamic.hh"

#include <abstract/File.hh>
#include <egg/core/Heap.hh>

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

/// @brief Executes a frame, then refreshes the cached post-frame state row.
void KRaceSystem::calc() {
    m_sceneMgr->calc();
    m_haveRow = m_writer.fill(m_row);
}

/// @brief Runs one episode over the stdin/stdout protocol.
bool KRaceSystem::run() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    fwrite("KRCE", 1, 4, stdout);
    u32 header[3] = {2, Host::STATE_ROW_FLOATS, 0};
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
                    fwrite(m_row, sizeof(f32), Host::STATE_ROW_FLOATS, stdout);
                    fflush(stdout);
                }
                if (fread(a, 1, 8, stdin) != 8) {
                    break;              // EOF: parent is done with this episode
                }
                applyAction(a);
            }
        }
        calc();
    }

    // Final post-race row so the parent sees the terminal state.
    if (m_haveRow) {
        fwrite(m_row, sizeof(f32), Host::STATE_ROW_FLOATS, stdout);
        fflush(stdout);
    }
    return true;
}

/// @brief Parses options: -g <base.rkg> (course/character/vehicle source).
void KRaceSystem::parseOptions(int argc, char **argv) {
    for (int i = 0; i < argc; ++i) {
        if (::strcmp(argv[i], "-g") == 0 && i + 1 < argc) {
            m_baseGhostFileName = argv[++i];
            m_baseRawGhost = Abstract::File::Load(m_baseGhostFileName, m_baseRawGhostSize);

            if (m_baseRawGhostSize < System::RKG_HEADER_SIZE ||
                    m_baseRawGhostSize > sizeof(System::RawGhostFile)) {
                PANIC("File cannot be a ghost! Check the file size.");
            }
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
      m_haveRow(false) {}

KRaceSystem::~KRaceSystem() {
    if (s_instance) {
        s_instance = nullptr;
        WARN("KRaceSystem instance not explicitly handled!");
    }

    EGG::egg_delete(m_sceneMgr);
    EGG::egg_free(const_cast<u8 *>(m_baseRawGhost));
}

/// @brief Same termination condition as the replay/dump systems.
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

/// @brief Race config: course/character/vehicle from the base ghost header, player is Local.
void KRaceSystem::OnInit(System::RaceConfig *config, void * /* arg */) {
    System::GhostFile ghost(System::RawGhostFile(Instance()->m_baseRawGhost));

    config->raceScenario().course = ghost.course();
    auto &player = config->raceScenario().players[0];
    player.character = ghost.character();
    player.vehicle = ghost.vehicle();
    player.driftIsAuto = ghost.driftIsAuto();
    player.type = System::RaceConfig::Player::Type::Local;
}

} // namespace Kinoko
