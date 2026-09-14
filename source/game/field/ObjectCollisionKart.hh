#pragma once

#include "game/field/ObjectCollisionConvexHull.hh"

namespace Kinoko {

namespace Kart {

class KartObject;

} // namespace Kart

namespace Field {

/// @brief Relates a KartObject with its convex hull representation.
class ObjectCollisionKart {
public:
    ObjectCollisionKart();
    ~ObjectCollisionKart();

    void init(u32 idx);

    size_t checkCollision(const EGG::Matrix34f &mat, const EGG::Vector3f &v);

    /// @brief Transforms this kart's hull into world space and returns it, WITHOUT running the
    /// object-collision query. Kart-vs-kart contact (decision 0060) needs both hulls posed in
    /// world space before it can GJK them against each other; checkCollision() poses the hull
    /// and then immediately tests it against track objects, which is not what a pairwise kart
    /// pass wants.
    ObjectCollisionConvexHull *poseHull(const EGG::Matrix34f &mat, const EGG::Vector3f &v);

    [[nodiscard]] static EGG::Vector3f GetHitDirection(u16 objKartHit);
    [[nodiscard]] static constexpr std::span<const EGG::Vector3f> GetVehicleVertices(
            Vehicle vehicle);
    [[nodiscard]] static const EGG::Vector3f &translation(size_t idx);

private:
    ObjectCollisionConvexHull *m_hull;
    Kart::KartObject *m_kartObject;
    u32 m_playerIdx;
};

} // namespace Field

} // namespace Kinoko
