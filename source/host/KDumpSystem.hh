#pragma once

#include "host/KSystem.hh"

#include <egg/core/SceneManager.hh>

#include <game/system/RaceConfig.hh>

#include <cstdio>

namespace Kinoko {

/// @brief Kinoko system that replays a ghost and dumps per-frame kart/race state to a binary file.
/// @details File layout: 16-byte header (magic "KDMP", u32 version, u32 rowFloats, u32 reserved),
/// then rowFloats f32 little-endian values per simulated frame until EOF. Row layout is defined in
/// KDumpSystem.cc (kRowFloats fields, documented field-by-field where the row is filled).
class KDumpSystem : public KSystem {
public:
    void init() override;
    void calc() override;
    bool run() override;
    void parseOptions(int argc, char **argv) override;

    static KDumpSystem *CreateInstance();
    static void DestroyInstance();

    static KDumpSystem *Instance() {
        return static_cast<KDumpSystem *>(s_instance);
    }

    KDumpSystem();
    ~KDumpSystem() override;

private:
    KDumpSystem(const KDumpSystem &) = delete;
    KDumpSystem(KDumpSystem &&) = delete;

    bool calcEnd() const;
    bool success() const;
    void writeFrameRow();

    static void OnInit(System::RaceConfig *config, void *arg);

    EGG::SceneManager *m_sceneMgr;

    const char *m_currentGhostFileName;
    const System::GhostFile *m_currentGhost;
    const u8 *m_currentRawGhost;
    size_t m_currentRawGhostSize;

    const char *m_outFileName;
    FILE *m_outFile;
    u32 m_frameIdx;
    u32 m_rowsWritten;
    bool m_lastItemBit;
    u32 m_itemUses;
};

} // namespace Kinoko
