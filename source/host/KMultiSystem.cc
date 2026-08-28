#include "KMultiSystem.hh"

#include "host/SceneCreatorDynamic.hh"

#include <abstract/File.hh>
#include <egg/core/Heap.hh>

#include <game/system/RaceManager.hh>

#include <cstring>
#include <iomanip>
#include <sstream>

namespace Kinoko {

/// @brief Initializes the system.
void KMultiSystem::init() {
    ASSERT(m_kartCount >= 1);
    ASSERT(m_outFile);

    auto *sceneCreator = EGG::egg_new<Host::SceneCreatorDynamic>();
    m_sceneMgr = EGG::egg_new<EGG::SceneManager>(sceneCreator);

    System::RaceConfig::RegisterInitCallback(OnInit, nullptr);

    m_sceneMgr->changeScene(0);
}

/// @brief Executes a frame, then records every kart's post-frame state.
void KMultiSystem::calc() {
    m_sceneMgr->calc();

    f32 row[Host::STATE_ROW_FLOATS];
    for (size_t i = 0; i < m_kartCount; ++i) {
        if (m_writers[i].fill(row, i)) {
            fwrite(row, sizeof(f32), Host::STATE_ROW_FLOATS, m_outFile);
        }
    }
    ++m_frameIdx;
}

/// @brief Executes a run: all ghosts race simultaneously.
bool KMultiSystem::run() {
    fwrite("KDM2", 1, 4, m_outFile);
    u32 header[3] = {2, Host::STATE_ROW_FLOATS, static_cast<u32>(m_kartCount)};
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

/// @brief Options: -g <ghost.rkg> (repeatable, same track) -o <out.bin>
void KMultiSystem::parseOptions(int argc, char **argv) {
    for (int i = 0; i < argc; ++i) {
        if (::strcmp(argv[i], "-g") == 0 && i + 1 < argc) {
            if (m_kartCount >= MAX_KARTS) {
                PANIC("Too many ghosts (max %u)!", static_cast<u32>(MAX_KARTS));
            }
            size_t k = m_kartCount++;
            m_ghostFileNames[k] = argv[++i];
            size_t size = 0;
            m_rawGhosts[k] = Abstract::File::Load(m_ghostFileNames[k], size);
            if (size < System::RKG_HEADER_SIZE || size > sizeof(System::RawGhostFile)) {
                PANIC("File cannot be a ghost: %s", m_ghostFileNames[k]);
            }
            System::RawGhostFile file = System::RawGhostFile(m_rawGhosts[k]);
            m_ghosts[k] = EGG::egg_new<System::GhostFile>(file);
        } else if (::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            m_outFileName = argv[++i];
        } else {
            WARN("Unknown mdump option: %s", argv[i]);
        }
    }

    if (m_kartCount == 0) {
        PANIC("Expected at least one -g <ghost.rkg>!");
    }
    if (!m_outFileName) {
        PANIC("Expected -o <out.bin>!");
    }
    m_outFile = fopen(m_outFileName, "wb");
    if (!m_outFile) {
        PANIC("Cannot open output file: %s", m_outFileName);
    }
}

KMultiSystem *KMultiSystem::CreateInstance() {
    ASSERT(!s_instance);
    s_instance = EGG::egg_new<KMultiSystem>();
    return static_cast<KMultiSystem *>(s_instance);
}

void KMultiSystem::DestroyInstance() {
    ASSERT(s_instance);
    auto *instance = s_instance;
    s_instance = nullptr;
    EGG::egg_delete(instance);
}

KMultiSystem::KMultiSystem()
    : m_ghostFileNames{}, m_rawGhosts{}, m_ghosts{}, m_kartCount(0), m_outFileName(nullptr),
      m_outFile(nullptr), m_frameIdx(0) {}

KMultiSystem::~KMultiSystem() {
    if (s_instance) {
        s_instance = nullptr;
        WARN("KMultiSystem instance not explicitly handled!");
    }

    if (m_outFile) {
        fclose(m_outFile);
    }

    EGG::egg_delete(m_sceneMgr);
    for (size_t i = 0; i < m_kartCount; ++i) {
        EGG::egg_delete(m_ghosts[i]);
        EGG::egg_free(const_cast<u8 *>(m_rawGhosts[i]));
    }
}

/// @brief Ends at FinishGlobal (all karts finished) or the 10-minute cap.
bool KMultiSystem::calcEnd() const {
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

/// @brief PASS = every kart's final + lap timers match its own ghost header (with no contact
/// physics, simultaneous ghosts must be indistinguishable from solo replays).
bool KMultiSystem::success() const {
    auto format = [](const System::Timer &timer) {
        std::ostringstream oss;
        oss << std::setw(2) << std::setfill('0') << static_cast<u32>(timer.min) << ":"
            << std::setw(2) << std::setfill('0') << static_cast<u32>(timer.sec) << "."
            << std::setw(3) << std::setfill('0') << static_cast<u32>(timer.mil);
        return oss.str();
    };

    m_sceneMgr->currentScene()->heap()->enableAllocation();

    const auto *raceManager = System::RaceManager::Instance();
    bool ok = raceManager->stage() == System::RaceManager::Stage::FinishGlobal;
    if (!ok) {
        REPORT("KDM2 fail frames=%u reason=unfinished", m_frameIdx);
    }

    for (size_t i = 0; ok && i < m_kartCount; ++i) {
        const auto &player = raceManager->player(i);
        if (m_ghosts[i]->raceTimer() != player.raceTimer()) {
            REPORT("KDM2 fail kart=%u reason=final_timer_desync expected=%s got=%s",
                    static_cast<u32>(i), format(m_ghosts[i]->raceTimer()).c_str(),
                    format(player.raceTimer()).c_str());
            ok = false;
            break;
        }
        for (size_t lap = 0; lap < 3; ++lap) {
            if (m_ghosts[i]->lapTimer(lap) != player.getLapSplit(lap + 1)) {
                REPORT("KDM2 fail kart=%u reason=lap%u_timer_desync", static_cast<u32>(i),
                        static_cast<u32>(lap + 1));
                ok = false;
                break;
            }
        }
    }

    if (ok) {
        std::ostringstream times;
        for (size_t i = 0; i < m_kartCount; ++i) {
            times << (i ? " " : "") << format(raceManager->player(i).raceTimer());
        }
        REPORT("KDM2 ok karts=%u frames=%u finishes=[%s]", static_cast<u32>(m_kartCount),
                m_frameIdx, times.str().c_str());
    }
    return ok;
}

/// @brief All players are ghosts; player 0's ghost defines the course.
void KMultiSystem::OnInit(System::RaceConfig *config, void * /* arg */) {
    auto *self = Instance();
    config->raceScenario().playerCount = static_cast<u8>(self->m_kartCount);
    config->setSoloSpawnOverride(true);
    for (size_t i = 0; i < self->m_kartCount; ++i) {
        config->setGhost(i, self->m_rawGhosts[i]);
        config->raceScenario().players[i].type = System::RaceConfig::Player::Type::Ghost;
    }
}

} // namespace Kinoko
