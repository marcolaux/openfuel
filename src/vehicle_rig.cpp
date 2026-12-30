#include "fuelgx/vehicle_rig.h"

#include <cmath>

#include "fuelgx/dpc_mesh.h"

namespace fuelgx
{

namespace
{

Vec3f Add(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f Sub(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f Mul(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec3f& a) { return std::sqrt(Dot(a, a)); }

Vec3f Normalized(const Vec3f& a)
{
    const float len = Length(a);
    return len > 1.0e-6f ? Mul(a, 1.0f / len) : Vec3f{0.0f, 0.0f, 0.0f};
}

float AsinClamped(float s)
{
    return std::asin(s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s));
}

Mat4 Identity()
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    return m;
}

Mat4 RotationAbout(const Vec3f& axis, float angle)
{
    const float c = std::cos(angle), s = std::sin(angle), t = 1.0f - c;
    const Vec3f& a = axis;
    Mat4 m = Identity();
    m.m[0] = t * a.x * a.x + c;       m.m[1] = t * a.x * a.y + s * a.z; m.m[2]  = t * a.x * a.z - s * a.y;
    m.m[4] = t * a.x * a.y - s * a.z; m.m[5] = t * a.y * a.y + c;       m.m[6]  = t * a.y * a.z + s * a.x;
    m.m[8] = t * a.x * a.z + s * a.y; m.m[9] = t * a.y * a.z - s * a.x; m.m[10] = t * a.z * a.z + c;
    return m;
}

Mat4 RotationX(float a) { return RotationAbout({1.0f, 0.0f, 0.0f}, a); }
Mat4 RotationY(float a) { return RotationAbout({0.0f, 1.0f, 0.0f}, a); }
Mat4 RotationZ(float a) { return RotationAbout({0.0f, 0.0f, 1.0f}, a); }

void SetTranslation(Mat4* m, const Vec3f& t)
{
    m->m[12] = t.x;
    m->m[13] = t.y;
    m->m[14] = t.z;
}

Vec3f Rotate(const Vec3f& v, const Mat4& m)
{
    return {v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8],
            v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9],
            v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10]};
}

Vec3f RotateInverse(const Vec3f& v, const Mat4& m)
{
    return {v.x * m.m[0] + v.y * m.m[1] + v.z * m.m[2],
            v.x * m.m[4] + v.y * m.m[5] + v.z * m.m[6],
            v.x * m.m[8] + v.y * m.m[9] + v.z * m.m[10]};
}

Vec3f Transform(const Vec3f& v, const Mat4& m)
{
    return Add(Rotate(v, m), {m.m[12], m.m[13], m.m[14]});
}

// Rotation that raises the part's look-at direction to the elevation of `direction`.
Mat4 AimRotation(const VehicleRigPart& part, const Vec3f& direction)
{
    if (!part.hasLookAt || Length(direction) < 1.0e-5f)
        return Identity();
    const Vec3f d = Normalized(direction);
    const float delta = AsinClamped(d.y) - AsinClamped(Normalized(part.lookAt).y);
    if (part.aimAboutZ)
        return RotationZ(d.x < 0.0f ? -delta : delta);
    return RotationX(d.z < 0.0f ? delta : -delta);
}

Vec3f WithTravel(const Vec3f& rest, int8_t corner, const VehicleRigInput& in)
{
    return corner < 0 ? rest : Vec3f{rest.x, rest.y + in.suspOffset[corner], rest.z};
}

float WheelYaw(int8_t corner, const VehicleRigInput& in)
{
    if (corner != 0 && corner != 1)
        return 0.0f;
    return corner == 0 ? in.steerRad : in.steerRad + in.frontRightExtraRad;
}

} // namespace

