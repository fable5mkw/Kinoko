#include "KartObjectManager.hh"

#include "game/kart/KartCollide.hh"

#include "game/field/ObjectCollisionKart.hh"

#include "game/kart/KartMove.hh"
#include "game/kart/KartState.hh"

#include <cstdlib>
#include "game/kart/KartParamFileManager.hh"
#include "game/system/RaceConfig.hh"

#include <abstract/g3d/ResFile.hh>

namespace Kinoko::Kart {

/// @addr{0x8058FEE0}
void KartObjectManager::init() {
    for (size_t i = 0; i < m_count; ++i) {
        m_objects[i]->initImpl();
        m_objects[i]->prepare();
    }
}

/// @addr{0x8058FFE8}
void KartObjectManager::calc() {
    for (size_t i = 0; i < m_count; ++i) {
        KartObject *object = m_objects[i];
        object->collide()->setTangentOff(EGG::Vector3f::zero);
        object->collide()->setMovement(EGG::Vector3f::zero);
    }

    for (size_t i = 0; i < m_count; ++i) {
        KartObject *object = m_objects[i];
        object->calcSub();
        object->calc();
    }

    calcKartContact();
}

/// @brief GJKs every pair of kart hulls and records the overlaps. Applies no force yet.
void KartObjectManager::calcKartContact() {
    m_contactCount = 0;
    if (!s_contactEnabled || m_count < 2) {
        return;
    }

    for (size_t i = 0; i < m_count; ++i) {
        auto *ci = m_objects[i]->objectCollisionKart();
        auto *hi = ci ? ci->poseHull(m_objects[i]->pose(), m_objects[i]->velocity()) : nullptr;
        if (!hi) {
            continue;
        }

        for (size_t j = i + 1; j < m_count; ++j) {
            auto *cj = m_objects[j]->objectCollisionKart();
            auto *hj = cj ? cj->poseHull(m_objects[j]->pose(), m_objects[j]->velocity()) : nullptr;
            if (!hj) {
                continue;
            }

            EGG::Vector3f depth;
            if (!hi->check(*hj, depth)) {
                continue;
            }
            if (m_contactCount >= MAX_CONTACTS) {
                return;
            }

            size_t k = m_contactCount++;
            m_contactNormal[k] = depth;
            m_contactA[k] = static_cast<u8>(i);
            m_contactB[k] = static_cast<u8>(j);

            cancelWheelieOnContact(i);
            cancelWheelieOnContact(j);
            applyContactPush(i, j, depth);
        }
    }
}

/// @brief Contact with another kart cancels a wheelie. Jordan, 2026-09-14: "when im in a wheelie
/// and come into any contact with any opponent at all it cancels my wheelie and drops my speed
/// down significantly".
/// @details Measured on four of his deliberate-contact races: of 13 contacts taken while in a
/// wheelie, 10 cancelled it (77%), and those cost 52% of speed against 21% for contacts taken
/// without one. There is no severity threshold to fit -- contact cancels, near-deterministically.
/// This is the single most expensive event in traffic, and dropping the wheelie pre-emptively
/// when an opponent closes is a named skill: his wheelie share is 51.6% when alone and 22-37%
/// once anyone is within 3000 units.
void KartObjectManager::cancelWheelieOnContact(size_t i) {
    KartObject *object = m_objects[i];
    if (!object->isBike()) {
        return;
    }
    if (object->state()->isWheelie()) {
        static_cast<KartMoveBike *>(object->move())->cancelWheelie();
    }
}

/// @brief Mutual, opposite, lateral push along the contact normal.
/// @details Jordan, 2026-09-14: "colliding into an opponent racer from the right side will push
/// us slightly back to the right and them to the left". Measured on 32 twelve-kart recordings,
/// 42,476 pair-frames binned by separation: the two karts' velocity changes along the normal are
/// anti-correlated (-0.345 at 150-200 units), the effect is lateral rather than a speed tax
/// (5.49 across the normal vs -2.64 along heading), it is "slight" (median 1.96 against a typical
/// speed of 78), and it is gone beyond 300 units.
///
/// KartMove::applyForce is the game's own bump: it projects the hit direction into the ground
/// plane (perpInPlane) -- already lateral, exactly as described -- and holds a 5-frame cooldown
/// so a sustained overlap does not stack impulses frame after frame. The magnitude 30.0f is not
/// invented: it is the constant the object-collision path already uses for a kart bump
/// (KartCollide.cc:581, :1075). Calibrating it against the measured push distribution is the
/// next step and is why CONTACT_FORCE is named rather than inlined.
void KartObjectManager::applyContactPush(size_t i, size_t j, const EGG::Vector3f &depth) {
    // Calibrated 2026-09-14 against Jordan's Dolphin recordings, which are ground truth for the
    // real game. Sweeping KINOKO_CONTACT_FORCE and measuring the median |push| along the contact
    // normal the same way it was measured on those recordings:
    //     force   30 -> 0.058      force 1000 -> 1.840
    //     force  300 -> 0.510      force 3000 -> 1.256
    // against a measured 1.96, so 1000 it is. Note the response is NOT monotonic -- past ~1000 a
    // stronger push separates the karts sooner and the median falls again -- so this sits near a
    // maximum rather than on a slope, and a larger constant does not mean a harder hit.
    //
    // 1000 is ~33x the 30.0f the object path uses (KartCollide.cc:581, :1075). That is not a
    // contradiction: 30 was never a kart-kart constant, it is the object-bump value I borrowed as
    // a starting point, and the two have no reason to match. The measurement of the real game
    // outranks the borrowed constant.
    //
    // STILL PROVISIONAL. It matches ONE statistic (median push magnitude) measured with karts
    // stacked at a shared spawn, not in racing traffic. It has not been checked against the
    // distribution's shape, its dependence on closing speed, or the separation gradient measured
    // in docs/measurements/2026-09-14-kart-contact-law-first-fit.md.
    static const f32 CONTACT_FORCE = []() {
        const char *e = ::getenv("KINOKO_CONTACT_FORCE");
        return e ? static_cast<f32>(::atof(e)) : 1000.0f;
    }();

    EGG::Vector3f n = depth;
    if (n.squaredLength() < 1e-12f) {
        n = m_objects[i]->pose().base(3) - m_objects[j]->pose().base(3);
        if (n.squaredLength() < 1e-12f) {
            return;
        }
    }
    n.normalise();

    m_objects[i]->move()->applyForce(CONTACT_FORCE, n, false);
    m_objects[j]->move()->applyForce(CONTACT_FORCE, -n, false);
}

bool KartObjectManager::s_contactEnabled = false;

/// @addr{0x8058FAA8}
KartObjectManager *KartObjectManager::CreateInstance() {
    ASSERT(!s_instance);
    s_instance = EGG::egg_new<KartObjectManager>();
    return s_instance;
}

/// @addr{0x8058FAF8}
void KartObjectManager::DestroyInstance() {
    ASSERT(s_instance);
    auto *instance = s_instance;
    s_instance = nullptr;
    EGG::egg_delete(instance);
}

/// @addr{0x8058FB2C}
KartObjectManager::KartObjectManager() {
    const auto &raceScenario = System::RaceConfig::Instance()->raceScenario();
    m_count = raceScenario.playerCount;
    m_objects = static_cast<KartObject **>(EGG::egg_alloc(m_count * sizeof(KartObject *)));
    KartParamFileManager::CreateInstance();

    loadScaleAnimations();

    for (size_t i = 0; i < m_count; ++i) {
        const auto &player = raceScenario.players[i];
        KartObject *object = KartObject::Create(player.character, player.vehicle, i);
        object->createModel();
        m_objects[i] = object;
    }
}

/// @addr{0x8058FDD4}
KartObjectManager::~KartObjectManager() {
    if (s_instance) {
        s_instance = nullptr;
        WARN("KartObjectManager instance not explicitly handled!");
    }

    KartParamFileManager::DestroyInstance();

    for (size_t i = 0; i < m_count; ++i) {
        EGG::egg_delete(m_objects[i]);
    }

    EGG::egg_free(m_objects);

    EGG::egg_delete(s_thunderScaleUpAnmChr);
    EGG::egg_delete(s_thunderScaleDownAnmChr);
    EGG::egg_delete(s_pressScaleUpAnmChr);

    // If the proxy list is not cleared when we're done with the KartObjectManager, the list's
    // destructor calls delete on all of the links remaining in the list. Since the heaps are
    // gone by that point, this results in a segmentation fault. So, we clear the links here.
    KartObjectProxy::proxyList().clear();
}

/// @addr{0x8056AB6C}
void KartObjectManager::loadScaleAnimations() {
    auto *resMgr = System::ResourceManager::Instance();
    const void *file = resMgr->getFile("driver.brres", nullptr, System::ArchiveId::Core);
    ASSERT(file);

    // Copy construct onto the heap
    auto resAnmChr = Abstract::g3d::ResFile(file).resAnmChr("thunder_scale_up");
    s_thunderScaleUpAnmChr = EGG::egg_new<Abstract::g3d::ResAnmChr>(resAnmChr);
    resAnmChr = Abstract::g3d::ResFile(file).resAnmChr("thunder_scale_down");
    s_thunderScaleDownAnmChr = EGG::egg_new<Abstract::g3d::ResAnmChr>(resAnmChr);
    resAnmChr = Abstract::g3d::ResFile(file).resAnmChr("press_scale_up");
    s_pressScaleUpAnmChr = EGG::egg_new<Abstract::g3d::ResAnmChr>(resAnmChr);
}

Abstract::g3d::ResAnmChr *KartObjectManager::s_thunderScaleUpAnmChr = nullptr;
Abstract::g3d::ResAnmChr *KartObjectManager::s_thunderScaleDownAnmChr = nullptr;
Abstract::g3d::ResAnmChr *KartObjectManager::s_pressScaleUpAnmChr = nullptr;
KartObjectManager *KartObjectManager::s_instance = nullptr;

} // namespace Kinoko::Kart
