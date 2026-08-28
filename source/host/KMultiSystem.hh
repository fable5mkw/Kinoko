#pragma once

#include "host/KSystem.hh"
#include "host/StateRow.hh"

#include <egg/core/SceneManager.hh>

#include <game/system/RaceConfig.hh>

#include <array>
#include <cstdio>

namespace Kinoko {

/// @brief Multi-kart ghost replay with per-kart state dumping — the A2 gate for race mode.
/// @details N ghosts of the same track race simultaneously (no kart-kart interaction yet, so
/// with contact physics absent each must replay EXACTLY as it does solo — every kart's final
/// and lap timers must match its own rkg header). File: magic "KDM2", u32 version, u32
/// rowFloats, u32 kartCount, then kartCount consecutive rows per frame.
class KMultiSystem : public KSystem {
public:
    void init() override;
    void calc() override;
    bool run() override;
    void parseOptions(int argc, char **argv) override;

    static KMultiSystem *CreateInstance();
    static void DestroyInstance();

    static KMultiSystem *Instance() {
        return static_cast<KMultiSystem *>(s_instance);
    }

    KMultiSystem();
    ~KMultiSystem() override;

private:
    KMultiSystem(const KMultiSystem &) = delete;
    KMultiSystem(KMultiSystem &&) = delete;

    bool calcEnd() const;
    bool success() const;

    static void OnInit(System::RaceConfig *config, void *arg);

    EGG::SceneManager *m_sceneMgr;

    static constexpr size_t MAX_KARTS = 12;
    std::array<const char *, MAX_KARTS> m_ghostFileNames;
    std::array<const u8 *, MAX_KARTS> m_rawGhosts;
    std::array<const System::GhostFile *, MAX_KARTS> m_ghosts;
    std::array<Host::StateRowWriter, MAX_KARTS> m_writers;
    size_t m_kartCount;

    const char *m_outFileName;
    FILE *m_outFile;
    u32 m_frameIdx;
};

} // namespace Kinoko
