#pragma once

#include "game/kart/KartObject.hh"

#include <abstract/g3d/ResAnmChr.hh>

#include <array>

namespace Kinoko {

namespace Host {

class Context;

} // namespace Host

namespace Kart {

/// @brief Responsible for the lifecycle and calculation of KartObjects.
/// @addr{0x809C18F8}
/// @nosubgrouping
class KartObjectManager : EGG::Disposer {
    friend class Host::Context;

public:
    void init();
    void calc();

    /// @brief Pairwise kart-vs-kart contact. DETECTION ONLY for now: it GJKs every pair of kart
    /// hulls and records the overlaps, and applies no force.
    /// @details Vanilla Kinoko has no pairwise pass at all -- karts drive through each other --
    /// which is why a policy trained here collapses the moment it meets traffic (decision 0057:
    /// same weights, 81.1 speed solo vs 60.6 in a 12-kart room, mini-turbo hold 66 frames vs 10).
    /// The reaction law that converts an overlap into two velocity changes has no public decomp
    /// and must be fitted against Dolphin recordings; detection is the half that is already
    /// solved, by the same ghost-verified GJK the object path uses.
    /// OFF by default -- SetContactEnabled(true) opts in -- so the solo stage-1 lane, whose
    /// engine is byte-pinned, cannot change behaviour.
    void calcKartContact();
    void cancelWheelieOnContact(size_t i);
    void applyContactPush(size_t i, size_t j, const EGG::Vector3f &depth);

    static void SetContactEnabled(bool v) {
        s_contactEnabled = v;
    }

    [[nodiscard]] static bool ContactEnabled() {
        return s_contactEnabled;
    }

    /// @brief Overlapping pairs seen on the most recent frame, for verification and fitting.
    [[nodiscard]] size_t contactCount() const {
        return m_contactCount;
    }

    [[nodiscard]] const EGG::Vector3f &contactNormal(size_t i) const {
        ASSERT(i < m_contactCount);
        return m_contactNormal[i];
    }

    [[nodiscard]] u8 contactA(size_t i) const {
        ASSERT(i < m_contactCount);
        return m_contactA[i];
    }

    [[nodiscard]] u8 contactB(size_t i) const {
        ASSERT(i < m_contactCount);
        return m_contactB[i];
    }

    /// @beginGetters
    /// @addr{0x80590100}
    [[nodiscard]] KartObject *object(size_t i) const {
        ASSERT(i < m_count);
        return m_objects[i];
    }
    /// @endGetters

    static KartObjectManager *CreateInstance();
    static void DestroyInstance();

    static constexpr size_t MAX_CONTACTS = 66;      // 12 karts choose 2

    [[nodiscard]] static const Abstract::g3d::ResAnmChr *ThunderScaleUpAnmChr() {
        return s_thunderScaleUpAnmChr;
    }

    [[nodiscard]] static const Abstract::g3d::ResAnmChr *ThunderScaleDownAnmChr() {
        return s_thunderScaleDownAnmChr;
    }

    [[nodiscard]] static const Abstract::g3d::ResAnmChr *PressScaleUpAnmChr() {
        return s_pressScaleUpAnmChr;
    }

    [[nodiscard]] static KartObjectManager *Instance() {
        return s_instance;
    }

private:
    EGG_NEW_DELETE_FRIEND

    KartObjectManager();
    ~KartObjectManager() override;

    void loadScaleAnimations();

    size_t m_count;
    KartObject **m_objects;

    size_t m_contactCount = 0;
    std::array<EGG::Vector3f, MAX_CONTACTS> m_contactNormal;
    std::array<u8, MAX_CONTACTS> m_contactA;
    std::array<u8, MAX_CONTACTS> m_contactB;

    static bool s_contactEnabled;

    static Abstract::g3d::ResAnmChr *s_thunderScaleUpAnmChr;   ///< @addr{0x809C18A0}
    static Abstract::g3d::ResAnmChr *s_thunderScaleDownAnmChr; ///< @addr{0x809C18A4}
    static Abstract::g3d::ResAnmChr *s_pressScaleUpAnmChr;     ///< @addr{0x809C18B0}
    static KartObjectManager *s_instance;                      ///< @addr{0x809C18F8}
};

} // namespace Kart

} // namespace Kinoko
