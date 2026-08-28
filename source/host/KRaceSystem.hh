#pragma once

#include "host/KSystem.hh"
#include "host/StateRow.hh"

#include <egg/core/SceneManager.hh>

#include <game/system/RaceConfig.hh>

namespace Kinoko {

/// @brief Closed-loop host system: per-frame actions arrive on stdin, per-frame state rows
/// leave on stdout (both binary). One process = one episode; the parent kills or EOFs stdin
/// to end it.
///
/// Protocol (little-endian):
///   stdout: "KRCE", u32 version=2, u32 rowFloats=STATE_ROW_FLOATS, u32 reserved,
///           then one row of rowFloats f32 per input request, flushed.
///   stdin:  u32 prefixCount, prefixCount * 8 s8 action tuples (fast-forwarded, no stdout),
///           then one 8 s8 tuple per row received. EOF ends the episode.
///   Action tuple = mkw-racer action_to_frame order:
///     (A, B, item, driftHold, brakeDrift, stickX -7..7, stickY -7..7, dpad 0..4)
///
/// The base ghost (-g) supplies course / character / vehicle / drift mode only; the player is
/// RaceConfig Type::Local driven through KPadHostController.
class KRaceSystem : public KSystem {
public:
    void init() override;
    void calc() override;
    bool run() override;
    void parseOptions(int argc, char **argv) override;

    static KRaceSystem *CreateInstance();
    static void DestroyInstance();

    static KRaceSystem *Instance() {
        return static_cast<KRaceSystem *>(s_instance);
    }

    KRaceSystem();
    ~KRaceSystem() override;

private:
    KRaceSystem(const KRaceSystem &) = delete;
    KRaceSystem(KRaceSystem &&) = delete;

    bool calcEnd() const;
    bool raceReady() const;
    void applyAction(const s8 *a);

    static void OnInit(System::RaceConfig *config, void *arg);

    EGG::SceneManager *m_sceneMgr;

    const char *m_baseGhostFileName;
    const u8 *m_baseRawGhost;
    size_t m_baseRawGhostSize;

    Host::StateRowWriter m_writer;
    f32 m_row[Host::STATE_ROW_FLOATS];
    bool m_haveRow;
};

} // namespace Kinoko