void EvalVehicleRig(const VehicleRig& rig, const VehicleRigInput& in, VehiclePartPose* out)
{
    const size_t count = rig.parts.size();
    std::vector<uint8_t> done(count, 0u);
    // Hub pose handed over by a sliding fork, per corner.
    Mat4 forkHub[6];
    bool hasForkHub[6] = {};
    bool forkPending[6] = {};
    for (size_t i = 0u; i < count; ++i)
        if (rig.parts[i].slides && rig.parts[i].targetCorner >= 0)
            forkPending[rig.parts[i].targetCorner] = true;

    const auto ready = [&](int16_t part) { return part < 0 || done[static_cast<size_t>(part)] != 0u; };

    // Parts may refer to later parts, so repeat; the last round places whatever a cycle left open.
    for (size_t round = 0u; round <= count; ++round)
    {
        const bool force = round == count;
        bool open = false;
        for (size_t i = 0u; i < count; ++i)
        {
            const VehicleRigPart& p = rig.parts[i];
            if (done[i])
                continue;
            const bool waitsForFork = p.kind == VehiclePartKind::Wheel && p.anchorPart < 0 && p.corner >= 0 &&
                                      forkPending[p.corner] && !hasForkHub[p.corner];
            if (!force && (!ready(p.targetPart) || !ready(p.anchorPart) || waitsForFork))
            {
                open = true;
                continue;
            }
            const bool hasTarget = p.targetPart >= 0 && done[static_cast<size_t>(p.targetPart)];
            const bool hasAnchor = p.anchorPart >= 0 && done[static_cast<size_t>(p.anchorPart)];
            const Vec3f anchor =
                hasAnchor ? Transform(p.anchorPoint, out[p.anchorPart].toChassis) : p.restPos;

            Mat4 pose = Identity();
            Vec3f stretch = {0.0f, 0.0f, 0.0f};
            switch (p.kind)
            {
            case VehiclePartKind::Fixed:
                pose = p.restRotation;
                SetTranslation(&pose, p.restPos);
                break;

            case VehiclePartKind::AimAtWheel:
                pose = AimRotation(p, Sub(WithTravel(p.targetRest, p.targetCorner, in), p.restPos));
                SetTranslation(&pose, p.restPos);
                break;

            case VehiclePartKind::AimAtPart:
            case VehiclePartKind::TwoPoints:
            {
                const Vec3f own = p.kind == VehiclePartKind::TwoPoints ? anchor : p.restPos;
                if (hasTarget)
                {
                    const Vec3f delta = Sub(Transform(p.targetPoint, out[p.targetPart].toChassis), own);
                    pose = AimRotation(p, delta);
                    if (p.stretchSlots != 0u)
                        stretch = Sub(RotateInverse(delta, pose), p.lookAt);
                }
                SetTranslation(&pose, own);
                break;
            }

            case VehiclePartKind::Axle:
            {
                Vec3f a = WithTravel(p.targetRest, p.targetCorner, in);
                Vec3f b = WithTravel(p.targetRest2, p.targetCorner2, in);
                if (a.x > b.x)
                {
                    const Vec3f t = a;
                    a = b;
                    b = t;
                }
                const Mat4 roll = RotationZ(AsinClamped(Normalized(Sub(b, a)).y));
                pose = MultiplyAffine(roll, AimRotation(p, Sub(Mul(Add(a, b), 0.5f), p.restPos)));
                SetTranslation(&pose, p.restPos);
                break;
            }

            case VehiclePartKind::Steer:
            {
                if (p.hasLookAt)
                {
                    const Vec3f slide = Normalized(p.lookAt);
                    const Vec3f axis = Mul(slide, -1.0f);
                    const float yaw = WheelYaw(p.targetCorner, in);
                    const Vec3f forward = {std::sin(yaw), 0.0f, std::cos(yaw)};
                    const Vec3f onPlane = Sub(forward, Mul(axis, Dot(axis, forward)));
                    pose = RotationAbout(axis, std::atan2(onPlane.x, onPlane.z));
                    Vec3f own = p.restPos;
                    if (p.slides && std::fabs(slide.y) > 1.0e-3f)
                    {
                        const Vec3f hub = WithTravel(p.targetRest, p.targetCorner, in);
                        float t = (hub.y - p.restPos.y) / slide.y;
                        const float lo = p.limitCenter - p.limitRadius, hi = p.limitCenter + p.limitRadius;
                        t = t < lo ? lo : (t > hi ? hi : t);
                        own = Add(p.restPos, Mul(slide, t - p.attachLength));
                        if (p.targetCorner >= 0)
                        {
                            forkHub[p.targetCorner] = pose;
                            SetTranslation(&forkHub[p.targetCorner], Add(p.restPos, Mul(slide, t)));
                            hasForkHub[p.targetCorner] = true;
                        }
                    }
                    SetTranslation(&pose, own);
                }
                else
                {
                    SetTranslation(&pose, p.restPos);
                }
                break;
            }

            case VehiclePartKind::Wheel:
            {
                const float spin = p.corner >= 0 ? in.wheelSpinRad[p.corner] : 0.0f;
                const Mat4 roll = p.flipped ? MultiplyAffine(RotationX(-spin), RotationY(3.14159265f)) : RotationX(spin);
                if (!hasAnchor && p.corner >= 0 && hasForkHub[p.corner])
                {
                    pose = MultiplyAffine(roll, forkHub[p.corner]);
                    break;
                }
                pose = MultiplyAffine(roll, RotationY(WheelYaw(p.corner, in)));
                SetTranslation(&pose, hasAnchor ? anchor : WithTravel(p.restPos, p.corner, in));
                break;
            }

            case VehiclePartKind::Caliper:
                pose = RotationY(WheelYaw(p.corner, in));
                SetTranslation(&pose, anchor);
                break;
            }
            out[i].toChassis = pose;
            out[i].stretch = stretch;
            done[i] = 1u;
        }
        if (!open)
            break;
    }
}

Vec3f CarOcclusionHalfSize(const std::vector<DpcNamedBox>& vehicleBoxes)
{
    constexpr float kMargin = 0.75f; // 0x009960B8
    for (const DpcNamedBox& box : vehicleBoxes)
        if (box.nameCrc == kBoxCarOcclusion)
            return box.half;
    for (const DpcNamedBox& box : vehicleBoxes)
        if (box.nameCrc == kBoxBody)
            return {box.half.x + kMargin, box.half.y + kMargin, box.half.z + kMargin};
    return {kMargin, kMargin, kMargin};
}

} // namespace fuelgx
