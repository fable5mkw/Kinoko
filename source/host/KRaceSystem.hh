#pragma once

#include "host/KSystem.hh"
#include "host/StateRow.hh"

#include <egg/core/SceneManager.hh>

#include <game/system/RaceConfig.hh>

#include <array>

namespace Kinoko {

/// @brief Closed-loop host system: per-frame actions arrive on stdin, per-frame state rows
/// leave on stdout (both binary). One process = one episode; the parent kills or EOFs stdin
/// to end it.
///
/// Protocol (little-endian):
///   stdout: "KRCE", u32 version=3, u32 rowFloats=STATE_ROW_FLOATS, u32 kartCount,
///           then kartCount consecutive rows of rowFloats f32 per input request, flushed.
///           Kart 0 is always the policy; karts 1..kartCount-1 are ghost opponents in the
///           order their -o flags were given. Version 2 emitted one row and a reserved 0 in
///           the third word; a v3 host with no -o flags is byte-identical to v2 apart from
///           that word, which now reads 1.
///   stdin:  u32 prefixCount, prefixCount * 8 s8 action tuples (fast-forwarded, no stdout),
///           then one 8 s8 tuple per row batch received. EOF ends the episode.
///   Action tuple = mkw-racer action_to_frame order:
///     (A, B, item, driftHold, brakeDrift, stickX -7..7, stickY -7..7, dpad 0..4)
///
/// The base ghost (-g) supplies course / character / vehicle / drift mode only; the player is
/// RaceConfig Type::Local driven through KPadHostController. Each -o <ghost.rkg> adds one
/// Type::Ghost opponent on the same course, replayed open-loop from its own input stream.
///
/// @warning Opponents are currently INTANGIBLE: KartObjectManager::calc has no pairwise pass,
/// so karts drive through one another. This host exists so the observation, reward and
/// episode plumbing can be built and verified against exact solo parity BEFORE contact
/// physics lands. With no contact, every ghost must still replay exactly as it does alone --
/// that is the gate (decision 0058).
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

    static constexpr size_t MAX_KARTS = 12;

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

    /// @brief Ghost opponents, index 0 here == kart 1 in the race (kart 0 is the policy).
    size_t m_opponentCount;
    /// @brief Parity-gate mode: spawn every kart at the solo pole (KMultiSystem's trick) so a
    /// run with opponents can be diffed bit-for-bit against a solo run. Racing uses real grid
    /// slots, where an 800-unit spawn offset alone makes trajectories diverge legitimately.
    bool m_soloSpawn;
    std::array<const char *, MAX_KARTS - 1> m_opponentFileNames;
    std::array<const u8 *, MAX_KARTS - 1> m_rawOpponents;

    std::array<Host::StateRowWriter, MAX_KARTS> m_writers;
    f32 m_rows[MAX_KARTS][Host::STATE_ROW_FLOATS];
    bool m_haveRow;
};

} // namespace Kinoko
