#pragma once

#include "game/system/KPadController.hh"

#include <array>

namespace Kinoko {

namespace Host {

class Context;

} // namespace Host

namespace System {

/// @brief The highest level abstraction for controller processing.
/// @details Multi-kart: one KPadPlayer (+ ghost/host controller pair) per possible player.
/// Index 0 preserves the original single-player API for existing hosts.
/// @addr{0x809BD70C}
class KPadDirector : EGG::Disposer {
    friend class Host::Context;

public:
    static constexpr size_t MAX_PLAYERS = 12;

    void calc();
    void calcPads();

    /// @addr{0x80523724}
    void clear() {}

    void reset();
    void startGhostProxies();
    void endGhostProxies();

    [[nodiscard]] const KPadPlayer &playerInput() const {
        return m_playerInputs[0];
    }

    [[nodiscard]] const KPadPlayer &playerInput(size_t idx) const {
        ASSERT(idx < MAX_PLAYERS);
        return m_playerInputs[idx];
    }

    [[nodiscard]] KPadHostController *hostController() {
        return m_hostControllers[0];
    }

    [[nodiscard]] KPadHostController *hostController(size_t idx) {
        ASSERT(idx < MAX_PLAYERS);
        return m_hostControllers[idx];
    }

    void setGhostPad(const u8 *inputs, bool driftIsAuto);
    void setGhostPad(size_t idx, const u8 *inputs, bool driftIsAuto);
    void setHostPad(bool driftIsAuto);
    void setHostPad(size_t idx, bool driftIsAuto);

    static KPadDirector *CreateInstance();
    static void DestroyInstance();

    [[nodiscard]] static KPadDirector *Instance() {
        return s_instance;
    }

private:
    EGG_NEW_DELETE_FRIEND

    KPadDirector();
    ~KPadDirector() override;

    std::array<KPadPlayer, MAX_PLAYERS> m_playerInputs;
    std::array<KPadGhostController *, MAX_PLAYERS> m_ghostControllers;
    std::array<KPadHostController *, MAX_PLAYERS> m_hostControllers;

    static KPadDirector *s_instance; ///< @addr{0x809BD70C}
};

} // namespace System

} // namespace Kinoko
