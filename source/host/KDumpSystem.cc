#include "KDumpSystem.hh"

#include "host/SceneCreatorDynamic.hh"

#include <abstract/File.hh>
#include <egg/core/Heap.hh>

#include <game/kart/KartObject.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/kart/Status.hh>
#include <game/system/RaceManager.hh>

#include <cstring>
#include <iomanip>
#include <sstream>

namespace Kinoko {

// "KDMP" v2: rows are Host::STATE_ROW_FLOATS f32 in the layout documented in host/StateRow.hh.
static constexpr u32 KDMP_VERSION = 2;

// Optional diagnostic sidecar written with -s <status.bin> ("KSTA" v1). KDMP itself is unchanged.
// Header: "KSTA", version, number of status bits, u32 words per row, reserved (u32 x4 after magic).
// One row per KDMP row (same frames, same order): u32 race timer, then STATUS_WORDS u32 words holding eStatus bit i at word i/32, bit i%32.
// Observation only: it exposes the kart status bits (InAction, InCannon, CannonStart, AfterCannon, HalfPipeRamp, Burnout, ...) already computed by the engine.
static constexpr u32 KSTA_VERSION = 1;
static constexpr u32 STATUS_BITS = static_cast<u32>(Kart::eStatus::FlagMax);
static constexpr u32 STATUS_WORDS = (STATUS_BITS + 31) / 32;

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

    f32 row[Host::STATE_ROW_FLOATS];
    if (m_writer.fill(row)) {
        fwrite(row, sizeof(f32), Host::STATE_ROW_FLOATS, m_outFile);

        if (m_statusFile) {
            const auto *obj = Kart::KartObjectManager::Instance()->object(0);
            u32 srow[1 + STATUS_WORDS] = {static_cast<u32>(System::RaceManager::Instance()->timer())};
            for (u32 b = 0; b < STATUS_BITS; ++b) {
                if (obj->status().onBit(static_cast<Kart::eStatus>(b))) {
                    srow[1 + b / 32] |= 1u << (b % 32);
                }
            }
            fwrite(srow, sizeof(u32), 1 + STATUS_WORDS, m_statusFile);
        }
    }
    ++m_frameIdx;
}

/// @brief Executes a run: replay the ghost, dumping state each frame.
bool KDumpSystem::run() {
    // Header: magic, version, floats per row, reserved
    fwrite("KDMP", 1, 4, m_outFile);
    u32 header[3] = {KDMP_VERSION, Host::STATE_ROW_FLOATS, 0};
    fwrite(header, sizeof(u32), 3, m_outFile);

    if (m_statusFile) {
        u32 sheader[4] = {KSTA_VERSION, STATUS_BITS, STATUS_WORDS, 0};
        fwrite("KSTA", 1, 4, m_statusFile);
        fwrite(sheader, sizeof(u32), 4, m_statusFile);
    }

    while (!calcEnd()) {
        calc();
    }

    bool ok = success();

    fflush(m_outFile);
    fclose(m_outFile);
    m_outFile = nullptr;

    if (m_statusFile) {
        fflush(m_statusFile);
        fclose(m_statusFile);
        m_statusFile = nullptr;
    }

    return ok;
}

/// @brief Parses options: -g <ghost.rkg> -o <out.bin> [-s <status.bin>]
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
        } else if (::strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
            m_statusFileName = argv[++i];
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

    if (m_statusFileName) {
        m_statusFile = fopen(m_statusFileName, "wb");
        if (!m_statusFile) {
            PANIC("Cannot open status sidecar file: %s", m_statusFileName);
        }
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
      m_currentRawGhostSize(0), m_outFileName(nullptr), m_outFile(nullptr), m_statusFileName(nullptr),
      m_statusFile(nullptr), m_frameIdx(0) {}

KDumpSystem::~KDumpSystem() {
    if (s_instance) {
        s_instance = nullptr;
        WARN("KDumpSystem instance not explicitly handled!");
    }

    if (m_outFile) {
        fclose(m_outFile);
    }

    if (m_statusFile) {
        fclose(m_statusFile);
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
        REPORT("KDMP fail frames=%u rows=%u reason=unfinished", m_frameIdx, m_writer.rows);
        return false;
    }

    const auto &player = raceManager->player();
    if (m_currentGhost->raceTimer() != player.raceTimer()) {
        REPORT("KDMP fail frames=%u rows=%u reason=final_timer_desync expected=%s got=%s",
                m_frameIdx, m_writer.rows, format(m_currentGhost->raceTimer()).c_str(),
                format(player.raceTimer()).c_str());
        return false;
    }

    for (size_t i = 0; i < 3; ++i) {
        if (m_currentGhost->lapTimer(i) != player.getLapSplit(i + 1)) {
            REPORT("KDMP fail frames=%u rows=%u reason=lap%zu_timer_desync", m_frameIdx,
                    m_writer.rows, i + 1);
            return false;
        }
    }

    REPORT("KDMP ok frames=%u rows=%u finish=%s", m_frameIdx, m_writer.rows,
            format(player.raceTimer()).c_str());
    return true;
}

/// @brief Initializes the race configuration as needed for replays.
void KDumpSystem::OnInit(System::RaceConfig *config, void * /* arg */) {
    config->setGhost(Instance()->m_currentRawGhost);
    config->raceScenario().players[0].type = System::RaceConfig::Player::Type::Ghost;
}

} // namespace Kinoko
