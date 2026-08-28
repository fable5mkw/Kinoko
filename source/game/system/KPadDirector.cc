#include "KPadDirector.hh"

namespace Kinoko::System {

/// @addr{0x805238F0}
void KPadDirector::calc() {
    calcPads();
    for (auto &player : m_playerInputs) {
        if (player.hasController()) {
            player.calc();
        }
    }
}

/// @addr{0x805237E8}
void KPadDirector::calcPads() {
    for (size_t i = 0; i < MAX_PLAYERS; ++i) {
        m_ghostControllers[i]->calc();
        m_hostControllers[i]->calc();
    }
}

/// @addr{0x80523690}
void KPadDirector::reset() {
    for (auto &player : m_playerInputs) {
        player.reset();
    }
}

/// @addr{0x80524580}
void KPadDirector::startGhostProxies() {
    for (auto &player : m_playerInputs) {
        player.startGhostProxy();
    }
}

/// @addr{0x805245DC}
void KPadDirector::endGhostProxies() {
    for (auto &player : m_playerInputs) {
        player.endGhostProxy();
    }
}

/// @addr{0x8052453C}
void KPadDirector::setGhostPad(const u8 *inputs, bool driftIsAuto) {
    setGhostPad(0, inputs, driftIsAuto);
}

void KPadDirector::setGhostPad(size_t idx, const u8 *inputs, bool driftIsAuto) {
    ASSERT(idx < MAX_PLAYERS);
    m_playerInputs[idx].setGhostController(m_ghostControllers[idx], inputs, driftIsAuto);
}

void KPadDirector::setHostPad(bool driftIsAuto) {
    setHostPad(0, driftIsAuto);
}

void KPadDirector::setHostPad(size_t idx, bool driftIsAuto) {
    ASSERT(idx < MAX_PLAYERS);
    m_playerInputs[idx].setHostController(m_hostControllers[idx], driftIsAuto);
}

/// @addr{0x8052313C}
KPadDirector *KPadDirector::CreateInstance() {
    ASSERT(!s_instance);
    return s_instance = EGG::egg_new<KPadDirector>();
}

/// @addr{0x8052318C}
void KPadDirector::DestroyInstance() {
    ASSERT(s_instance);
    auto *instance = s_instance;
    s_instance = nullptr;
    EGG::egg_delete(instance);
}

/// @addr{0x805232F0}
KPadDirector::KPadDirector() {
    for (size_t i = 0; i < MAX_PLAYERS; ++i) {
        m_ghostControllers[i] = EGG::egg_new<KPadGhostController>();
        m_hostControllers[i] = EGG::egg_new<KPadHostController>();
    }
}

KPadDirector::~KPadDirector() {
    for (size_t i = 0; i < MAX_PLAYERS; ++i) {
        EGG::egg_delete(m_ghostControllers[i]);
        EGG::egg_delete(m_hostControllers[i]);
    }
}

KPadDirector *KPadDirector::s_instance = nullptr; ///< @addr{0x809BD70C}

} // namespace Kinoko::System
