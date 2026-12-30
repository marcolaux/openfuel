// src/race_rtc.cpp
//
// Stage E4b: Unified Race Course / Checkpoint gameplay subsystem (MISSION_COURSE + EMD_* + road
// synthesizer + conditional race prop visibility + RaceSession)
// and Rtc_Z (0x2A11CEE8) cutscene loader & RtcPlayer_Z animated camera evaluator.
#include "fuelgx/race_rtc.h"
#include "fuelgx/io_meter.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/world_axes.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <unordered_map>

#include "retail_ground.h"
#include "retail_race_route.h"

#ifdef __vita__
#include <psp2/io/fcntl.h>

#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#endif

namespace fuelgx
{

namespace
{

constexpr float kPi        = 3.14159265358979323846f;
constexpr float kTwoPi     = 6.28318530717958647692f;
constexpr float kRadToDeg  = 180.0f / kPi;

constexpr size_t kDpcHeaderBytes       = 0x800u;
constexpr size_t kDpcRecordHeaderBytes = 0x18u;
constexpr size_t kMaxRtcArrayCount     = 256u * 1024u;

inline uint16_t ReadLe16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

inline int16_t ReadLeI16(const uint8_t* p)
{
    return static_cast<int16_t>(ReadLe16(p));
}

inline uint32_t ReadLe32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline int32_t ReadLeI32(const uint8_t* p)
{
    return static_cast<int32_t>(ReadLe32(p));
}

inline float ReadLeF32(const uint8_t* p)
{
    const uint32_t u = ReadLe32(p);
    float f = 0.0f;
    memcpy(&f, &u, sizeof(float));
    return f;
}

inline bool IsFiniteF(float v)
{
    return isfinite(v) != 0;
}

inline bool IsFiniteVec3(const Vec3f& v)
{
    return IsFiniteF(v.x) && IsFiniteF(v.y) && IsFiniteF(v.z);
}

inline float ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float WrapAnglePi(float a)
{
    if (!IsFiniteF(a))
        return 0.0f;
    while (a > kPi)
        a -= kTwoPi;
    while (a < -kPi)
        a += kTwoPi;
    return a;
}

inline Vec3f Add3(const Vec3f& a, const Vec3f& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3f Scale3(const Vec3f& v, float s)
{
    return {v.x * s, v.y * s, v.z * s};
}

inline float LengthSq3(const Vec3f& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline Vec3f Normalize3Or(const Vec3f& v, const Vec3f& fallback)
{
    const float lsq = LengthSq3(v);
    if (!IsFiniteF(lsq) || lsq < 1e-10f)
        return fallback;
    const float inv = 1.0f / sqrtf(lsq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3f NormalizeXZOr(const Vec3f& v, const Vec3f& fallback)
{
    const float lsq = v.x * v.x + v.z * v.z;
    if (!IsFiniteF(lsq) || lsq < 1e-10f)
        return fallback;
    const float inv = 1.0f / sqrtf(lsq);
    return {v.x * inv, 0.0f, v.z * inv};
}

inline Vec4f NormalizeQuat(const Vec4f& q)
{
    const float lsq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!IsFiniteF(lsq) || lsq < 1e-12f)
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const float inv = 1.0f / sqrtf(lsq);
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

// Forward (+Z) basis row of BuildNodeLocalMatrix for quaternion q (D3D row-vector convention).
inline Vec3f QuatForwardRowMajor(const Vec4f& rawQ)
{
    const Vec4f q = NormalizeQuat(rawQ);
    const float xx2 = 2.0f * q.x * q.x;
    const float yy2 = 2.0f * q.y * q.y;
    const float xz2 = 2.0f * q.x * q.z;
    const float yz2 = 2.0f * q.y * q.z;
    const float wx2 = 2.0f * q.w * q.x;
    const float wy2 = 2.0f * q.w * q.y;
    return Normalize3Or({xz2 + wy2, yz2 - wx2, 1.0f - xx2 - yy2}, {0.0f, 0.0f, 1.0f});
}

struct SliceReader
{
    const uint8_t* data = nullptr;
    size_t size = 0u;
    size_t pos  = 0u;

    bool has(size_t n) const { return pos <= size && n <= (size - pos); }

    bool skip(size_t n)
    {
        if (!has(n))
            return false;
        pos += n;
        return true;
    }

    bool bytes(void* dst, size_t n)
    {
        if (!has(n))
            return false;
        if (n > 0u)
            memcpy(dst, data + pos, n);
        pos += n;
        return true;
    }

    bool u8(uint8_t* out)
    {
        if (!has(1u))
            return false;
        *out = data[pos++];
        return true;
    }

    bool u16(uint16_t* out)
    {
        uint8_t b[2];
        if (!bytes(b, 2u))
            return false;
        *out = ReadLe16(b);
        return true;
    }

    bool i16(int16_t* out)
    {
        uint8_t b[2];
        if (!bytes(b, 2u))
            return false;
        *out = ReadLeI16(b);
        return true;
    }

    bool u32(uint32_t* out)
    {
        uint8_t b[4];
        if (!bytes(b, 4u))
            return false;
        *out = ReadLe32(b);
        return true;
    }

    bool i32(int32_t* out)
    {
        uint8_t b[4];
        if (!bytes(b, 4u))
            return false;
        *out = ReadLeI32(b);
        return true;
    }

    bool f32(float* out)
    {
        uint32_t bits = 0u;
        if (!u32(&bits))
            return false;
        memcpy(out, &bits, sizeof(float));
        return true;
    }

    bool vec3(Vec3f* out)
    {
        return f32(&out->x) && f32(&out->y) && f32(&out->z);
    }

    bool u32Array(std::vector<uint32_t>* out, size_t maxCount = kMaxRtcArrayCount)
    {
        uint32_t count = 0u;
        if (!u32(&count) || static_cast<size_t>(count) > maxCount)
            return false;
        if (static_cast<size_t>(count) > (size - pos) / 4u)
            return false;
        out->resize(count);
        for (uint32_t i = 0u; i < count; ++i)
            (*out)[i] = ReadLe32(data + pos + static_cast<size_t>(i) * 4u);
        pos += static_cast<size_t>(count) * 4u;
        return true;
    }
};

struct BinaryFileReader
{
#ifdef __vita__
    SceUID fd = -1;

    bool open(const char* path, size_t* outSize)
    {
        if (!path || !outSize)
            return false;
        fd = sceIoOpen(path, SCE_O_RDONLY, 0);
        if (fd < 0)
            return false;
        const SceOff end = sceIoLseek(fd, 0, SCE_SEEK_END);
        if (end < 0 || sceIoLseek(fd, 0, SCE_SEEK_SET) < 0)
        {
            close();
            return false;
        }
        *outSize = static_cast<size_t>(end);
        return true;
    }

    bool readAt(size_t offset, void* dst, size_t bytes)
    {
        if (fd < 0)
            return false;
        if (sceIoLseek(fd, static_cast<SceOff>(offset), SCE_SEEK_SET) < 0)
            return false;
        uint8_t* p = static_cast<uint8_t*>(dst);
        size_t got = 0u;
        const uint32_t began = io_meter::Now();
        while (got < bytes)
        {
            const int r = sceIoRead(fd, p + got, static_cast<unsigned>(bytes - got));
            if (r <= 0)
                return false;
            got += static_cast<size_t>(r);
        }
        io_meter::Add(bytes, began);
        return true;
    }

    void close()
    {
        if (fd >= 0)
        {
            sceIoClose(fd);
            fd = -1;
        }
    }
#else
    FILE* fp = nullptr;

    bool open(const char* path, size_t* outSize)
    {
        if (!path || !outSize)
            return false;
        fp = fopen(path, "rb");
        if (!fp)
            return false;
        if (fseek(fp, 0, SEEK_END) != 0)
        {
            close();
            return false;
        }
        const long end = ftell(fp);
        if (end < 0 || fseek(fp, 0, SEEK_SET) != 0)
        {
            close();
            return false;
        }
        *outSize = static_cast<size_t>(end);
        return true;
    }

    bool readAt(size_t offset, void* dst, size_t bytes)
    {
        if (!fp)
            return false;
        if (fseek(fp, static_cast<long>(offset), SEEK_SET) != 0)
            return false;
        return bytes == 0u || fread(dst, 1u, bytes, fp) == bytes;
    }

    void close()
    {
        if (fp)
        {
            fclose(fp);
            fp = nullptr;
        }
    }
#endif

    ~BinaryFileReader() { close(); }
};

bool VersionHeaderIsLegacy07(const char* ver)
{
    const size_t n = strlen(ver);
    for (size_t i = 0u; i + 3u <= n; ++i)
    {
        if (ver[i] == '.' && ver[i + 1u] == '0' && ver[i + 2u] == '7')
        {
            const char next = ver[i + 3u];
            if (next == '\0' || next == ' ' || next == '\t' || next == '\r' || next == '\n')
                return true;
        }
    }
    return false;
}

inline char FoldLowerAscii(char c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool StrEqIgnoreCase(const char* a, size_t aLen, const char* b)
{
    if (!a || !b)
        return false;
    const size_t bLen = strlen(b);
    if (aLen != bLen)
        return false;
    for (size_t i = 0u; i < aLen; ++i)
    {
        if (FoldLowerAscii(a[i]) != FoldLowerAscii(b[i]))
            return false;
    }
    return true;
}

bool StrEqIgnoreCase(const std::string& a, const char* b)
{
    return StrEqIgnoreCase(a.c_str(), a.size(), b);
}

std::string TrimAndUnquote(const char* s, size_t len)
{
    size_t b = 0u;
    while (b < len && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
        ++b;
    size_t e = len;
    while (e > b && (s[e - 1u] == ' ' || s[e - 1u] == '\t' || s[e - 1u] == '\r' || s[e - 1u] == '\n'))
        --e;
    if (e >= b + 2u && ((s[b] == '"' && s[e - 1u] == '"') || (s[b] == '\'' && s[e - 1u] == '\'')))
    {
        ++b;
        --e;
    }
    return std::string(s + b, e - b);
}

// Tokenizes a single script command line, preserving double-quoted strings as single tokens.
void TokenizeScriptLine(const char* line, size_t len, std::vector<std::string>* outTokens)
{
    outTokens->clear();
    size_t i = 0u;
    while (i < len)
    {
        while (i < len && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r' || line[i] == '\n' || line[i] == '='))
            ++i;
        if (i >= len)
            break;
        if (line[i] == '/' && i + 1u < len && line[i + 1u] == '/')
            break;

        if (line[i] == '"')
        {
            const size_t start = ++i;
            while (i < len && line[i] != '"')
                ++i;
            outTokens->emplace_back(line + start, i - start);
            if (i < len && line[i] == '"')
                ++i;
        }
        else
        {
            const size_t start = i;
            while (i < len && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '\n')
            {
                if (line[i] == '/' && i + 1u < len && line[i + 1u] == '/')
                    break;
                ++i;
            }
            outTokens->emplace_back(line + start, i - start);
        }
    }
}

bool ParseFloatToken(const std::string& tok, float* outVal)
{
    if (tok.empty() || !outVal)
        return false;
    char* endPtr = nullptr;
    const float v = strtof(tok.c_str(), &endPtr);
    if (endPtr == tok.c_str() || !IsFiniteF(v))
        return false;
    *outVal = v;
    return true;
}

bool ParseUintToken(const std::string& tok, uint32_t* outVal)
{
    if (tok.empty() || !outVal)
        return false;
    char* endPtr = nullptr;
    const long v = strtol(tok.c_str(), &endPtr, 0);
    if (endPtr == tok.c_str() || v < 0)
        return false;
    *outVal = static_cast<uint32_t>(v);
    return true;
}

bool HasCommandToken(const std::string& text, const char* targetCmd)
{
    std::vector<std::string> tokens;
    size_t ls = 0u;
    while (ls < text.size())
    {
        size_t le = text.find_first_of("\n;", ls);
        if (le == std::string::npos)
            le = text.size();
        TokenizeScriptLine(text.c_str() + ls, le - ls, &tokens);
        for (size_t ti = 0u; ti < tokens.size(); ++ti)
        {
            if (StrEqIgnoreCase(tokens[ti], targetCmd))
                return true;
        }
        ls = le + 1u;
    }
    return false;
}

bool StartsWithCommandToken(const std::string& text, const char* targetCmd)
{
    std::vector<std::string> tokens;
    size_t ls = 0u;
    while (ls < text.size())
    {
        size_t le = text.find_first_of("\n;", ls);
        if (le == std::string::npos)
            le = text.size();
        TokenizeScriptLine(text.c_str() + ls, le - ls, &tokens);
        if (!tokens.empty())
            return StrEqIgnoreCase(tokens[0], targetCmd);
        ls = le + 1u;
    }
    return false;
}

void CollectNodeChildrenOrdered(const WorldScene& ws, const WorldNode& parent, std::vector<const WorldNode*>* outKids)
{
    outKids->clear();
    if (!parent.childIndices.empty())
    {
        outKids->reserve(parent.childIndices.size());
        for (size_t i = 0u; i < parent.childIndices.size(); ++i)
        {
            const int32_t ci = parent.childIndices[i];
            if (ci >= 0 && static_cast<size_t>(ci) < ws.nodes.size())
                outKids->push_back(&ws.nodes[static_cast<size_t>(ci)]);
        }
        return;
    }

    // Fallback sibling-chain walk via headSonLinkId -> nextLinkId when EvaluateWorldHierarchy wasn't run yet.
    uint32_t sonLink = parent.headSonLinkId;
    size_t guard = 0u;
    while (sonLink != 0u && guard < ws.nodes.size())
    {
        ++guard;
        const WorldNode* son = ws.FindNode(sonLink);
        if (!son)
            break;
        outKids->push_back(son);
        sonLink = son->nextLinkId;
    }
}

Vec3f ExtractWorldNodePosition(const WorldNode& n)
{
    const Vec3f p = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
    if (IsFiniteVec3(p) && (fabsf(p.x) + fabsf(p.y) + fabsf(p.z) > 1e-6f || n.hasSerializedWorldMatrix || n.parentIndex >= 0))
        return p;
    return IsFiniteVec3(n.localTranslation) ? n.localTranslation : Vec3f{0.0f, 0.0f, 0.0f};
}

void ExtractWorldNodePose(const WorldNode& n, Vec3f* outPos, Vec4f* outQuat, float* outYawRad)
{
    const Vec3f pos = ExtractWorldNodePosition(n);
    if (outPos)
        *outPos = pos;

    const bool hasExplicitWorldQuat =
        IsFiniteF(n.worldRotation.x) && IsFiniteF(n.worldRotation.y) &&
        IsFiniteF(n.worldRotation.z) && IsFiniteF(n.worldRotation.w) &&
        (fabsf(n.worldRotation.x) + fabsf(n.worldRotation.y) + fabsf(n.worldRotation.z) > 1e-6f ||
         fabsf(fabsf(n.worldRotation.w) - 1.0f) > 1e-4f);

    if (hasExplicitWorldQuat)
    {
        const Vec4f q = NormalizeQuat(n.worldRotation);
        const float yaw = QuatToHeadingYaw(q);
        if (outQuat)
            *outQuat = q;
        if (outYawRad)
            *outYawRad = yaw;
        return;
    }

    // Fallback to evaluated row-major worldMatrix row 2 (+Z forward) when synthetic nodes only set localRotation.
    const float fx = n.worldMatrix.m[8];
    const float fz = n.worldMatrix.m[10];
    if (IsFiniteF(fx) && IsFiniteF(fz) && (fx * fx + fz * fz > 1e-8f))
    {
        const float yaw = atan2f(fx, fz);
        if (outYawRad)
            *outYawRad = yaw;
        if (outQuat)
            *outQuat = {0.0f, sinf(0.5f * yaw), 0.0f, cosf(0.5f * yaw)};
        return;
    }

    const Vec4f q = NormalizeQuat(n.localRotation);
    if (outQuat)
        *outQuat = q;
    if (outYawRad)
        *outYawRad = QuatToHeadingYaw(q);
}

// The middle of the box of a start or finish and its half width, that of the box around it on the map (0x007375D0,
// 0x004F8EA0). False if the node has no box.
bool ExtractNodeBox(const WorldNode& node, const RaceCourseObjects& objects, Vec3f* center, float* halfWidth)
{
    for (const RaceCourseObjects::Volume& volume : objects.volumes)
    {
        if (volume.linkId != node.objectLinkId)
            continue;
        const float *b = volume.box.m, *w = node.worldMatrix.m;
        float reachX = 0.0f, reachZ = 0.0f, at[3];
        for (int row = 0; row < 4; ++row)
        {
            for (int k = 0; k < 3; ++k)
                at[k] = b[row * 4] * w[k] + b[row * 4 + 1] * w[4 + k] + b[row * 4 + 2] * w[8 + k];
            if (row < 3)
            {
                reachX += 0.5f * fabsf(at[0]);
                reachZ += 0.5f * fabsf(at[2]);
            }
        }
        *center = {at[0] + w[12], at[1] + w[13], at[2] + w[14]};
        *halfWidth = sqrtf(reachX * reachX + reachZ * reachZ);
        return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. Unified Race Course & Checkpoint Gate Builders / Parsers
// ---------------------------------------------------------------------------------------------------------

Vec4f DecodeEmdExpMapRotation(float rx, float ry, float rz)
{
    if (!IsFiniteF(rx) || !IsFiniteF(ry) || !IsFiniteF(rz))
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const float theta = sqrtf(rx * rx + ry * ry + rz * rz);
    if (!IsFiniteF(theta) || theta < 1e-6f)
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const float halfTheta = 0.5f * theta;
    const float s = sinf(halfTheta) / theta;
    return {rx * s, ry * s, rz * s, cosf(halfTheta)};
}

float QuatToHeadingYaw(const Vec4f& quat)
{
    const Vec3f fwd = QuatForwardRowMajor(quat);
    const float hSq = fwd.x * fwd.x + fwd.z * fwd.z;
    return (IsFiniteF(hSq) && hSq > 1e-10f) ? atan2f(fwd.x, fwd.z) : 0.0f;
}

RaceCheckpointGate BuildPoseCheckpointGate(const Vec3f& center, const Vec4f& rotationQuat, float halfWidth,
                                           uint32_t typeFlag, bool isFinishLine)
{
    RaceCheckpointGate g;
    g.center        = center;
    g.nodePos       = center;
    g.rotationQuat  = NormalizeQuat(rotationQuat);
    g.typeFlag      = typeFlag;
    g.isFinishLine  = isFinishLine;
    g.forwardNormal = NormalizeXZOr(QuatForwardRowMajor(g.rotationQuat), {0.0f, 0.0f, 1.0f});
    g.rightAxis     = axes::RightOfForwardXZ(g.forwardNormal);
    g.headingYawRad = atan2f(g.forwardNormal.x, g.forwardNormal.z);
    SetRaceGateHalfWidth(&g, (IsFiniteF(halfWidth) && halfWidth > 0.5f) ? halfWidth : (isFinishLine ? 18.0f : 16.0f));
    return g;
}

RaceCheckpointGate BuildTwinPostCheckpointGate(const Vec3f& posL, const Vec3f& posR)
{
    const Vec3f center = {0.5f * (posL.x + posR.x), 0.5f * (posL.y + posR.y), 0.5f * (posL.z + posR.z)};
    const float dx = posR.x - posL.x;
    const float dz = posR.z - posL.z;
    const float span = sqrtf(dx * dx + dz * dz);

    RaceCheckpointGate g;
    if (IsFiniteF(span) && span > 1e-3f)
    {
        // posL=(-w,0,0), posR=(+w,0,0) -> yaw = pi -> facing (0, 0, -1) (north, with east on the right).
        const float halfYaw = 0.5f * atan2f(dz, -dx);
        g = BuildPoseCheckpointGate(center, {0.0f, sinf(halfYaw), 0.0f, cosf(halfYaw)}, 0.5f * span);
        g.halfWidth = 0.5f * span;
        g.leftPost  = posL;
        g.rightPost = posR;
        g.hasOwnWidth = true;
    }
    else
    {
        g = BuildPoseCheckpointGate(center, {0.0f, 0.0f, 0.0f, 1.0f});
    }
    g.hasTwinPosts = true;
    return g;
}

void SetRaceGateHalfWidth(RaceCheckpointGate* gate, float halfWidth)
{
    gate->halfWidth = halfWidth;
    gate->leftPost  = Sub3(gate->center, Scale3(gate->rightAxis, halfWidth));
    gate->rightPost = Add3(gate->center, Scale3(gate->rightAxis, halfWidth));
}

void SetRaceGateWidthsFromRoads(RaceCourse* course, const WorldTerrain& terrain)
{
    if (!course || !terrain.ground)
        return;
    const std::shared_ptr<const retail_ground::GroundWorld> world = terrain.ground->World();
    if (!world)
        return;
    const auto fit = [&](RaceCheckpointGate* gate)
    {
        if (!gate->hasOwnWidth)
            SetRaceGateHalfWidth(gate, RaceGateHalfWidth(world->roads, gate->center.x, gate->center.z));
    };
    for (RaceCheckpointGate& gate : course->checkpoints)
        fit(&gate);
    if (course->hasFinishGate)
        fit(&course->finishGate);
}

uint32_t ExtractMissionCoursesFromWorldScene(const WorldScene& ws, std::vector<RaceCourse>* outCourses,
                                             const RaceCourseObjects& objects)
{
    if (!outCourses)
        return 0u;
    outCourses->clear();

    std::vector<std::string> tokens;
    std::vector<const WorldNode*> children;
    std::vector<const WorldNode*> grandChildren;

    for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
    {
        const WorldNode& parentNode = ws.nodes[ni];
        if (parentNode.userDefineLinkId == 0u)
            continue;
        const WorldUserDefine* ud = ws.FindUserDefine(parentNode.userDefineLinkId);
        if (!ud || !StartsWithCommandToken(ud->text, "MISSION_COURSE"))
            continue;

        RaceCourse course;
        course.source   = RaceCourseSource::MissionCourseScene;
        course.lapCount = 1u;

        // Parse parent MISSION_COURSE UserDefine_Z directives (0x004F4DB0).
        size_t ls = 0u;
        while (ls < ud->text.size())
        {
            size_t le = ud->text.find_first_of("\n;", ls);
            if (le == std::string::npos)
                le = ud->text.size();
            TokenizeScriptLine(ud->text.c_str() + ls, le - ls, &tokens);
            ls = le + 1u;
            if (tokens.empty())
                continue;

            if (StrEqIgnoreCase(tokens[0], "EditRaceName") && tokens.size() >= 2u)
            {
                course.name    = tokens[1];
                course.nameCrc = DpcNameId(course.name.c_str());
            }
            else if ((StrEqIgnoreCase(tokens[0], "EditRaceNbLoop") || StrEqIgnoreCase(tokens[0], "EditRaceNbLap")) &&
                     tokens.size() >= 2u)
            {
                uint32_t loops = 0u;
                if (ParseUintToken(tokens[1], &loops))
                {
                    course.rawNbLoop = loops;
                    course.lapCount  = (loops >= 1u) ? loops : 1u;
                }
            }
            else if (StrEqIgnoreCase(tokens[0], "editRaceNbIA") && tokens.size() >= 2u) // 0x004F4F77
            {
                uint32_t drivers = 0u;
                if (ParseUintToken(tokens[1], &drivers))
                    course.nbAiHint = static_cast<int32_t>(drivers);
            }
            else if (StrEqIgnoreCase(tokens[0], "editRaceMode") && tokens.size() >= 2u)
            {
                ParseUintToken(tokens[1], &course.raceMode);
            }
            else if (StrEqIgnoreCase(tokens[0], "EditRaceScenario") && tokens.size() >= 2u)
            {
                ParseUintToken(tokens[1], &course.raceScenario);
            }
        }

        course.isCircuit = (course.lapCount > 1u);

        // Walk child Node_Z list in order: EditRaceStart, ordered EditRaceCheck (CP_LEFT/CP_RIGHT), EditRaceEnd.
        bool hasStart = false;
        CollectNodeChildrenOrdered(ws, parentNode, &children);
        for (size_t ci = 0u; ci < children.size(); ++ci)
        {
            const WorldNode& child = *children[ci];
            if (course.trackCurves.empty() && child.objectLinkId != 0u) // 0x00623AC0
                for (const WorldSpline& spline : objects.splines)
                    if (spline.linkId == child.objectLinkId)
                        course.trackCurves = spline.segments;
            if (child.userDefineLinkId == 0u)
                continue;
            const WorldUserDefine* cud = ws.FindUserDefine(child.userDefineLinkId);
            if (!cud)
                continue;

            if (HasCommandToken(cud->text, "EditRaceStart"))
            {
                ExtractWorldNodePose(child, &course.startPos, &course.startRotQuat, &course.startYawRad);
                ExtractNodeBox(child, objects, &course.startPos, &course.startHalfWidth);
                hasStart = true;
            }
            else if (HasCommandToken(cud->text, "EditRaceCheck"))
            {
                const WorldNode* leftNode  = nullptr;
                const WorldNode* rightNode = nullptr;
                CollectNodeChildrenOrdered(ws, child, &grandChildren);
                for (size_t gi = 0u; gi < grandChildren.size(); ++gi)
                {
                    const WorldNode& gc = *grandChildren[gi];
                    if (gc.userDefineLinkId == 0u)
                        continue;
                    const WorldUserDefine* gud = ws.FindUserDefine(gc.userDefineLinkId);
                    if (!gud)
                        continue;
                    if (!leftNode && HasCommandToken(gud->text, "CP_LEFT"))
                        leftNode = &gc;
                    else if (!rightNode && HasCommandToken(gud->text, "CP_RIGHT"))
                        rightNode = &gc;
                }

                if (leftNode && rightNode)
                {
                    const Vec3f posL = ExtractWorldNodePosition(*leftNode);
                    const Vec3f posR = ExtractWorldNodePosition(*rightNode);
                    course.checkpoints.push_back(BuildTwinPostCheckpointGate(posL, posR));
                    course.checkpoints.back().nodePos = ExtractWorldNodePosition(child);
                }
                else
                {
                    Vec3f cpPos = {0.0f, 0.0f, 0.0f};
                    Vec4f cpRot = {0.0f, 0.0f, 0.0f, 1.0f};
                    ExtractWorldNodePose(child, &cpPos, &cpRot, nullptr);
                    course.checkpoints.push_back(BuildPoseCheckpointGate(cpPos, cpRot, 16.0f, 0u));
                }
            }
            else if (HasCommandToken(cud->text, "EditRaceEnd"))
            {
                const WorldNode* leftNode  = nullptr;
                const WorldNode* rightNode = nullptr;
                CollectNodeChildrenOrdered(ws, child, &grandChildren);
                for (size_t gi = 0u; gi < grandChildren.size(); ++gi)
                {
                    const WorldNode& gc = *grandChildren[gi];
                    if (gc.userDefineLinkId == 0u)
                        continue;
                    const WorldUserDefine* gud = ws.FindUserDefine(gc.userDefineLinkId);
                    if (!gud)
                        continue;
                    if (!leftNode && HasCommandToken(gud->text, "CP_LEFT"))
                        leftNode = &gc;
                    else if (!rightNode && HasCommandToken(gud->text, "CP_RIGHT"))
                        rightNode = &gc;
                }

                if (leftNode && rightNode)
                {
                    course.finishGate = BuildTwinPostCheckpointGate(
                        ExtractWorldNodePosition(*leftNode), ExtractWorldNodePosition(*rightNode));
                    course.finishGate.isFinishLine = true;
                    course.finishGate.nodePos = ExtractWorldNodePosition(child);
                }
                else
                {
                    Vec3f endPos = {0.0f, 0.0f, 0.0f};
                    Vec4f endRot = {0.0f, 0.0f, 0.0f, 1.0f};
                    ExtractWorldNodePose(child, &endPos, &endRot, nullptr);
                    float endHalfWidth = 0.0f;
                    const bool hasBox = ExtractNodeBox(child, objects, &endPos, &endHalfWidth);
                    course.finishGate = BuildPoseCheckpointGate(endPos, endRot, endHalfWidth, 0u, true);
                    course.finishGate.hasOwnWidth = hasBox;
                }
                course.hasFinishGate = true;
            }
        }

        if (!hasStart)
            ExtractWorldNodePose(parentNode, &course.startPos, &course.startRotQuat, &course.startYawRad);

        // A finish on the start is the start
        const float fromStartX = course.finishGate.center.x - course.startPos.x;
        const float fromStartZ = course.finishGate.center.z - course.startPos.z;
        if (hasStart && course.hasFinishGate && course.startHalfWidth > 0.0f && fromStartX * fromStartX + fromStartZ * fromStartZ < 1.0f)
        {
            course.finishGate = BuildPoseCheckpointGate(course.startPos, course.startRotQuat, course.startHalfWidth, 0u, true);
            course.finishGate.hasOwnWidth = true;
        }

        if (!course.checkpoints.empty() || course.hasFinishGate)
        {
            outCourses->push_back(static_cast<RaceCourse&&>(course));
        }
    }

    return static_cast<uint32_t>(outCourses->size());
}

namespace
{

bool DecodeRecordBody(const uint8_t* recBody, uint32_t unpSize, uint32_t cmpSize,
                      std::vector<uint8_t>* scratch, const uint8_t** outPayload)
{
    if (!recBody || !outPayload)
        return false;
    if (cmpSize == 0u)
    {
        *outPayload = recBody;
        return true;
    }
    scratch->resize(unpSize);
    if (unpSize > 0u && !DpcDecodeRS(recBody, cmpSize, scratch->data(), unpSize))
        return false;
    *outPayload = scratch->data();
    return true;
}

bool IsCourseSceneClass(uint32_t classCrc)
{
    return classCrc == kClassCrcNodeZ || classCrc == kClassCrcUserDefineZ || classCrc == kClassCrcLodZ ||
           classCrc == kClassCrcSplineGraphZ || classCrc == kClassCrcCollisionVolZ ||
           classCrc == kClassCrcSplineZ; // the ring of a camp
}

bool IngestCourseSceneRecord(WorldScene* ws, RaceCourseObjects* objects, uint32_t classCrc, uint32_t linkId,
                             const uint8_t* hdrPtr, uint32_t headerSize,
                             const uint8_t* bodyPtr, uint32_t bodySize)
{
    if (classCrc == kClassCrcNodeZ)
    {
        uint32_t nameCrc = 0u;
        if (!ParseRtcHeaderPayload(hdrPtr, headerSize, ws->isLegacy07, &nameCrc))
            return false;
        WorldNode n;
        n.linkId  = linkId;
        n.nameCrc = nameCrc;
        if (!ParseNodePayload(bodyPtr, bodySize, &n))
            return false;
        ws->nodes.push_back(static_cast<WorldNode&&>(n));
        return true;
    }
    if (classCrc == kClassCrcUserDefineZ)
    {
        uint32_t nameCrc = 0u;
        if (!ParseRtcHeaderPayload(hdrPtr, headerSize, ws->isLegacy07, &nameCrc))
            return false;
        WorldUserDefine ud;
        ud.linkId  = linkId;
        ud.nameCrc = nameCrc;
        if (!ParseUserDefinePayload(bodyPtr, bodySize, &ud))
            return false;
        ws->userDefines.push_back(static_cast<WorldUserDefine&&>(ud));
        return true;
    }
    if ((classCrc == kClassCrcSplineGraphZ || classCrc == kClassCrcSplineZ) && objects)
    {
        WorldSpline spline;
        spline.linkId = linkId;
        if (!ParseSplinePayload(bodyPtr, bodySize, &spline, classCrc == kClassCrcSplineGraphZ))
            return false;
        objects->splines.push_back(static_cast<WorldSpline&&>(spline));
        return true;
    }
    if (classCrc == kClassCrcCollisionVolZ && objects)
    {
        // A count, then for each box its matrix and the inverse
        RaceCourseObjects::Volume volume;
        volume.linkId = linkId;
        if (bodySize < 4u + sizeof(volume.box.m) || ReadLe32(bodyPtr) == 0u)
            return false;
        for (uint32_t i = 0u; i < 16u; ++i)
            volume.box.m[i] = ReadLeF32(bodyPtr + 4u + i * 4u);
        objects->volumes.push_back(volume);
        return true;
    }
    if (classCrc == kClassCrcLodZ)
    {
        DpcLod dl;
        dl.linkId = linkId;
        if (!ParseObjectHeaderPayload(hdrPtr, headerSize, &dl.header, nullptr, ws->isLegacy07) ||
            !ParseLodPayload(bodyPtr, bodySize, &dl))
        {
            return false;
        }
        WorldLodLink wl;
        wl.linkId           = linkId;
        wl.header           = dl.header;
        wl.drawRange        = dl.drawRange;
        wl.partLinkIds      = static_cast<std::vector<uint32_t>&&>(dl.partLinkIds);
        wl.skelLinkId       = dl.skelLinkId;
        wl.userDefineLinkId = dl.worldRefLinkId;
        ws->lodLinks.push_back(static_cast<WorldLodLink&&>(wl));
        return true;
    }
    return true;
}

bool NodeHasWord(const WorldScene& ws, const WorldNode& node, const char* word)
{
    const WorldUserDefine* text = node.userDefineLinkId != 0u ? ws.FindUserDefine(node.userDefineLinkId) : nullptr;
    if (!text)
        return false;
    std::vector<std::string> tokens;
    std::string flat = text->text;
    std::replace_if(flat.begin(), flat.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    TokenizeScriptLine(flat.c_str(), strlen(flat.c_str()), &tokens);
    return std::any_of(tokens.begin(), tokens.end(), [&](const std::string& t) { return StrEqIgnoreCase(t, word); });
}

// The box of a node with a CollisionVol_Z, unit cube to world
bool PlacedVolume(const RaceCourseObjects& objects, const WorldNode& node, Mat4* box)
{
    for (const RaceCourseObjects::Volume& v : objects.volumes)
        if (v.linkId == node.objectLinkId)
        {
            *box = MulMat4RowMajor(v.box, node.worldMatrix);
            return true;
        }
    return false;
}

} // namespace

uint32_t ExtractFallingPlaces(const WorldScene& ws, const RaceCourseObjects& objects, std::vector<FallingPlace>* out)
{
    const size_t before = out->size();
    for (const WorldNode& volume : ws.nodes)
    {
        FallingPlace place;
        if (!NodeHasWord(ws, volume, kStartAnimated) || !PlacedVolume(objects, volume, &place.startBox))
            continue;
        for (const WorldNode& node : ws.nodes)
        {
            if (node.parentLinkId != volume.linkId || node.objectLinkId == 0u)
                continue;
            place.nodeLinkId = node.linkId;
            place.objectLinkId = node.objectLinkId;
            place.world = node.worldMatrix;
            place.scale = node.worldScale;
            out->push_back(place);
        }
    }
    return static_cast<uint32_t>(out->size() - before);
}

uint32_t ExtractSandStormPlaces(const WorldScene& ws, const RaceCourseObjects& objects, std::vector<SandStormPlace>* out)
{
    if (!out)
        return 0u;
    out->clear();
    const auto hasWord = [&](const WorldNode& node, const char* word) { return NodeHasWord(ws, node, word); };
    const auto placedBox = [&](const WorldNode& node, Mat4* box) { return PlacedVolume(objects, node, box); };
    for (const WorldNode& node : ws.nodes)
    {
        Mat4 box;
        if (!hasWord(node, "SAND") || !placedBox(node, &box))
            continue;
        const float* m = box.m;
        SandStormPlace place;
        place.centre = {m[12], m[13], m[14]};
        place.halfX = 0.8f * 0.5f * std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
        place.halfZ = 0.8f * 0.5f * std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
        const WorldNode* above = &node;
        for (uint32_t depth = 0u; depth < 32u && above && !place.hasStartBox; ++depth)
        {
            above = above->parentLinkId != 0u ? ws.FindNode(above->parentLinkId) : nullptr;
            if (above && hasWord(*above, "STARTFX"))
                place.hasStartBox = placedBox(*above, &place.startBox);
        }
        out->push_back(place);
    }
    return static_cast<uint32_t>(out->size());
}

uint32_t ExtractMissionCoursesFromDpcMemory(const uint8_t* data, size_t size, std::vector<RaceCourse>* outCourses)
{
    if (!outCourses)
        return 0u;
    outCourses->clear();
    if (!data || size < kDpcHeaderBytes)
        return 0u;

    WorldScene ws;
    RaceCourseObjects objects;
    memcpy(ws.versionString, data, 255u);
    ws.versionString[255] = '\0';
    ws.isLegacy07 = VersionHeaderIsLegacy07(ws.versionString);

    const uint32_t blockCount = ReadLe32(data + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
        return 0u;

    std::vector<uint8_t> unpackScratch;
    size_t blockOff = kDpcHeaderBytes;
    for (uint32_t bi = 0u; bi < blockCount; ++bi)
    {
        const size_t descOff    = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(data + descOff + 0x00u);
        const uint32_t blkBytes = ReadLe32(data + descOff + 0x04u);
        if (blockOff > size || static_cast<size_t>(blkBytes) > (size - blockOff))
            return 0u;

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < objCount; ++oi)
        {
            if (pos + kDpcRecordHeaderBytes > static_cast<size_t>(blkBytes))
                return 0u;
            const uint8_t* rec = data + blockOff + pos;
            const uint32_t dataSize   = ReadLe32(rec + 0x00u);
            const uint32_t headerSize = ReadLe32(rec + 0x04u);
            const uint32_t unpSize    = ReadLe32(rec + 0x08u);
            const uint32_t cmpSize    = ReadLe32(rec + 0x0Cu);
            const uint32_t classCrc   = ReadLe32(rec + 0x10u);
            const uint32_t linkId     = ReadLe32(rec + 0x14u);

            if (headerSize > dataSize || static_cast<size_t>(dataSize) > (static_cast<size_t>(blkBytes) - pos - kDpcRecordHeaderBytes))
                return 0u;

            if (IsCourseSceneClass(classCrc))
            {
                const uint8_t* hdrPtr  = rec + kDpcRecordHeaderBytes;
                const uint8_t* rawBody = hdrPtr + headerSize;
                const uint8_t* bodyPtr = nullptr;
                if (!DecodeRecordBody(rawBody, unpSize, cmpSize, &unpackScratch, &bodyPtr))
                    return 0u;
                IngestCourseSceneRecord(&ws, &objects, classCrc, linkId, hdrPtr, headerSize, bodyPtr, unpSize);
            }
            pos += kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
        }
        blockOff += (static_cast<size_t>(blkBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    EvaluateWorldHierarchy(&ws);
    return ExtractMissionCoursesFromWorldScene(ws, outCourses, objects);
}

bool LoadCourseSceneFromDpcFile(const char* dpcPath, WorldScene* outScene, RaceCourseObjects* outObjects)
{
    if (!dpcPath || !outScene || !outObjects)
        return false;

    BinaryFileReader file;
    size_t fileSize = 0u;
    if (!file.open(dpcPath, &fileSize) || fileSize < kDpcHeaderBytes)
        return false;

    uint8_t hdr[kDpcHeaderBytes];
    if (!file.readAt(0u, hdr, kDpcHeaderBytes))
        return false;

    WorldScene& ws = *outScene;
    RaceCourseObjects& objects = *outObjects;
    memcpy(ws.versionString, hdr, 255u);
    ws.versionString[255] = '\0';
    ws.isLegacy07 = VersionHeaderIsLegacy07(ws.versionString);

    const uint32_t blockCount = ReadLe32(hdr + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
        return false;

    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackScratch;
    size_t blockOff = kDpcHeaderBytes;

    for (uint32_t bi = 0u; bi < blockCount; ++bi)
    {
        const size_t descOff    = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(hdr + descOff + 0x00u);
        const uint32_t blkBytes = ReadLe32(hdr + descOff + 0x04u);
        if (blockOff > fileSize || static_cast<size_t>(blkBytes) > (fileSize - blockOff))
            return false;

        // Skip multi-megabyte sparse Binary_Z terrain grid blocks (e.g. USA1.DPC Block[0..3]) by peeking
        // 24-byte record headers directly, while reading dense scene-graph blocks (e.g. Block[4]) in one read.
        if (blkBytes > (2u * 1024u * 1024u) && objCount <= 128u)
        {
            size_t pos = 0u;
            for (uint32_t oi = 0u; oi < objCount; ++oi)
            {
                if (pos + kDpcRecordHeaderBytes > static_cast<size_t>(blkBytes))
                    return false;
                uint8_t recHdr[kDpcRecordHeaderBytes];
                if (!file.readAt(blockOff + pos, recHdr, kDpcRecordHeaderBytes))
                    return false;
                const uint32_t dataSize   = ReadLe32(recHdr + 0x00u);
                const uint32_t headerSize = ReadLe32(recHdr + 0x04u);
                const uint32_t unpSize    = ReadLe32(recHdr + 0x08u);
                const uint32_t cmpSize    = ReadLe32(recHdr + 0x0Cu);
                const uint32_t classCrc   = ReadLe32(recHdr + 0x10u);
                const uint32_t linkId     = ReadLe32(recHdr + 0x14u);
                if (headerSize > dataSize ||
                    static_cast<size_t>(dataSize) > (static_cast<size_t>(blkBytes) - pos - kDpcRecordHeaderBytes))
                {
                    return false;
                }
                if (IsCourseSceneClass(classCrc))
                {
                    blockBuf.resize(dataSize);
                    if (dataSize > 0u && !file.readAt(blockOff + pos + kDpcRecordHeaderBytes, blockBuf.data(), dataSize))
                        return false;
                    const uint8_t* bodyPtr = nullptr;
                    if (!DecodeRecordBody(blockBuf.data() + headerSize, unpSize, cmpSize, &unpackScratch, &bodyPtr))
                        return false;
                    IngestCourseSceneRecord(&ws, &objects, classCrc, linkId, blockBuf.data(), headerSize, bodyPtr, unpSize);
                }
                pos += kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
            }
        }
        else if (blkBytes > 0u)
        {
            blockBuf.resize(blkBytes);
            if (!file.readAt(blockOff, blockBuf.data(), blkBytes))
                return false;

            size_t pos = 0u;
            for (uint32_t oi = 0u; oi < objCount; ++oi)
            {
                if (pos + kDpcRecordHeaderBytes > static_cast<size_t>(blkBytes))
                    return false;
                const uint8_t* rec        = blockBuf.data() + pos;
                const uint32_t dataSize   = ReadLe32(rec + 0x00u);
                const uint32_t headerSize = ReadLe32(rec + 0x04u);
                const uint32_t unpSize    = ReadLe32(rec + 0x08u);
                const uint32_t cmpSize    = ReadLe32(rec + 0x0Cu);
                const uint32_t classCrc   = ReadLe32(rec + 0x10u);
                const uint32_t linkId     = ReadLe32(rec + 0x14u);
                if (headerSize > dataSize ||
                    static_cast<size_t>(dataSize) > (static_cast<size_t>(blkBytes) - pos - kDpcRecordHeaderBytes))
                {
                    return false;
                }
                if (IsCourseSceneClass(classCrc))
                {
                    const uint8_t* hdrPtr  = rec + kDpcRecordHeaderBytes;
                    const uint8_t* bodyPtr = nullptr;
                    if (!DecodeRecordBody(hdrPtr + headerSize, unpSize, cmpSize, &unpackScratch, &bodyPtr))
                        return false;
                    IngestCourseSceneRecord(&ws, &objects, classCrc, linkId, hdrPtr, headerSize, bodyPtr, unpSize);
                }
                pos += kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
            }
        }

        blockOff += (static_cast<size_t>(blkBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    std::vector<uint8_t>().swap(blockBuf);
    std::vector<uint8_t>().swap(unpackScratch);
    file.close();

    EvaluateWorldHierarchy(&ws);
    return true;
}

uint32_t ExtractMissionCoursesFromDpcFile(const char* dpcPath, std::vector<RaceCourse>* outCourses)
{
    if (!outCourses)
        return 0u;
    outCourses->clear();
    WorldScene ws;
    RaceCourseObjects objects;
    return LoadCourseSceneFromDpcFile(dpcPath, &ws, &objects) ? ExtractMissionCoursesFromWorldScene(ws, outCourses, objects)
                                                              : 0u;
}

float GetCourseCheckpointBonusSec(const RaceCourse& course, uint32_t cpIndex)
{
    if (cpIndex < course.checkpointBonusesSec.size())
        return course.checkpointBonusesSec[cpIndex];
    return course.checkpointBonusSec;
}

const char* ChallengeRuleModeLabel(ChallengeRuleMode mode)
{
    switch (mode)
    {
        case ChallengeRuleMode::SeekAndDestroy:  return "SEEK & DESTROY";
        case ChallengeRuleMode::HelicoChase:     return "CHOPPER CHASE";
        case ChallengeRuleMode::KnockOut:        return "KNOCK-OUT";
        case ChallengeRuleMode::CheckpointTimer: return "CP ATTACK";
        case ChallengeRuleMode::TimeTrial:       return "TIME TRIAL";
        case ChallengeRuleMode::Raid:            return "RAID";
        case ChallengeRuleMode::CircuitRace:     return "CIRCUIT";
        case ChallengeRuleMode::CareerCheckpoint:
        default:                                 return "CHECKPOINT";
    }
}

constexpr uint32_t kGateTypeUnset = ~0u;

uint32_t ParseEmdCoursesFromTscText(const char* text, size_t textLen, std::vector<RaceCourse>* outCourses)
{
    if (!outCourses)
        return 0u;
    outCourses->clear();
    if (!text || textLen == 0u)
        return 0u;

    // Strip /* ... */ block comments while preserving line structure.
    std::string cleaned;
    cleaned.reserve(textLen);
    for (size_t i = 0u; i < textLen;)
    {
        if (i + 1u < textLen && text[i] == '/' && text[i + 1u] == '*')
        {
            i += 2u;
            while (i + 1u < textLen && !(text[i] == '*' && text[i + 1u] == '/'))
            {
                if (text[i] == '\n')
                    cleaned.push_back('\n');
                ++i;
            }
            if (i + 1u < textLen)
                i += 2u;
            else
                break;
        }
        else
        {
            cleaned.push_back(text[i++]);
        }
    }
    bool inBlock = false;
    RaceCourse cur;
    bool hasStartPos = false;
    bool hasEndPos   = false;
    Vec3f endPos     = {0.0f, 0.0f, 0.0f};
    Vec4f endRot     = {0.0f, 0.0f, 0.0f, 1.0f};

    std::vector<std::string> tokens;
    size_t ls = 0u;
    while (ls < cleaned.size())
    {
        size_t le = cleaned.find_first_of("\n;", ls);
        if (le == std::string::npos)
            le = cleaned.size();
        TokenizeScriptLine(cleaned.c_str() + ls, le - ls, &tokens);
        ls = le + 1u;
        if (tokens.empty())
            continue;

        const std::string& cmd = tokens[0];
        if (StrEqIgnoreCase(cmd, "EMD_Begin"))
        {
            inBlock = true;
            cur = RaceCourse();
            cur.source   = RaceCourseSource::EmdScript;
            cur.lapCount = 1u;
            if (tokens.size() >= 2u)
            {
                cur.name    = tokens[1];
                cur.nameCrc = DpcNameId(cur.name.c_str());
            }
            hasStartPos = false;
            hasEndPos   = false;
            endPos      = {0.0f, 0.0f, 0.0f};
            endRot      = {0.0f, 0.0f, 0.0f, 1.0f};
            continue;
        }

        if (!inBlock)
            continue;

        if (StrEqIgnoreCase(cmd, "EMD_End"))
        {
            inBlock = false;
            cur.isCircuit = (cur.lapCount > 1u);
            for (RaceCheckpointGate& gate : cur.checkpoints) // 0x005512C0: the scenario may come after the checkpoints
                if (gate.typeFlag == kGateTypeUnset)
                    gate.typeFlag = cur.raceScenario == 7u || cur.raceScenario == 8u ? 2u : 1u;
            if (hasEndPos)
            {
                cur.finishGate    = BuildPoseCheckpointGate(endPos, endRot, 18.0f, 0u, true);
                cur.hasFinishGate = true;
            }
            if (hasStartPos || !cur.checkpoints.empty() || cur.hasFinishGate)
            {
                outCourses->push_back(static_cast<RaceCourse&&>(cur));
            }
            continue;
        }

        if (StrEqIgnoreCase(cmd, "EMD_SetName") && tokens.size() >= 2u)
        {
            if (tokens.size() == 2u)
            {
                cur.name = tokens[1];
            }
            else
            {
                cur.name = tokens[1];
                for (size_t k = 2u; k < tokens.size(); ++k)
                {
                    cur.name.push_back(' ');
                    cur.name += tokens[k];
                }
            }
            cur.nameCrc = DpcNameId(cur.name.c_str());
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetRaceMode") && tokens.size() >= 2u)
        {
            ParseUintToken(tokens[1], &cur.raceMode);
        }
        else if ((StrEqIgnoreCase(cmd, "EMD_SetNbLoop") || StrEqIgnoreCase(cmd, "EMD_SetNbLap")) &&
                 tokens.size() >= 2u)
        {
            uint32_t loops = 0u;
            if (ParseUintToken(tokens[1], &loops))
            {
                cur.rawNbLoop = loops;
                cur.lapCount  = (loops >= 1u) ? loops : 1u;
            }
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetRaceScenario") && tokens.size() >= 2u)
        {
            ParseUintToken(tokens[1], &cur.raceScenario);
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetTimer") && tokens.size() >= 2u)
        {
            ParseFloatToken(tokens[1], &cur.timeLimitSec);
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetTimerCheckBonus") && tokens.size() >= 2u)
        {
            ParseFloatToken(tokens[1], &cur.checkpointBonusSec);
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetCheckpointTimerBonus") && tokens.size() >= 2u)
        {
            float bonus = 0.0f;
            if (ParseFloatToken(tokens[1], &bonus))
                cur.checkpointBonusesSec.push_back(bonus);
        }
        else if (StrEqIgnoreCase(cmd, "EMD_ForceStartPosition") && tokens.size() >= 3u)
        {
            float fx = 0.0f, fz = 0.0f;
            if (ParseFloatToken(tokens[1], &fx) && ParseFloatToken(tokens[2], &fz))
                cur.forcedStartPositionsXZ.push_back({fx, fz});
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetWeatherScenario") && tokens.size() >= 2u)
        {
            ParseUintToken(tokens[1], &cur.weatherScenarioId);
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetNbIA"))
        {
            if (tokens.size() < 2u)
            {
                cur.nbAiHint = 0;
            }
            else
            {
                char* endPtr = nullptr;
                const long v = strtol(tokens[1].c_str(), &endPtr, 10);
                if (endPtr != tokens[1].c_str())
                {
                    if (v < 0L)
                        cur.nbAiHint = 0;
                    else if (v > 32L)
                        cur.nbAiHint = 32;
                    else
                        cur.nbAiHint = static_cast<int32_t>(v);
                }
                else
                {
                    cur.nbAiHint = 0;
                }
            }
        }
        else if (StrEqIgnoreCase(cmd, "EMD_HideStartEnd"))
        {
            cur.hideStartEnd = true;
        }
        else if (StrEqIgnoreCase(cmd, "EMD_AddReward") && tokens.size() >= 3u)
        {
            uint32_t place = 99u;
            uint32_t reward = 0u;
            if (ParseUintToken(tokens[1], &place) && place == 0u && ParseUintToken(tokens[2], &reward))
                cur.firstPlaceFuelReward = reward;
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetStartPos") && tokens.size() >= 4u)
        {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (ParseFloatToken(tokens[1], &x) && ParseFloatToken(tokens[2], &y) && ParseFloatToken(tokens[3], &z))
            {
                cur.startPos = {x, y, z};
                hasStartPos  = true;
            }
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetStartRot") && tokens.size() >= 2u)
        {
            if (tokens.size() >= 4u)
            {
                float rx = 0.0f, ry = 0.0f, rz = 0.0f;
                if (ParseFloatToken(tokens[1], &rx) && ParseFloatToken(tokens[2], &ry) && ParseFloatToken(tokens[3], &rz))
                {
                    cur.startRotQuat = DecodeEmdExpMapRotation(rx, ry, rz);
                    cur.startYawRad  = QuatToHeadingYaw(cur.startRotQuat);
                }
            }
            else
            {
                float deg = 0.0f;
                if (ParseFloatToken(tokens[1], &deg))
                {
                    const float rad = deg * (3.14159265358979323846f / 180.0f);
                    cur.startRotQuat = DecodeEmdExpMapRotation(0.0f, rad, 0.0f);
                    cur.startYawRad  = QuatToHeadingYaw(cur.startRotQuat);
                }
            }
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetCheckpoint") && tokens.size() >= 7u)
        {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            float rx = 0.0f, ry = 0.0f, rz = 0.0f;
            if (ParseFloatToken(tokens[1], &x) && ParseFloatToken(tokens[2], &y) && ParseFloatToken(tokens[3], &z) &&
                ParseFloatToken(tokens[4], &rx) && ParseFloatToken(tokens[5], &ry) && ParseFloatToken(tokens[6], &rz))
            {
                uint32_t typeFlag = kGateTypeUnset;
                if (tokens.size() >= 9u) // cmd, x y z, rotation in four numbers, type (0x005512C0)
                    ParseUintToken(tokens[8], &typeFlag);

                const Vec4f q = DecodeEmdExpMapRotation(rx, ry, rz);
                cur.checkpoints.push_back(BuildPoseCheckpointGate({x, y, z}, q, 16.0f, typeFlag));
            }
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetEndPos") && tokens.size() >= 4u)
        {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (ParseFloatToken(tokens[1], &x) && ParseFloatToken(tokens[2], &y) && ParseFloatToken(tokens[3], &z))
            {
                endPos    = {x, y, z};
                hasEndPos = true;
            }
        }
        else if (StrEqIgnoreCase(cmd, "EMD_SetEndRot") && tokens.size() >= 2u)
        {
            if (tokens.size() >= 4u)
            {
                float rx = 0.0f, ry = 0.0f, rz = 0.0f;
                if (ParseFloatToken(tokens[1], &rx) && ParseFloatToken(tokens[2], &ry) && ParseFloatToken(tokens[3], &rz))
                    endRot = DecodeEmdExpMapRotation(rx, ry, rz);
            }
            else
            {
                float deg = 0.0f;
                if (ParseFloatToken(tokens[1], &deg))
                {
                    const float rad = deg * (3.14159265358979323846f / 180.0f);
                    endRot = DecodeEmdExpMapRotation(0.0f, rad, 0.0f);
                }
            }
        }
    }

    return static_cast<uint32_t>(outCourses->size());
}

uint32_t ParseEmdCoursesFromTscFile(const char* tscPath, std::vector<RaceCourse>* outCourses)
{
    if (!outCourses)
        return 0u;
    outCourses->clear();
    if (!tscPath)
        return 0u;

    BinaryFileReader file;
    size_t fileSize = 0u;
    if (!file.open(tscPath, &fileSize) || fileSize == 0u || fileSize > (64u * 1024u * 1024u))
        return 0u;

    std::vector<char> buf(fileSize);
    if (!file.readAt(0u, buf.data(), fileSize))
        return 0u;
    file.close();

    return ParseEmdCoursesFromTscText(buf.data(), buf.size(), outCourses);
}

bool BuildCheckpointCourseFromRoad(const WorldTerrain& terrain, uint32_t roadIndex, RaceCourse* outCourse,
                                   float gateSpacingMeters, uint32_t maxCheckpoints, uint32_t lapCount)
{
    if (!outCourse || terrain.roads.empty() || roadIndex >= terrain.roads.size())
        return false;

    const RoadPolyline& road = terrain.roads[roadIndex];
    const float roadLen = road.totalLengthMeters;
    if (!IsFiniteF(roadLen) || roadLen < 40.0f || road.points.size() < 2u)
        return false;

    RaceCourse course;
    course.source     = RaceCourseSource::SynthesizedRoad;
    course.lapCount   = (lapCount >= 1u) ? lapCount : 1u;
    course.rawNbLoop  = (course.lapCount > 1u) ? course.lapCount : 0u;
    course.isCircuit  = road.closedLoop && (course.lapCount > 1u);
    course.raceMode   = course.isCircuit ? 0u : 5u;

    char nameBuf[48];
    snprintf(nameBuf, sizeof(nameBuf), "ROAD_COURSE_%u", static_cast<unsigned>(roadIndex));
    course.name    = nameBuf;
    course.nameCrc = DpcNameId(course.name.c_str());

    const float startDist = std::min(24.0f, 0.10f * roadLen);
    Vec3f startFwd = {0.0f, 0.0f, 1.0f};
    if (!GetRoadSpawnPose(terrain, roadIndex, startDist, &course.startPos, &course.startYawRad, &startFwd))
    {
        if (!SampleRoadCenterline(terrain, roadIndex, startDist, &course.startPos, &startFwd))
            return false;
        course.startYawRad = atan2f(startFwd.x, startFwd.z);
    }
    course.startRotQuat = {0.0f, sinf(0.5f * course.startYawRad), 0.0f, cosf(0.5f * course.startYawRad)};

    const uint32_t capCp = (maxCheckpoints >= 1u) ? maxCheckpoints : 8u;
    float reqSpacing = (IsFiniteF(gateSpacingMeters) && gateSpacingMeters >= 12.0f) ? gateSpacingMeters : 35.0f;

    const float usableSpan = course.isCircuit
        ? roadLen
        : std::max(24.0f, roadLen - startDist - std::min(12.0f, 0.05f * roadLen));

    uint32_t numIntervals = static_cast<uint32_t>(usableSpan / reqSpacing);
    if (numIntervals < 2u)
        numIntervals = 2u;
    if (numIntervals > capCp + 1u)
        numIntervals = capCp + 1u;

    const float stepMeters = std::min(reqSpacing, usableSpan / static_cast<float>(numIntervals));
    const float gateHalfWidth = ClampF(road.widthMeters * 0.95f, 10.0f, 18.0f);

    auto makeGateAtDistance = [&](float distAlong, float halfW, bool finishLine) -> RaceCheckpointGate {
        Vec3f center = {0.0f, 0.0f, 0.0f};
        Vec3f tangent = {0.0f, 0.0f, 1.0f};
        SampleRoadCenterline(terrain, roadIndex, distAlong, &center, &tangent);
        const Vec3f fwd = NormalizeXZOr(tangent, {0.0f, 0.0f, 1.0f});
        const Vec3f right = axes::RightOfForwardXZ(fwd);

        Vec3f posL = Sub3(center, Scale3(right, halfW));
        Vec3f posR = Add3(center, Scale3(right, halfW));
        float yL = center.y;
        float yR = center.y;
        if (SampleMarkerHeight(terrain, posL.x, posL.z, &yL) && IsFiniteF(yL))
            posL.y = yL;
        if (SampleMarkerHeight(terrain, posR.x, posR.z, &yR) && IsFiniteF(yR))
            posR.y = yR;

        RaceCheckpointGate g = BuildTwinPostCheckpointGate(posL, posR);
        g.center.y     = center.y;
        g.isFinishLine = finishLine;
        return g;
    };

    const uint32_t cpCount = numIntervals - 1u;
    course.checkpoints.reserve(cpCount);
    for (uint32_t i = 1u; i <= cpCount; ++i)
    {
        const float d = startDist + stepMeters * static_cast<float>(i);
        course.checkpoints.push_back(makeGateAtDistance(d, gateHalfWidth, false));
    }

    const float endDist = course.isCircuit
        ? (startDist + roadLen)
        : (startDist + stepMeters * static_cast<float>(numIntervals));
    course.finishGate    = makeGateAtDistance(endDist, gateHalfWidth + 2.0f, true);
    course.hasFinishGate = true;

    *outCourse = static_cast<RaceCourse&&>(course);
    return true;
}

bool BuildRaceCourseFromWaypointsXZ(const float (*waypointsXZ)[2],
                                    uint32_t waypointCount,
                                    bool isCircuit,
                                    uint32_t lapCount,
                                    float defaultY,
                                    const char* courseName,
                                    RaceCourse* outCourse,
                                    float (*sampleHeightFn)(float x, float z, void* user),
                                    void* heightUser)
{
    if (!waypointsXZ || !outCourse || waypointCount < 2u)
        return false;

    const float safeDefaultY = IsFiniteF(defaultY) ? defaultY : 0.0f;
    auto evalPos = [&](uint32_t idx) -> Vec3f {
        const float x = IsFiniteF(waypointsXZ[idx][0]) ? waypointsXZ[idx][0] : 0.0f;
        const float z = IsFiniteF(waypointsXZ[idx][1]) ? waypointsXZ[idx][1] : 0.0f;
        float y = safeDefaultY;
        if (sampleHeightFn)
        {
            const float sy = sampleHeightFn(x, z, heightUser);
            if (IsFiniteF(sy))
                y = sy;
        }
        return {x, y, z};
    };

    std::vector<Vec3f> pts;
    pts.reserve(waypointCount);
    for (uint32_t i = 0u; i < waypointCount; ++i)
        pts.push_back(evalPos(i));

    RaceCourse course;
    course.source     = RaceCourseSource::SynthesizedRoad;
    course.name       = (courseName && courseName[0] != '\0') ? courseName : "CUSTOM_RACE";
    course.nameCrc    = DpcNameId(course.name.c_str());
    course.isCircuit  = isCircuit;
    course.lapCount   = isCircuit ? ((lapCount >= 1u) ? lapCount : 1u) : 1u;
    course.rawNbLoop  = course.isCircuit ? course.lapCount : 0u;
    course.raceMode   = course.isCircuit ? 4u : 0u;
    course.raceScenario = course.isCircuit ? 6u : 1u;

    const Vec3f startFwd = NormalizeXZOr(Sub3(pts[1], pts[0]), {0.0f, 0.0f, 1.0f});
    course.startPos     = pts[0];
    course.startYawRad  = atan2f(startFwd.x, startFwd.z);
    course.startRotQuat = {0.0f, sinf(0.5f * course.startYawRad), 0.0f, cosf(0.5f * course.startYawRad)};

    auto makeGate = [&](const Vec3f& center, const Vec3f& tangentHint, bool finishLine) -> RaceCheckpointGate {
        const Vec3f fwd = NormalizeXZOr(tangentHint, {0.0f, 0.0f, 1.0f});
        const Vec3f right = axes::RightOfForwardXZ(fwd);
        const float halfW = finishLine ? 18.0f : 16.0f;
        const Vec3f posL = Sub3(center, Scale3(right, halfW));
        const Vec3f posR = Add3(center, Scale3(right, halfW));
        RaceCheckpointGate g = BuildTwinPostCheckpointGate(posL, posR);
        g.center.y     = center.y;
        g.isFinishLine = finishLine;
        return g;
    };

    course.checkpoints.clear();
    if (isCircuit)
    {
        course.checkpoints.reserve(waypointCount - 1u);
        for (uint32_t i = 1u; i < waypointCount; ++i)
        {
            const Vec3f& nextPt = (i + 1u < waypointCount) ? pts[i + 1u] : pts[0];
            Vec3f tan = Sub3(nextPt, pts[i]);
            if (tan.x * tan.x + tan.z * tan.z < 1e-4f)
                tan = Sub3(pts[i], pts[i - 1u]);
            course.checkpoints.push_back(makeGate(pts[i], tan, false));
        }
        Vec3f finTan = Sub3(pts[0], pts[waypointCount - 1u]);
        if (finTan.x * finTan.x + finTan.z * finTan.z < 1e-4f)
            finTan = startFwd;
        course.finishGate    = makeGate(pts[0], finTan, true);
        course.hasFinishGate = true;
    }
    else
    {
        if (waypointCount > 2u)
        {
            course.checkpoints.reserve(waypointCount - 2u);
            for (uint32_t i = 1u; i + 1u < waypointCount; ++i)
            {
                Vec3f tan = Sub3(pts[i + 1u], pts[i]);
                if (tan.x * tan.x + tan.z * tan.z < 1e-4f)
                    tan = Sub3(pts[i], pts[i - 1u]);
                course.checkpoints.push_back(makeGate(pts[i], tan, false));
            }
        }
        const Vec3f finTan = Sub3(pts[waypointCount - 1u], pts[waypointCount - 2u]);
        course.finishGate    = makeGate(pts[waypointCount - 1u], finTan, true);
        course.hasFinishGate = true;
    }

    *outCourse = static_cast<RaceCourse&&>(course);
    return true;
}

bool ShouldDisplayConditionalRaceNode(const char* userDefineText, const char* activeRaceName)
{
    if (!userDefineText || userDefineText[0] == '\0')
        return true;

    const std::string activeTrimmed = activeRaceName ? TrimAndUnquote(activeRaceName, strlen(activeRaceName)) : std::string();

    bool defaultHide = false;
    bool matchedUnhide = false;
    bool matchedHide   = false;

    std::vector<std::string> tokens;
    const size_t totalLen = strlen(userDefineText);
    size_t ls = 0u;
    while (ls < totalLen)
    {
        size_t le = ls;
        while (le < totalLen && userDefineText[le] != '\n' && userDefineText[le] != ';')
            ++le;
        TokenizeScriptLine(userDefineText + ls, le - ls, &tokens);
        ls = le + 1u;
        if (tokens.empty())
            continue;

        for (size_t ti = 0u; ti < tokens.size(); ++ti)
        {
            if (StrEqIgnoreCase(tokens[ti], "DEFAULTHIDE"))
            {
                defaultHide = true;
            }
            else if (StrEqIgnoreCase(tokens[ti], "UNHIDE_M_RUNNING") && ti + 1u < tokens.size())
            {
                if (!activeTrimmed.empty() && StrEqIgnoreCase(tokens[ti + 1u], activeTrimmed.c_str()))
                    matchedUnhide = true;
                ++ti;
            }
            else if (StrEqIgnoreCase(tokens[ti], "HIDE_M_RUNNING") && ti + 1u < tokens.size())
            {
                if (!activeTrimmed.empty() && StrEqIgnoreCase(tokens[ti + 1u], activeTrimmed.c_str()))
                    matchedHide = true;
                ++ti;
            }
        }
    }

    if (matchedHide)
        return false;
    if (defaultHide)
        return matchedUnhide;
    return true;
}

bool ShouldDisplayConditionalRaceNode(const WorldScene& ws, const WorldNode& node, const char* activeRaceName)
{
    if (node.userDefineLinkId == 0u)
        return true;
    const WorldUserDefine* ud = ws.FindUserDefine(node.userDefineLinkId);
    if (!ud)
        return true;
    return ShouldDisplayConditionalRaceNode(ud->text.c_str(), activeRaceName);
}

// ---------------------------------------------------------------------------------------------------------
// 2. Live Race State Machine (`RaceSession`) & Vita GXM 3D Gate Renderer
// ---------------------------------------------------------------------------------------------------------

const RaceCheckpointGate* GetCourseGateByIndex(const RaceCourse& course, uint32_t gateIndex)
{
    if (gateIndex < course.checkpoints.size())
        return &course.checkpoints[gateIndex];
    if (course.hasFinishGate && gateIndex == static_cast<uint32_t>(course.checkpoints.size()))
        return &course.finishGate;
    return nullptr;
}

namespace
{

void UpdateSessionCompassAndDistance(RaceSession* session, const RaceCourse& course,
                                     const Vec3f& currPos, float vehHeadingRad)
{
    if (!session)
        return;
    const RaceCheckpointGate* gate = (session->phase != RacePhase::Finished)
        ? GetCourseGateByIndex(course, session->nextGateIndex)
        : nullptr;
    if (!gate)
    {
        session->distanceToNextGateMeters = 0.0f;
        session->bearingToNextGateRad     = 0.0f;
        return;
    }

    const Vec3f delta = Sub3(gate->center, currPos);
    const float distSq = LengthSq3(delta);
    session->distanceToNextGateMeters = (IsFiniteF(distSq) && distSq > 0.0f) ? sqrtf(distSq) : 0.0f;

    const float horizSq = delta.x * delta.x + delta.z * delta.z;
    if (IsFiniteF(horizSq) && horizSq > 1e-6f)
    {
        const float targetYaw = atan2f(delta.x, delta.z);
        session->bearingToNextGateRad = WrapAnglePi(targetYaw - vehHeadingRad);
    }
    else
    {
        session->bearingToNextGateRad = 0.0f;
    }
}

} // namespace

bool TestSweptGateCrossing(const RaceCheckpointGate& gate, const Vec3f& p0, const Vec3f& p1, float* outAlpha)
{
    if (!IsFiniteVec3(p0) || !IsFiniteVec3(p1))
        return false;

    const Vec3f way = Scale3(Sub3(p1, p0), 1.1f);
    const Vec3f line = Sub3(gate.rightPost, gate.leftPost);
    const Vec3f toLeft = Sub3(gate.leftPost, p0);
    const float cross = way.x * line.z - way.z * line.x;
    if (fabsf(cross) < 1e-9f)
        return false; // Standing, or along the line
    const float alongWay = (toLeft.x * line.z - toLeft.z * line.x) / cross;
    const float alongLine = (toLeft.x * way.z - toLeft.z * way.x) / cross;
    if (!(alongWay >= 0.0f && alongWay <= 1.0f && alongLine >= 0.0f && alongLine <= 1.0f))
        return false;
    if (outAlpha)
        *outAlpha = std::min(1.0f, alongWay * 1.1f);
    return true;
}

namespace
{

constexpr float kHelicoStartHeight = 3.0f, kHelicoFlightHeight = 28.0f; // 0x009DBF40, 0x009DD3A0

float DistanceXZ(const Vec3f& a, const Vec3f& b)
{
    return hypotf(b.x - a.x, b.z - a.z);
}

// The helicopter's way: every checkpoint, then the finish.
Vec3f HelicoWaypoint(const RaceCourse& course, uint32_t idx)
{
    const RaceCheckpointGate* gate = GetCourseGateByIndex(course, idx);
    return gate ? gate->center : course.startPos;
}

// 0x00620080: at the first forced place, else 100 m ahead of the start.
void PlaceHelicopter(RaceSession* session, const RaceCourse& course)
{
    Vec3f at = {course.startPos.x + sinf(course.startYawRad) * 100.0f, course.startPos.y + kHelicoStartHeight,
                course.startPos.z + cosf(course.startYawRad) * 100.0f};
    if (!course.forcedStartPositionsXZ.empty())
    {
        at.x = course.forcedStartPositionsXZ[0].x;
        at.z = course.forcedStartPositionsXZ[0].y;
    }
    session->helicoPos = at;
    const Vec3f first = HelicoWaypoint(course, 0u);
    session->helicoYawRad = atan2f(first.x - at.x, first.z - at.z);
    // The mission's first time; a course without one gets that of 30 m/s
    session->helicoTimeLeftSec = course.missionTimeSec;
    if (!(course.missionTimeSec > 0.0f) && course.GatesPerLap() > 0u)
        session->helicoTimeLeftSec = std::max(10.0f, DistanceXZ(at, HelicoWaypoint(course, course.GatesPerLap() - 1u)) / 30.0f);
    float length = 0.0f;
    for (uint32_t i = 0u; i < course.GatesPerLap(); ++i)
        length += DistanceXZ(i > 0u ? HelicoWaypoint(course, i - 1u) : at, HelicoWaypoint(course, i));
    session->helicoLookAheadMeters = 2.0f * length / std::max(1.0f, session->helicoTimeLeftSec); // 2 s ahead
}

// 0x00620460, 0x00620670: just fast enough to be at the goal when the mission's time is over, twice as fast while the player
// is less than 150 m behind it, or ahead, except in the last 500 m. The original also halves the speed or takes a fifth of it
// when the player is far behind, but never goes below the first value, so that changes nothing. True: over the finish.
bool StepHelicopter(RaceSession* session, const RaceCourse& course, const Vec3f& player, float dt)
{
    const uint32_t last = course.GatesPerLap() - 1u;
    session->helicoTimeLeftSec -= dt;
    const Vec3f from = session->helicoPos;
    if (session->helicoWaypoint < last && DistanceXZ(from, HelicoWaypoint(course, session->helicoWaypoint)) < 40.0f)
        ++session->helicoWaypoint;
    const Vec3f to = HelicoWaypoint(course, session->helicoWaypoint);
    const float away = DistanceXZ(from, to);
    Vec2f& velocity = session->helicoVelocityXZ;
    if (session->helicoTimeLeftSec > dt && away > 1e-3f) // else on as before
    {
        const Vec3f goal = HelicoWaypoint(course, last);
        const float left = DistanceXZ(from, goal);
        float speed = session->helicoTimeLeftSec > 0.1f ? left / session->helicoTimeLeftSec : 40.0f;
        Vec2f way = {(to.x - from.x) / away, (to.z - from.z) / away};
        if (left > 500.0f)
        {
            if (DistanceXZ(player, goal) - left <= 150.0f)
                speed *= 2.0f;
            const float turn = 1.0f - powf(1.01f, -30.30303f * dt); // 0x0040FB70: it turns slowly
            way = {velocity.x + (way.x * speed - velocity.x) * turn, velocity.y + (way.y * speed - velocity.y) * turn};
        }
        const float length = hypotf(way.x, way.y);
        if (length > 1e-6f)
            velocity = {way.x / length * speed, way.y / length * speed};
    }
    const float moved = hypotf(velocity.x, velocity.y) * dt;
    if (moved > 1e-6f)
        session->helicoYawRad = atan2f(velocity.x, velocity.y);
    session->helicoPos = {from.x + velocity.x * dt, from.y, from.z + velocity.y * dt};
    return session->helicoWaypoint == last &&
           TestSweptGateCrossing(*GetCourseGateByIndex(course, last), from, session->helicoPos, nullptr);
}

// 0x00620370, 0x00620980: it hangs in the air like a boat, up to 1 m to each of two sides of the way to its checkpoint, and its nose
// rocks by 0.2 rad. The turn is about the X axis of the map, whatever the heading: going east or west it rolls instead. A bank for
// curves is worked out there but never used. The original also takes a few pictures to follow each turn; left out.
void SwayHelicopter(RaceSession* session, const Vec3f& way, float dt)
{
    const float far = sqrtf(way.x * way.x + way.y * way.y + way.z * way.z);
    float& phase = session->helicoSwayPhase;
    if (far > 1e-3f)
    {
        const Vec3f d = Scale3(way, 1.0f / far);
        const float a = cosf(phase), b = cosf(0.8f * phase);
        session->helicoSway = {d.x * b - d.z * a, d.y * a + d.z * b, d.x * a - d.y * b};
    }
    phase += 1.5f * dt;
    const Vec2f& v = session->helicoVelocityXZ;
    const float climb = session->helicoClimbMps, speed = sqrtf(v.x * v.x + climb * climb + v.y * v.y);
    session->helicoNoseRad = 0.2f * cosf(phase) - (speed > 1e-3f ? 0.2f * climb / speed : 0.0f);
}

} // namespace

// 0x00620530, 0x00620670: 28 m over the ground here or 2 s ahead, whichever is higher; it leaves the start slowly.
void StepHelicopterHeight(RaceSession* session, const RaceCourse& course, const WorldTerrain& terrain, float dt)
{
    Vec3f& at = session->helicoPos;
    float ground = 0.0f, ahead = 0.0f;
    if (!session->helicoActive || !SampleMarkerHeight(terrain, at.x, at.z, &ground))
        return;
    if (session->phase == RacePhase::Countdown)
    {
        at.y = ground + kHelicoStartHeight;
        return;
    }
    if (session->phase != RacePhase::Racing || !(dt > 0.0f))
        return;
    const Vec3f to = HelicoWaypoint(course, session->helicoWaypoint);
    const float far = std::max(0.01f, DistanceXZ(at, to)), reach = session->helicoLookAheadMeters / far;
    if (SampleMarkerHeight(terrain, at.x + (to.x - at.x) * reach, at.z + (to.z - at.z) * reach, &ahead))
        ground = std::max(ground, ahead);
    const float climb = DistanceXZ(at, course.startPos) < 500.0f ? 2.0f : 10.0f;
    float& speed = session->helicoClimbMps;
    const float goal = ground + kHelicoFlightHeight;
    SwayHelicopter(session, {to.x - at.x, goal - at.y, to.z - at.z}, dt);
    speed = std::min(climb, std::max(-10.0f, goal - (at.y + speed * dt)));
    at.y += speed * dt;
}

Mat4 HelicopterMatrix(const RaceSession& session)
{
    const float cy = cosf(session.helicoYawRad), sy = sinf(session.helicoYawRad);
    const float cn = cosf(session.helicoNoseRad), sn = sinf(session.helicoNoseRad);
    // First the heading, then the turn about the +X axis of the map
    const float axes[3][3] = {{cy, 0.0f, -sy}, {0.0f, 1.0f, 0.0f}, {sy, 0.0f, cy}};
    Mat4 out = {};
    for (int row = 0; row < 3; ++row)
    {
        out.m[row * 4] = axes[row][0];
        out.m[row * 4 + 1] = axes[row][1] * cn - axes[row][2] * sn;
        out.m[row * 4 + 2] = axes[row][1] * sn + axes[row][2] * cn;
    }
    const Vec3f at = Add3(session.helicoPos, session.helicoSway);
    out.m[12] = at.x;
    out.m[13] = at.y;
    out.m[14] = at.z;
    out.m[15] = 1.0f;
    return out;
}

void InitRaceSession(RaceSession* session, const RaceCourse& course, float countdownSec)
{
    if (!session)
        return;
    *session = RaceSession();
    session->ruleMode    = ClassifyCourseRuleMode(course);
    session->failReason  = RaceFailReason::None;
    session->totalLaps   = (course.lapCount >= 1u) ? course.lapCount : 1u;
    session->currentLap  = 1u;
    session->totalGates  = course.GatesPerLap();
    session->nextGateIndex = 0u;

    if (IsFiniteF(countdownSec) && countdownSec > 0.0f)
    {
        session->phase = RacePhase::Countdown;
        session->countdownRemainingSec = countdownSec;
        session->startCounted = true;
    }
    else
    {
        session->phase = RacePhase::Racing;
        session->countdownRemainingSec = 0.0f;
    }

    // Configure rule-mode countdown timers.
    if (session->ruleMode == ChallengeRuleMode::SeekAndDestroy)
    {
        session->hasCountdownTimer = true;
        session->remainingTimeSec = (course.timeLimitSec > 0.0f) ? course.timeLimitSec : 1200.0f;
    }
    else if (session->ruleMode == ChallengeRuleMode::TimeTrial ||
             session->ruleMode == ChallengeRuleMode::CheckpointTimer)
    {
        if (course.timeLimitSec > 0.0f)
        {
            session->hasCountdownTimer = true;
            session->remainingTimeSec = course.timeLimitSec;
        }
    }

    // Configure Chopper Chase helicopter flight state.
    if (session->ruleMode == ChallengeRuleMode::HelicoChase)
    {
        session->helicoActive = true;
        PlaceHelicopter(session, course);
        // The checkpoints are the helicopter's way; for the player they count as passed from the start (0x0062E650)
        if (session->totalGates > 0u)
            session->nextGateIndex = session->checkpointsCleared = session->totalGates - 1u;
    }

    if (session->totalGates == 0u &&
        session->ruleMode != ChallengeRuleMode::SeekAndDestroy)
    {
        session->phase = RacePhase::Finished;
    }

    UpdateSessionCompassAndDistance(session, course, course.startPos, course.startYawRad);
}

bool RaceGpsObjective(const RaceSession& session, const RaceCourse& course, Vec3f* outTargetPos)
{
    if (session.ruleMode == ChallengeRuleMode::HelicoChase || session.phase == RacePhase::Finished ||
        session.phase == RacePhase::Failed)
        return false;
    if (session.ruleMode == ChallengeRuleMode::SeekAndDestroy && session.hasActiveDopplerTarget)
    {
        *outTargetPos = session.nearestDopplerPos;
        return true;
    }
    return GetActiveRaceWaypoint(session, course, outTargetPos);
}

bool GetActiveRaceWaypoint(const RaceSession& session, const RaceCourse& course, Vec3f* outTargetPos)
{
    if (session.phase == RacePhase::Finished || session.phase == RacePhase::Failed)
    {
        if (outTargetPos)
            *outTargetPos = course.hasFinishGate ? course.finishGate.center : course.startPos;
        return false;
    }

    if (session.ruleMode == ChallengeRuleMode::SeekAndDestroy && session.hasActiveDopplerTarget)
    {
        if (outTargetPos)
            *outTargetPos = session.nearestDopplerPos;
        return true;
    }

    const RaceCheckpointGate* gate = GetCourseGateByIndex(course, session.nextGateIndex);
    if (!gate)
    {
        if (outTargetPos)
            *outTargetPos = course.startPos;
        return false;
    }

    if (outTargetPos)
        *outTargetPos = gate->center;
    return true;
}

uint32_t StepRaceSession(RaceSession* session, const RaceCourse& course,
                         const Vec3f& prevPos, const Vec3f& currPos,
                         float vehHeadingRad, float dt)
{
    if (!session)
        return 0u;

    if (session->totalGates == 0u)
        session->totalGates = course.GatesPerLap();
    if (session->totalLaps == 0u)
        session->totalLaps = (course.lapCount >= 1u) ? course.lapCount : 1u;
    if (session->currentLap == 0u)
        session->currentLap = 1u;

    if (session->phase == RacePhase::Finished || session->phase == RacePhase::Failed)
    {
        session->distanceToNextGateMeters = 0.0f;
        session->bearingToNextGateRad     = 0.0f;
        return 0u;
    }

    if (session->totalGates == 0u && session->ruleMode != ChallengeRuleMode::SeekAndDestroy)
    {
        session->phase = RacePhase::Finished;
        session->distanceToNextGateMeters = 0.0f;
        session->bearingToNextGateRad     = 0.0f;
        return 0u;
    }

    float safeDt = (IsFiniteF(dt) && dt > 0.0f) ? dt : 0.0f;
    session->timeBonusFlashSec      = std::max(0.0f, session->timeBonusFlashSec - safeDt);
    session->knockOutFlashSec       = std::max(0.0f, session->knockOutFlashSec - safeDt);
    session->dopplerCaptureFlashSec = std::max(0.0f, session->dopplerCaptureFlashSec - safeDt);

    Vec3f segStart = prevPos;

    if (session->phase == RacePhase::Countdown)
    {
        if (session->countdownRemainingSec > safeDt)
        {
            session->countdownRemainingSec -= safeDt;
            UpdateSessionCompassAndDistance(session, course, currPos, vehHeadingRad);
            return 0u;
        }
        const float usedCountdown = std::max(0.0f, session->countdownRemainingSec);
        const float frac = (safeDt > 1e-8f) ? ClampF(usedCountdown / safeDt, 0.0f, 1.0f) : 0.0f;
        segStart = {
            prevPos.x + (currPos.x - prevPos.x) * frac,
            prevPos.y + (currPos.y - prevPos.y) * frac,
            prevPos.z + (currPos.z - prevPos.z) * frac,
        };
        safeDt -= usedCountdown;
        session->countdownRemainingSec = 0.0f;
        session->phase = RacePhase::Racing;
    }

    const float stepStartSec = session->elapsedRaceSec;
    const float stepEndSec   = stepStartSec + safeDt;
    float segTimeStart       = stepStartSec;
    float segDuration        = safeDt;
    uint32_t clearedThisStep = 0u;

    if (session->hasCountdownTimer)
        session->remainingTimeSec -= safeDt;

    // Seek & Destroy completion is driven by Doppler target capture in StepChallengeAiRules
    // (unless dopplerTargetTotal == 0u, in which case gate completion acts as fallback).
    const bool suppressGateFinish =
        (session->ruleMode == ChallengeRuleMode::SeekAndDestroy && session->dopplerTargetTotal > 0u);

    if (!suppressGateFinish)
    {
        for (uint32_t iter = 0u; iter < 4u && session->phase == RacePhase::Racing; ++iter)
        {
            const RaceCheckpointGate* gate = GetCourseGateByIndex(course, session->nextGateIndex);
            if (!gate)
            {
                session->phase = RacePhase::Finished;
                break;
            }

            float alpha = 0.0f;
            if (!TestSweptGateCrossing(*gate, segStart, currPos, &alpha))
                break;

            const float crossTimeSec = segTimeStart + alpha * segDuration;
            ++clearedThisStep;
            ++session->checkpointsCleared;
            session->lastSplitSec = crossTimeSec;

            // Checkpoint Attack: award per-checkpoint or uniform scalar time bonus on intermediate gates.
            if (session->ruleMode == ChallengeRuleMode::CheckpointTimer &&
                session->nextGateIndex < static_cast<uint32_t>(course.checkpoints.size()))
            {
                const float bonus = GetCourseCheckpointBonusSec(course, session->nextGateIndex);
                if (bonus > 0.0f)
                {
                    session->remainingTimeSec += bonus;
                    session->lastTimeBonusAddedSec = bonus;
                    session->timeBonusFlashSec = 1.6f;
                }
            }

            if (session->nextGateIndex + 1u < session->totalGates)
            {
                ++session->nextGateIndex;
            }
            else
            {
                const float lapTime = crossTimeSec - session->currentLapStartSec;
                if (lapTime >= 0.0f && (session->bestLapSec <= 0.0f || lapTime < session->bestLapSec))
                    session->bestLapSec = lapTime;

                if (session->currentLap < session->totalLaps)
                {
                    ++session->currentLap;
                    session->currentLapStartSec = crossTimeSec;
                    session->nextGateIndex      = 0u;
                }
                else
                {
                    session->nextGateIndex = session->totalGates;
                    session->finishTimeSec = crossTimeSec;
                    session->elapsedRaceSec = crossTimeSec;
                    session->phase = RacePhase::Finished;
                    session->distanceToNextGateMeters = 0.0f;
                    session->bearingToNextGateRad     = 0.0f;
                    break;
                }
            }

            // Advance segment start past the cleared gate to test stacked gates in one high-speed frame cleanly.
            segStart = {
                segStart.x + (currPos.x - segStart.x) * alpha,
                segStart.y + (currPos.y - segStart.y) * alpha,
                segStart.z + (currPos.z - segStart.z) * alpha,
            };
            segTimeStart = crossTimeSec;
            segDuration  = std::max(0.0f, stepEndSec - crossTimeSec);
        }
    }

    // Advance Chopper Chase helicopter flight after checking player finish line crossing.
    if (session->helicoActive && session->phase == RacePhase::Racing)
    {
        // Lost when the helicopter is there first (0x0062CFF0); how far away it is does not matter
        if (StepHelicopter(session, course, currPos, safeDt))
        {
            session->elapsedRaceSec = stepEndSec;
            session->phase = RacePhase::Failed;
            session->failReason = RaceFailReason::HelicoBeatPlayer;
        }
    }

    // Check countdown expiry AFTER buzzer-beater gate crossing & bonuses.
    if (session->hasCountdownTimer && session->phase == RacePhase::Racing && session->remainingTimeSec <= 0.0f)
    {
        session->remainingTimeSec = 0.0f;
        session->elapsedRaceSec = stepEndSec;
        session->phase = RacePhase::Failed;
        session->failReason = RaceFailReason::TimeExpired;
    }

    if (session->phase == RacePhase::Racing)
    {
        session->elapsedRaceSec = stepEndSec;
        UpdateSessionCompassAndDistance(session, course, currPos, vehHeadingRad);
    }

    return clearedThisStep;
}

// ---------------------------------------------------------------------------------------------------------
// 3. `Rtc_Z` (`0x2A11CEE8`) Cutscene Binary Parser & `RtcPlayer_Z` Camera Evaluator
// ---------------------------------------------------------------------------------------------------------

namespace
{

bool ParseMessageTrackList(SliceReader* r, RtcMessageTrackList* out)
{
    uint32_t tkCount = 0u;
    if (!r->u32(&tkCount) || tkCount > kMaxRtcArrayCount)
        return false;
    out->resize(tkCount);
    for (uint32_t i = 0u; i < tkCount; ++i)
    {
        RtcMessageTimeKey& tk = (*out)[i];
        uint32_t msgCount = 0u;
        if (!r->f32(&tk.timeSec) || !r->u32(&msgCount) || msgCount > kMaxRtcArrayCount)
            return false;
        if (static_cast<size_t>(msgCount) > (r->size - r->pos) / 20u)
            return false;
        tk.messages.resize(msgCount);
        for (uint32_t m = 0u; m < msgCount; ++m)
        {
            RtcMsg20& msg = tk.messages[m];
            r->u32(&msg.msgId);
            r->u32(&msg.param0);
            r->u32(&msg.param1);
            r->u32(&msg.param2);
            r->u32(&msg.targetCrc);
        }
    }
    return true;
}

bool ParseFlaggedVec3Comp40(SliceReader* r, RtcFlaggedTrack<RtcKeyVec3Comp40>* out)
{
    uint32_t count = 0u;
    if (!r->u16(&out->interpFlags) || !r->u32(&count) || count > kMaxRtcArrayCount)
        return false;
    if (static_cast<size_t>(count) > (r->size - r->pos) / 40u)
        return false;
    out->keys.resize(count);
    for (uint32_t i = 0u; i < count; ++i)
    {
        RtcKeyVec3Comp40& k = out->keys[i];
        r->u16(&k.ticks60Hz);
        r->u16(&k.keyFlags);
        r->vec3(&k.val);
        r->vec3(&k.tanIn);
        r->vec3(&k.tanOut);
    }
    return true;
}

bool ParseFlaggedFloatComp12(SliceReader* r, RtcFlaggedTrack<RtcKeyFloatComp12>* out)
{
    uint32_t count = 0u;
    if (!r->u16(&out->interpFlags) || !r->u32(&count) || count > kMaxRtcArrayCount)
        return false;
    if (static_cast<size_t>(count) > (r->size - r->pos) / 12u)
        return false;
    out->keys.resize(count);
    for (uint32_t i = 0u; i < count; ++i)
    {
        RtcKeyFloatComp12& k = out->keys[i];
        r->f32(&k.timeSec);
        r->i16(&k.valQ12);
        r->i16(&k.tanInQ12);
        r->i16(&k.tanOutQ12);
        r->u16(&k.padFFFF);
    }
    return true;
}

bool ParseFlaggedFloat16(SliceReader* r, RtcFlaggedTrack<RtcKeyFloat16>* out)
{
    uint32_t count = 0u;
    if (!r->u16(&out->interpFlags) || !r->u32(&count) || count > kMaxRtcArrayCount)
        return false;
    if (static_cast<size_t>(count) > (r->size - r->pos) / 16u)
        return false;
    out->keys.resize(count);
    for (uint32_t i = 0u; i < count; ++i)
    {
        RtcKeyFloat16& k = out->keys[i];
        r->f32(&k.timeSec);
        r->f32(&k.val);
        r->f32(&k.tanIn);
        r->f32(&k.tanOut);
    }
    return true;
}

bool ParseFlaggedColor24(SliceReader* r, RtcFlaggedTrack<RtcKeyColor24>* out)
{
    uint32_t count = 0u;
    if (!r->u16(&out->interpFlags) || !r->u32(&count) || count > kMaxRtcArrayCount)
        return false;
    if (static_cast<size_t>(count) > (r->size - r->pos) / 24u)
        return false;
    out->keys.resize(count);
    for (uint32_t i = 0u; i < count; ++i)
    {
        RtcKeyColor24& k = out->keys[i];
        r->u16(&k.ticks60Hz);
        r->u16(&k.keyFlags);
        for (int c = 0; c < 5; ++c)
            r->f32(&k.data[c]);
    }
    return true;
}

} // namespace

bool ParseRtcHeaderPayload(const uint8_t* hdr, size_t hdrSize, bool legacy07, uint32_t* outNameCrc)
{
    if (!hdr || !outNameCrc)
        return false;
    SliceReader r{hdr, hdrSize, 0u};
    if (!r.u32(outNameCrc))
        return false;
    if (legacy07 && r.pos < r.size)
    {
        uint32_t extra = 0u;
        if (!r.u32(&extra) || static_cast<size_t>(extra) > (r.size - r.pos) / 4u)
            return false;
        r.pos += static_cast<size_t>(extra) * 4u;
    }
    return true;
}

bool ParseRtcPayload(const uint8_t* data, size_t size, RtcSequence* out)
{
    if (!data || !out)
        return false;

    const uint32_t savedLinkId  = out->linkId;
    const uint32_t savedNameCrc = out->nameCrc;
    *out = RtcSequence();
    out->linkId  = savedLinkId;
    out->nameCrc = savedNameCrc;

    SliceReader r{data, size, 0u};

    // 1. Sequence duration (seconds).
    if (!r.f32(&out->durationSec) || !IsFiniteF(out->durationSec) || out->durationSec < 0.0f)
        return false;

    // 2. Agent tracks (targetNodeNameCrc, flags, unflagged KeyRot12[], scaleTrack, translationTrack, agentMsgs).
    uint32_t agentCount = 0u;
    if (!r.u32(&agentCount) || agentCount > 16384u)
        return false;
    out->agentTracks.resize(agentCount);
    for (uint32_t i = 0u; i < agentCount; ++i)
    {
        RtcAgentTrack& at = out->agentTracks[i];
        uint32_t rotKeyCount = 0u;
        if (!r.u32(&at.targetNodeNameCrc) || !r.u16(&at.flags) || !r.u32(&rotKeyCount) || rotKeyCount > kMaxRtcArrayCount)
            return false;
        if (static_cast<size_t>(rotKeyCount) > (r.size - r.pos) / 12u)
            return false;
        at.rotKeys.resize(rotKeyCount);
        for (uint32_t k = 0u; k < rotKeyCount; ++k)
        {
            RtcKeyRot12& rk = at.rotKeys[k];
            r.f32(&rk.timeSec);
            r.i16(&rk.qx);
            r.i16(&rk.qy);
            r.i16(&rk.qz);
            r.i16(&rk.qw);
        }
        if (!ParseFlaggedVec3Comp40(&r, &at.scaleTrack) ||
            !ParseFlaggedVec3Comp40(&r, &at.translationTrack) ||
            !ParseMessageTrackList(&r, &at.agentMsgs))
        {
            return false;
        }
    }

    // 3. Camera tracks (cameraNodeNameCrc, flags, rollTrack, fovTrack, farTrack, nearTrack).
    uint32_t camCount = 0u;
    if (!r.u32(&camCount) || camCount > 4096u)
        return false;
    out->cameraTracks.resize(camCount);
    for (uint32_t i = 0u; i < camCount; ++i)
    {
        RtcCameraTrack& ct = out->cameraTracks[i];
        if (!r.u32(&ct.cameraNodeNameCrc) || !r.u16(&ct.flags) ||
            !ParseFlaggedFloatComp12(&r, &ct.rollTrack) ||
            !ParseFlaggedFloatComp12(&r, &ct.fovTrack) ||
            !ParseFlaggedFloat16(&r, &ct.farTrack) ||
            !ParseFlaggedFloatComp12(&r, &ct.nearTrack))
        {
            return false;
        }
    }

    // 4. Extra CRC list.
    if (!r.u32Array(&out->extraCrcs))
        return false;

    // 5. Omni light tracks.
    uint32_t omniCount = 0u;
    if (!r.u32(&omniCount) || omniCount > 4096u)
        return false;
    out->omniTracks.resize(omniCount);
    for (uint32_t i = 0u; i < omniCount; ++i)
    {
        RtcOmniTrack& ot = out->omniTracks[i];
        if (!r.u32(&ot.omniNodeNameCrc) || !r.u16(&ot.flags) ||
            !ParseFlaggedColor24(&r, &ot.colorTrack) ||
            !ParseFlaggedFloatComp12(&r, &ot.attnStartTrack) ||
            !ParseFlaggedFloatComp12(&r, &ot.attnEndTrack))
        {
            return false;
        }
    }

    // 6. Node bindings (25 bytes each packed on disk).
    uint32_t nbCount = 0u;
    if (!r.u32(&nbCount) || static_cast<size_t>(nbCount) > (r.size - r.pos) / 25u)
        return false;
    out->nodeBindings.resize(nbCount);
    for (uint32_t i = 0u; i < nbCount; ++i)
    {
        RtcNodeBinding& nb = out->nodeBindings[i];
        r.u32(&nb.parentCrc);
        r.u32(&nb.selfCrc);
        r.u32(&nb.userWord);
        r.i32(&nb.parentIdx);
        r.u8(&nb.bindFlag);
        r.u32(&nb.nodeLinkId0);
        r.u32(&nb.nodeLinkId1);
    }

    // 7. Animation bindings (24 bytes = 6 * uint32_t each).
    uint32_t abCount = 0u;
    if (!r.u32(&abCount) || static_cast<size_t>(abCount) > (r.size - r.pos) / 24u)
        return false;
    out->animBindings.resize(abCount);
    for (uint32_t i = 0u; i < abCount; ++i)
    {
        for (int w = 0; w < 6; ++w)
            r.u32(&out->animBindings[i].words[w]);
    }

    // 8 & 9. Resource link tables 1 & 2.
    if (!r.u32Array(&out->resLinks1) || !r.u32Array(&out->resLinks2))
        return false;

    // 10. Global message track list (msgId == 0x30 camera cut triggers).
    if (!ParseMessageTrackList(&r, &out->globalMsgs))
        return false;

    // Strict 0-byte drift requirement across all retail & synthetic Rtc_Z payloads.
    return r.pos == r.size;
}

namespace
{

bool ProcessRtcDpcRecord(RtcScene* out, const uint8_t* recPtr, size_t availBytes,
                         size_t* outRecordBytes, std::vector<uint8_t>* unpackScratch)
{
    if (!out || !recPtr || !outRecordBytes || availBytes < kDpcRecordHeaderBytes)
    {
        if (out) ++out->worldScene.framingErrors;
        return false;
    }

    const uint32_t dataSize   = ReadLe32(recPtr + 0x00u);
    const uint32_t headerSize = ReadLe32(recPtr + 0x04u);
    const uint32_t unpSize    = ReadLe32(recPtr + 0x08u);
    const uint32_t cmpSize    = ReadLe32(recPtr + 0x0Cu);
    const uint32_t classCrc   = ReadLe32(recPtr + 0x10u);
    const uint32_t linkId     = ReadLe32(recPtr + 0x14u);

    if (headerSize > dataSize || static_cast<size_t>(dataSize) > (availBytes - kDpcRecordHeaderBytes))
    {
        ++out->worldScene.framingErrors;
        return false;
    }
    const uint32_t rawBodyBytes = dataSize - headerSize;
    if ((cmpSize != 0u && cmpSize != rawBodyBytes) || (cmpSize == 0u && unpSize != rawBodyBytes))
    {
        ++out->worldScene.framingErrors;
        return false;
    }

    *outRecordBytes = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);

    const bool needed =
        (classCrc == kClassCrcRtcZ) ||
        (classCrc == kClassCrcNodeZ) ||
        (classCrc == kClassCrcCameraZ) ||
        (classCrc == kClassCrcOmniZ) ||
        (classCrc == kClassCrcUserDefineZ) ||
        (classCrc == kClassCrcLodZ);
    if (!needed)
        return true;

    const uint8_t* hdrPtr  = recPtr + kDpcRecordHeaderBytes;
    const uint8_t* rawBody = hdrPtr + headerSize;
    const uint8_t* bodyPtr = nullptr;
    if (!DecodeRecordBody(rawBody, unpSize, cmpSize, unpackScratch, &bodyPtr))
    {
        ++out->worldScene.decompressionErrors;
        return false;
    }

    if (classCrc == kClassCrcRtcZ)
    {
        RtcSequence seq;
        seq.linkId = linkId;
        if (!ParseRtcHeaderPayload(hdrPtr, headerSize, out->worldScene.isLegacy07, &seq.nameCrc) ||
            !ParseRtcPayload(bodyPtr, unpSize, &seq))
        {
            ++out->rtcParseErrors;
            return false;
        }
        out->sequences.push_back(static_cast<RtcSequence&&>(seq));
        return true;
    }

    if (classCrc == kClassCrcCameraZ)
    {
        WorldCamera cam;
        cam.linkId = linkId;
        if (!ParseObjectHeaderPayload(hdrPtr, headerSize, &cam.header, nullptr, out->worldScene.isLegacy07))
        {
            ++out->worldScene.payloadParseErrors;
            return false;
        }
        if (headerSize >= 0x56u)
        {
            const float cNear = ReadLeF32(hdrPtr + 0x4Cu);
            const float cFar  = ReadLeF32(hdrPtr + 0x50u);
            if (IsFiniteF(cNear) && cNear > 0.01f && cNear < 100.0f)
                cam.nearZ = cNear;
            if (IsFiniteF(cFar) && cFar > cam.nearZ && cFar <= 100000.0f)
                cam.farZ = cFar;
        }
        if (!ParseCameraPayload(bodyPtr, unpSize, &cam))
        {
            ++out->worldScene.payloadParseErrors;
            return false;
        }
        out->worldScene.cameras.push_back(cam);
        return true;
    }

    if (classCrc == kClassCrcOmniZ)
    {
        WorldOmni om;
        om.linkId = linkId;
        if (ParseObjectHeaderPayload(hdrPtr, headerSize, &om.header, nullptr, out->worldScene.isLegacy07) &&
            ParseOmniPayload(bodyPtr, unpSize, &om))
        {
            out->worldScene.omnis.push_back(om);
        }
        return true;
    }

    IngestCourseSceneRecord(&out->worldScene, nullptr, classCrc, linkId, hdrPtr, headerSize, bodyPtr, unpSize);
    return true;
}

} // namespace

bool LoadRtcSceneFromMemory(const uint8_t* data, size_t size, RtcScene* out)
{
    if (!data || !out || size < kDpcHeaderBytes)
        return false;
    *out = RtcScene();

    memcpy(out->worldScene.versionString, data, 255u);
    out->worldScene.versionString[255] = '\0';
    out->worldScene.isLegacy07 = VersionHeaderIsLegacy07(out->worldScene.versionString);

    const uint32_t blockCount = ReadLe32(data + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
        return false;
    out->worldScene.blockCount = blockCount;

    std::vector<uint8_t> unpackScratch;
    size_t blockOff = kDpcHeaderBytes;
    for (uint32_t bi = 0u; bi < blockCount; ++bi)
    {
        const size_t descOff    = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(data + descOff + 0x00u);
        const uint32_t blkBytes = ReadLe32(data + descOff + 0x04u);
        if (blockOff > size || static_cast<size_t>(blkBytes) > (size - blockOff))
            return false;

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessRtcDpcRecord(out, data + blockOff + pos, static_cast<size_t>(blkBytes) - pos,
                                     &step, &unpackScratch))
            {
                return false;
            }
            pos += step;
            ++out->worldScene.totalObjects;
        }
        if (pos > static_cast<size_t>(blkBytes))
            return false;
        blockOff += (static_cast<size_t>(blkBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    const uint32_t streamIndexSectors = ReadLe32(data + 0x720u);
    const uint32_t streamStartSector  = ReadLe32(data + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff <= size && (size - streamOff) >= kDpcRecordHeaderBytes)
        {
            size_t step = 0u;
            if (!ProcessRtcDpcRecord(out, data + streamOff, size - streamOff, &step, &unpackScratch))
                return false;
            ++out->worldScene.streamedObjects;
            const size_t alignedStep = (step + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u || alignedStep > (size - streamOff))
                break;
            streamOff += alignedStep;
        }
    }

    EvaluateWorldHierarchy(&out->worldScene);
    return out->rtcParseErrors == 0u &&
           out->worldScene.framingErrors == 0u &&
           out->worldScene.decompressionErrors == 0u;
}

bool LoadRtcSceneFromFile(const char* dpcPath, RtcScene* out)
{
    if (!dpcPath || !out)
        return false;

    BinaryFileReader file;
    size_t fileSize = 0u;
    if (!file.open(dpcPath, &fileSize) || fileSize < kDpcHeaderBytes)
        return false;

    uint8_t hdr[kDpcHeaderBytes];
    if (!file.readAt(0u, hdr, kDpcHeaderBytes))
        return false;

    *out = RtcScene();
    memcpy(out->worldScene.versionString, hdr, 255u);
    out->worldScene.versionString[255] = '\0';
    out->worldScene.isLegacy07 = VersionHeaderIsLegacy07(out->worldScene.versionString);

    const uint32_t blockCount = ReadLe32(hdr + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
        return false;
    out->worldScene.blockCount = blockCount;

    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackScratch;
    size_t blockOff = kDpcHeaderBytes;

    for (uint32_t bi = 0u; bi < blockCount; ++bi)
    {
        const size_t descOff    = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(hdr + descOff + 0x00u);
        const uint32_t blkBytes = ReadLe32(hdr + descOff + 0x04u);
        if (blockOff > fileSize || static_cast<size_t>(blkBytes) > (fileSize - blockOff))
            return false;

        blockBuf.resize(blkBytes);
        if (blkBytes > 0u && !file.readAt(blockOff, blockBuf.data(), blkBytes))
            return false;

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessRtcDpcRecord(out, blockBuf.data() + pos, static_cast<size_t>(blkBytes) - pos,
                                     &step, &unpackScratch))
            {
                return false;
            }
            pos += step;
            ++out->worldScene.totalObjects;
        }
        if (pos > static_cast<size_t>(blkBytes))
            return false;
        blockOff += (static_cast<size_t>(blkBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    const uint32_t streamIndexSectors = ReadLe32(hdr + 0x720u);
    const uint32_t streamStartSector  = ReadLe32(hdr + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff <= fileSize && (fileSize - streamOff) >= kDpcRecordHeaderBytes)
        {
            uint8_t recHdr[kDpcRecordHeaderBytes];
            if (!file.readAt(streamOff, recHdr, kDpcRecordHeaderBytes))
                return false;
            const uint32_t dataSize   = ReadLe32(recHdr + 0x00u);
            const uint32_t headerSize = ReadLe32(recHdr + 0x04u);
            const uint32_t classCrc   = ReadLe32(recHdr + 0x10u);
            if (headerSize > dataSize || static_cast<size_t>(dataSize) > (fileSize - streamOff - kDpcRecordHeaderBytes))
                return false;

            const size_t totalRec = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
            if (classCrc == kClassCrcRtcZ || classCrc == kClassCrcNodeZ ||
                classCrc == kClassCrcCameraZ || classCrc == kClassCrcOmniZ ||
                classCrc == kClassCrcUserDefineZ)
            {
                blockBuf.resize(totalRec);
                memcpy(blockBuf.data(), recHdr, kDpcRecordHeaderBytes);
                if (dataSize > 0u && !file.readAt(streamOff + kDpcRecordHeaderBytes,
                                                  blockBuf.data() + kDpcRecordHeaderBytes, dataSize))
                {
                    return false;
                }
                size_t step = 0u;
                if (!ProcessRtcDpcRecord(out, blockBuf.data(), totalRec, &step, &unpackScratch))
                    return false;
            }
            ++out->worldScene.streamedObjects;
            const size_t alignedStep = (totalRec + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u || alignedStep > (fileSize - streamOff))
                break;
            streamOff += alignedStep;
        }
    }

    std::vector<uint8_t>().swap(blockBuf);
    std::vector<uint8_t>().swap(unpackScratch);
    file.close();

    EvaluateWorldHierarchy(&out->worldScene);
    return out->rtcParseErrors == 0u &&
           out->worldScene.framingErrors == 0u &&
           out->worldScene.decompressionErrors == 0u;
}

namespace
{

// Evaluates normalized [0, 1] cubic Hermite or linear scalar interpolation matching Zouna Keyframer_Z.
float HermiteOrLinear1D(float p0, float m0, float p1, float m1, float u, uint16_t interpFlags)
{
    const float t = ClampF(u, 0.0f, 1.0f);
    if ((interpFlags & 0x20u) != 0u)
        return p0;
    if ((interpFlags & 0x01u) != 0u && (interpFlags & 0x10u) == 0u)
    {
        const float t2  = t * t;
        const float t3  = t2 * t;
        const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
        const float h10 = t3 - 2.0f * t2 + t;
        const float h01 = -2.0f * t3 + 3.0f * t2;
        const float h11 = t3 - t2;
        return h00 * p0 + h10 * m0 + h01 * p1 + h11 * m1;
    }
    return p0 + (p1 - p0) * t;
}

Vec3f SampleRtcVec3Track(const RtcFlaggedTrack<RtcKeyVec3Comp40>& track, float timeSec, const Vec3f& fallback)
{
    if (track.keys.empty())
        return fallback;
    if (track.keys.size() == 1u || timeSec <= track.keys.front().TimeSec())
        return track.keys.front().val;
    if (timeSec >= track.keys.back().TimeSec())
        return track.keys.back().val;

    size_t hi = 1u;
    while (hi + 1u < track.keys.size() && track.keys[hi].TimeSec() < timeSec)
        ++hi;
    const RtcKeyVec3Comp40& k0 = track.keys[hi - 1u];
    const RtcKeyVec3Comp40& k1 = track.keys[hi];
    const float t0 = k0.TimeSec();
    const float t1 = k1.TimeSec();
    const float span = t1 - t0;
    const float u = (span > 1e-6f) ? ((timeSec - t0) / span) : 0.0f;

    return {
        HermiteOrLinear1D(k0.val.x, k0.tanOut.x, k1.val.x, k1.tanIn.x, u, track.interpFlags),
        HermiteOrLinear1D(k0.val.y, k0.tanOut.y, k1.val.y, k1.tanIn.y, u, track.interpFlags),
        HermiteOrLinear1D(k0.val.z, k0.tanOut.z, k1.val.z, k1.tanIn.z, u, track.interpFlags),
    };
}

Vec4f SampleRtcRotTrack(const std::vector<RtcKeyRot12>& keys, float timeSec, const Vec4f& fallback)
{
    if (keys.empty())
        return fallback;
    if (keys.size() == 1u || timeSec <= keys.front().timeSec)
        return NormalizeQuat(keys.front().ToQuat());
    if (timeSec >= keys.back().timeSec)
        return NormalizeQuat(keys.back().ToQuat());

    size_t hi = 1u;
    while (hi + 1u < keys.size() && keys[hi].timeSec < timeSec)
        ++hi;
    const Vec4f q0 = NormalizeQuat(keys[hi - 1u].ToQuat());
    Vec4f q1       = NormalizeQuat(keys[hi].ToQuat());
    const float t0 = keys[hi - 1u].timeSec;
    const float t1 = keys[hi].timeSec;
    const float span = t1 - t0;
    const float u = (span > 1e-6f) ? ClampF((timeSec - t0) / span, 0.0f, 1.0f) : 0.0f;

    float dot = q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w;
    if (dot < 0.0f)
    {
        q1  = {-q1.x, -q1.y, -q1.z, -q1.w};
        dot = -dot;
    }

    if (dot > 0.9995f)
    {
        return NormalizeQuat({
            q0.x + (q1.x - q0.x) * u,
            q0.y + (q1.y - q0.y) * u,
            q0.z + (q1.z - q0.z) * u,
            q0.w + (q1.w - q0.w) * u,
        });
    }

    const float theta    = acosf(ClampF(dot, -1.0f, 1.0f));
    const float sinTheta = sinf(theta);
    if (sinTheta < 1e-6f)
        return q0;
    const float w0 = sinf((1.0f - u) * theta) / sinTheta;
    const float w1 = sinf(u * theta) / sinTheta;
    return NormalizeQuat({
        q0.x * w0 + q1.x * w1,
        q0.y * w0 + q1.y * w1,
        q0.z * w0 + q1.z * w1,
        q0.w * w0 + q1.w * w1,
    });
}

float SampleRtcFloatComp12Track(const RtcFlaggedTrack<RtcKeyFloatComp12>& track, float timeSec, float fallback)
{
    if (track.keys.empty())
        return fallback;
    if (track.keys.size() == 1u || timeSec <= track.keys.front().timeSec)
        return track.keys.front().Val();
    if (timeSec >= track.keys.back().timeSec)
        return track.keys.back().Val();

    size_t hi = 1u;
    while (hi + 1u < track.keys.size() && track.keys[hi].timeSec < timeSec)
        ++hi;
    const RtcKeyFloatComp12& k0 = track.keys[hi - 1u];
    const RtcKeyFloatComp12& k1 = track.keys[hi];
    const float span = k1.timeSec - k0.timeSec;
    const float u = (span > 1e-6f) ? ((timeSec - k0.timeSec) / span) : 0.0f;
    return HermiteOrLinear1D(k0.Val(), k0.TanOut(), k1.Val(), k1.TanIn(), u, track.interpFlags);
}

float SampleRtcFloat16Track(const RtcFlaggedTrack<RtcKeyFloat16>& track, float timeSec, float fallback)
{
    if (track.keys.empty())
        return fallback;
    if (track.keys.size() == 1u || timeSec <= track.keys.front().timeSec)
        return track.keys.front().val;
    if (timeSec >= track.keys.back().timeSec)
        return track.keys.back().val;

    size_t hi = 1u;
    while (hi + 1u < track.keys.size() && track.keys[hi].timeSec < timeSec)
        ++hi;
    const RtcKeyFloat16& k0 = track.keys[hi - 1u];
    const RtcKeyFloat16& k1 = track.keys[hi];
    const float span = k1.timeSec - k0.timeSec;
    const float u = (span > 1e-6f) ? ((timeSec - k0.timeSec) / span) : 0.0f;
    return HermiteOrLinear1D(k0.val, k0.tanOut, k1.val, k1.tanIn, u, track.interpFlags);
}

Mat4 IdentityMat4Local()
{
    Mat4 m = {};
    m.m[0]  = 1.0f;
    m.m[5]  = 1.0f;
    m.m[10] = 1.0f;
    m.m[15] = 1.0f;
    return m;
}

} // namespace

bool EvaluateRtcNodeWorld(const RtcScene& scene, uint32_t rtcIndex, uint32_t nodeNameCrc, float timeSec, Mat4* out)
{
    if (!out || rtcIndex >= scene.sequences.size() || !IsFiniteF(timeSec))
        return false;
    const RtcSequence& rtc = scene.sequences[rtcIndex];
    int32_t at = -1;
    for (size_t i = 0u; i < rtc.nodeBindings.size() && at < 0; ++i)
        if (rtc.nodeBindings[i].selfCrc == nodeNameCrc)
            at = static_cast<int32_t>(i);
    if (at < 0)
        return false;
    Mat4 world = IdentityMat4Local();
    for (size_t depth = 0u; at >= 0 && static_cast<size_t>(at) < rtc.nodeBindings.size() && depth < 16u; ++depth)
    {
        const RtcNodeBinding& nb = rtc.nodeBindings[static_cast<size_t>(at)];
        const WorldNode* wn = nb.nodeLinkId0 != 0u ? scene.worldScene.FindNode(nb.nodeLinkId0) : nullptr;
        Vec3f pos = wn ? wn->localTranslation : Vec3f{0.0f, 0.0f, 0.0f};
        Vec4f rot = wn ? wn->localRotation : Vec4f{0.0f, 0.0f, 0.0f, 1.0f};
        Vec3f scl = wn ? wn->localScale3 : Vec3f{1.0f, 1.0f, 1.0f};
        for (const RtcAgentTrack& agent : rtc.agentTracks)
        {
            if (agent.targetNodeNameCrc != nb.selfCrc)
                continue;
            pos = SampleRtcVec3Track(agent.translationTrack, timeSec, pos);
            rot = SampleRtcRotTrack(agent.rotKeys, timeSec, rot);
            scl = SampleRtcVec3Track(agent.scaleTrack, timeSec, scl);
            break;
        }
        world = MulMat4RowMajor(world, BuildNodeLocalMatrix(pos, rot, scl));
        at = nb.parentIdx;
    }
    *out = world;
    return true;
}

bool EvaluateRtcCamera(const RtcScene& scene, uint32_t rtcIndex, float timeSec, RtcCameraPose* out)
{
    if (!out || rtcIndex >= scene.sequences.size())
        return false;

    *out = RtcCameraPose();
    const RtcSequence& rtc = scene.sequences[rtcIndex];
    const float maxDur = (IsFiniteF(rtc.durationSec) && rtc.durationSec > 0.0f) ? rtc.durationSec : 0.0f;
    const float evalTime = IsFiniteF(timeSec) ? ClampF(timeSec, 0.0f, maxDur) : 0.0f;
    out->timeSec = evalTime;

    // 1. Resolve active camera node Name_Z CRC from `globalMsgs` (`msgId == 0x30` camera cuts <= evalTime).
    uint32_t activeCamCrc = 0u;
    uint32_t cutHits      = 0u;
    uint32_t firstCutCrc  = 0u;
    for (size_t ti = 0u; ti < rtc.globalMsgs.size(); ++ti)
    {
        const RtcMessageTimeKey& tk = rtc.globalMsgs[ti];
        for (size_t mi = 0u; mi < tk.messages.size(); ++mi)
        {
            const RtcMsg20& msg = tk.messages[mi];
            if (msg.msgId != kRtcMsgSwitchCamera || msg.targetCrc == 0u)
                continue;
            if (firstCutCrc == 0u)
                firstCutCrc = msg.targetCrc;
            if (tk.timeSec <= evalTime + 1e-4f)
            {
                activeCamCrc = msg.targetCrc;
                ++cutHits;
            }
        }
    }

    if (activeCamCrc == 0u)
    {
        if (firstCutCrc != 0u)
            activeCamCrc = firstCutCrc;
        else if (!rtc.cameraTracks.empty())
            activeCamCrc = rtc.cameraTracks[0].cameraNodeNameCrc;
        else if (!scene.worldScene.cameras.empty())
        {
            const WorldCamera& wc0 = scene.worldScene.cameras[0];
            const WorldNode* on0   = scene.worldScene.FindNode(wc0.ownerNodeLinkId);
            activeCamCrc = on0 ? on0->nameCrc : wc0.header.nameCrc;
        }
        else if (!rtc.agentTracks.empty())
        {
            activeCamCrc = rtc.agentTracks[0].targetNodeNameCrc;
        }
    }
    out->activeCameraNodeCrc = activeCamCrc;
    out->cutIndex = (cutHits > 0u) ? (cutHits - 1u) : 0u;

    // 2. Evaluate animated world matrices across RtcNodeBindings (or WorldScene nodes / standalone agentTracks).
    const size_t nbCount = rtc.nodeBindings.size();
    std::vector<Mat4> bindingWorldMats(nbCount, IdentityMat4Local());
    std::vector<uint8_t> bindingState(nbCount, 0u); // 0 = unevaluated, 1 = visiting, 2 = done

    auto findAgentForBinding = [&](size_t bIdx, uint32_t selfCrc) -> const RtcAgentTrack* {
        if (bIdx < rtc.agentTracks.size() && rtc.agentTracks[bIdx].targetNodeNameCrc == selfCrc)
            return &rtc.agentTracks[bIdx];
        for (size_t ai = 0u; ai < rtc.agentTracks.size(); ++ai)
        {
            if (rtc.agentTracks[ai].flags == static_cast<uint16_t>(bIdx) &&
                rtc.agentTracks[ai].targetNodeNameCrc == selfCrc)
            {
                return &rtc.agentTracks[ai];
            }
        }
        for (size_t ai = 0u; ai < rtc.agentTracks.size(); ++ai)
        {
            if (rtc.agentTracks[ai].targetNodeNameCrc == selfCrc)
                return &rtc.agentTracks[ai];
        }
        return nullptr;
    };

    auto evalBindingRecursive = [&](auto& selfRef, size_t bIdx) -> Mat4 {
        if (bIdx >= nbCount)
            return IdentityMat4Local();
        if (bindingState[bIdx] == 2u)
            return bindingWorldMats[bIdx];
        if (bindingState[bIdx] == 1u)
            return IdentityMat4Local();
        bindingState[bIdx] = 1u;

        const RtcNodeBinding& nb = rtc.nodeBindings[bIdx];
        const WorldNode* wn = (nb.nodeLinkId0 != 0u) ? scene.worldScene.FindNode(nb.nodeLinkId0) : nullptr;
        if (!wn && nb.selfCrc != 0u)
        {
            for (size_t ni = 0u; ni < scene.worldScene.nodes.size(); ++ni)
            {
                if (scene.worldScene.nodes[ni].nameCrc == nb.selfCrc)
                {
                    wn = &scene.worldScene.nodes[ni];
                    break;
                }
            }
        }

        Vec3f pos = wn ? wn->localTranslation : Vec3f{0.0f, 0.0f, 0.0f};
        Vec4f rot = wn ? wn->localRotation : Vec4f{0.0f, 0.0f, 0.0f, 1.0f};
        Vec3f scl = wn ? wn->localScale3 : Vec3f{1.0f, 1.0f, 1.0f};

        if (const RtcAgentTrack* at = findAgentForBinding(bIdx, nb.selfCrc))
        {
            if (!at->translationTrack.keys.empty())
                pos = SampleRtcVec3Track(at->translationTrack, evalTime, pos);
            if (!at->rotKeys.empty())
                rot = SampleRtcRotTrack(at->rotKeys, evalTime, rot);
            if (!at->scaleTrack.keys.empty())
                scl = SampleRtcVec3Track(at->scaleTrack, evalTime, scl);
        }

        const Mat4 localMat = BuildNodeLocalMatrix(pos, rot, scl);
        Mat4 worldMat = localMat;
        if (nb.parentIdx >= 0 && static_cast<size_t>(nb.parentIdx) < nbCount &&
            static_cast<size_t>(nb.parentIdx) != bIdx)
        {
            const Mat4 parentWorld = selfRef(selfRef, static_cast<size_t>(nb.parentIdx));
            worldMat = MulMat4RowMajor(localMat, parentWorld);
        }
        else if (nb.parentIdx < 0 && wn && wn->parentIndex >= 0 &&
                 static_cast<size_t>(wn->parentIndex) < scene.worldScene.nodes.size())
        {
            // Support hybrid scenes where hierarchy was authored in WorldNode::parentIndex.
            worldMat = MulMat4RowMajor(localMat, scene.worldScene.nodes[static_cast<size_t>(wn->parentIndex)].worldMatrix);
        }

        bindingWorldMats[bIdx] = worldMat;
        bindingState[bIdx]     = 2u;
        return worldMat;
    };

    for (size_t b = 0u; b < nbCount; ++b)
        evalBindingRecursive(evalBindingRecursive, b);

    // Fallback WorldScene node animator when `nodeBindings` is empty (e.g. compact synthetic Rtc_Z scenes).
    std::vector<Mat4> wsNodeWorldMats;
    if (nbCount == 0u && !scene.worldScene.nodes.empty())
    {
        const size_t nNodes = scene.worldScene.nodes.size();
        wsNodeWorldMats.assign(nNodes, IdentityMat4Local());
        std::vector<uint8_t> wsState(nNodes, 0u);

        auto evalWsNode = [&](auto& selfRef, size_t nIdx) -> Mat4 {
            if (wsState[nIdx] == 2u)
                return wsNodeWorldMats[nIdx];
            if (wsState[nIdx] == 1u)
                return IdentityMat4Local();
            wsState[nIdx] = 1u;

            const WorldNode& wn = scene.worldScene.nodes[nIdx];
            Vec3f pos = wn.localTranslation;
            Vec4f rot = wn.localRotation;
            Vec3f scl = wn.localScale3;
            bool localToParent = (wn.parentIndex >= 0);

            for (size_t ai = 0u; ai < rtc.agentTracks.size(); ++ai)
            {
                const RtcAgentTrack& at = rtc.agentTracks[ai];
                if (at.targetNodeNameCrc == wn.nameCrc)
                {
                    if (!at.translationTrack.keys.empty())
                        pos = SampleRtcVec3Track(at.translationTrack, evalTime, pos);
                    if (!at.rotKeys.empty())
                        rot = SampleRtcRotTrack(at.rotKeys, evalTime, rot);
                    if (!at.scaleTrack.keys.empty())
                        scl = SampleRtcVec3Track(at.scaleTrack, evalTime, scl);
                    if (wn.parentIndex >= 0 && (at.flags & 0x1u) == 0u && at.flags == 0u)
                        localToParent = false;
                    break;
                }
            }

            const Mat4 localMat = BuildNodeLocalMatrix(pos, rot, scl);
            Mat4 worldMat = localMat;
            if (localToParent && wn.parentIndex >= 0 && static_cast<size_t>(wn.parentIndex) < nNodes)
            {
                const Mat4 parentWorld = selfRef(selfRef, static_cast<size_t>(wn.parentIndex));
                worldMat = MulMat4RowMajor(localMat, parentWorld);
            }
            wsNodeWorldMats[nIdx] = worldMat;
            wsState[nIdx]         = 2u;
            return worldMat;
        };

        for (size_t ni = 0u; ni < nNodes; ++ni)
            evalWsNode(evalWsNode, ni);
    }

    auto resolveAnimatedWorldMatrix = [&](uint32_t nodeLinkId, uint32_t nodeNameCrc, Mat4* outMat) -> bool {
        if (nodeLinkId != 0u)
        {
            for (size_t b = 0u; b < nbCount; ++b)
            {
                if (rtc.nodeBindings[b].nodeLinkId0 == nodeLinkId)
                {
                    *outMat = bindingWorldMats[b];
                    return true;
                }
            }
        }
        if (nodeNameCrc != 0u)
        {
            for (size_t b = 0u; b < nbCount; ++b)
            {
                if (rtc.nodeBindings[b].selfCrc == nodeNameCrc)
                {
                    *outMat = bindingWorldMats[b];
                    return true;
                }
            }
        }
        if (!wsNodeWorldMats.empty())
        {
            for (size_t ni = 0u; ni < scene.worldScene.nodes.size(); ++ni)
            {
                const WorldNode& wn = scene.worldScene.nodes[ni];
                if ((nodeLinkId != 0u && wn.linkId == nodeLinkId) ||
                    (nodeNameCrc != 0u && wn.nameCrc == nodeNameCrc))
                {
                    *outMat = wsNodeWorldMats[ni];
                    return true;
                }
            }
        }
        if (nodeNameCrc != 0u)
        {
            for (size_t ai = 0u; ai < rtc.agentTracks.size(); ++ai)
            {
                const RtcAgentTrack& at = rtc.agentTracks[ai];
                if (at.targetNodeNameCrc == nodeNameCrc)
                {
                    const Vec3f pos = SampleRtcVec3Track(at.translationTrack, evalTime, {0.0f, 0.0f, 0.0f});
                    const Vec4f rot = SampleRtcRotTrack(at.rotKeys, evalTime, {0.0f, 0.0f, 0.0f, 1.0f});
                    const Vec3f scl = SampleRtcVec3Track(at.scaleTrack, evalTime, {1.0f, 1.0f, 1.0f});
                    *outMat = BuildNodeLocalMatrix(pos, rot, scl);
                    return true;
                }
            }
        }
        if (nodeLinkId != 0u)
        {
            if (const WorldNode* wn = scene.worldScene.FindNode(nodeLinkId))
            {
                *outMat = wn->worldMatrix;
                return true;
            }
        }
        return false;
    };

    // 3. Match WorldCamera & RtcCameraTrack for `activeCamCrc`.
    const WorldCamera* matchedWorldCam = nullptr;
    uint32_t camOwnerNodeLinkId = 0u;
    for (size_t ci = 0u; ci < scene.worldScene.cameras.size(); ++ci)
    {
        const WorldCamera& wc = scene.worldScene.cameras[ci];
        const WorldNode* on   = scene.worldScene.FindNode(wc.ownerNodeLinkId);
        const uint32_t ownerCrc = on ? on->nameCrc : 0u;
        if ((activeCamCrc != 0u && (ownerCrc == activeCamCrc || wc.header.nameCrc == activeCamCrc)) ||
            activeCamCrc == 0u)
        {
            matchedWorldCam    = &wc;
            camOwnerNodeLinkId = wc.ownerNodeLinkId;
            if (activeCamCrc == 0u)
                activeCamCrc = (ownerCrc != 0u) ? ownerCrc : wc.header.nameCrc;
            break;
        }
    }
    if (matchedWorldCam)
        out->activeCameraLinkId = matchedWorldCam->linkId;
    out->activeCameraNodeCrc = activeCamCrc;

    const RtcCameraTrack* matchedCamTrack = nullptr;
    for (size_t cti = 0u; cti < rtc.cameraTracks.size(); ++cti)
    {
        if (rtc.cameraTracks[cti].cameraNodeNameCrc == activeCamCrc)
        {
            matchedCamTrack = &rtc.cameraTracks[cti];
            break;
        }
    }
    if (!matchedCamTrack && rtc.cameraTracks.size() == 1u && matchedWorldCam == nullptr)
        matchedCamTrack = &rtc.cameraTracks[0];

    // 4. Resolve camera eye & target world positions.
    Mat4 camMat = IdentityMat4Local();
    const bool hasCamMat = resolveAnimatedWorldMatrix(camOwnerNodeLinkId, activeCamCrc, &camMat);
    if (hasCamMat)
    {
        out->eye = {camMat.m[12], camMat.m[13], camMat.m[14]};
    }
    else if (matchedWorldCam && matchedWorldCam->hasWorldPose)
    {
        out->eye = matchedWorldCam->worldEye;
    }

    bool hasResolvedTarget = false;
    if (matchedWorldCam && matchedWorldCam->targetNodeLinkId != 0u)
    {
        const WorldNode* tn = scene.worldScene.FindNode(matchedWorldCam->targetNodeLinkId);
        Mat4 targetMat = IdentityMat4Local();
        if (resolveAnimatedWorldMatrix(matchedWorldCam->targetNodeLinkId, tn ? tn->nameCrc : 0u, &targetMat))
        {
            const Vec3f tPos = {targetMat.m[12], targetMat.m[13], targetMat.m[14]};
            if (IsFiniteVec3(tPos) && LengthSq3(Sub3(tPos, out->eye)) > 1e-6f)
            {
                out->target       = tPos;
                hasResolvedTarget = true;
            }
        }
    }
    if (!hasResolvedTarget)
    {
        if (hasCamMat)
        {
            const Vec3f fwdAxis = Normalize3Or({camMat.m[8], camMat.m[9], camMat.m[10]}, {0.0f, 0.0f, 1.0f});
            out->target = Add3(out->eye, Scale3(fwdAxis, 10.0f));
            hasResolvedTarget = true;
        }
        else if (matchedWorldCam && matchedWorldCam->hasWorldPose)
        {
            out->target       = matchedWorldCam->worldTarget;
            hasResolvedTarget = true;
        }
    }

    if (!IsFiniteVec3(out->eye) || !IsFiniteVec3(out->target) || !hasResolvedTarget)
        return false;

    // 5. Evaluate FOV, roll, nearZ, and farZ from RtcCameraTrack with WorldCamera defaults.
    float fovRad  = (matchedWorldCam && IsFiniteF(matchedWorldCam->fovRadians) && matchedWorldCam->fovRadians > 0.1f)
                        ? matchedWorldCam->fovRadians
                        : 1.04719755f;
    float rollRad = (matchedWorldCam && IsFiniteF(matchedWorldCam->rollRadians))
                        ? matchedWorldCam->rollRadians
                        : 0.0f;
    float nearZ   = (matchedWorldCam && IsFiniteF(matchedWorldCam->nearZ) && matchedWorldCam->nearZ > 0.01f)
                        ? matchedWorldCam->nearZ
                        : 0.5f;
    float farZ    = (matchedWorldCam && IsFiniteF(matchedWorldCam->farZ) && matchedWorldCam->farZ > nearZ + 1.0f)
                        ? matchedWorldCam->farZ
                        : 5000.0f;

    if (matchedCamTrack)
    {
        rollRad = SampleRtcFloatComp12Track(matchedCamTrack->rollTrack, evalTime, rollRad);
        fovRad  = SampleRtcFloatComp12Track(matchedCamTrack->fovTrack, evalTime, fovRad);
        farZ    = SampleRtcFloat16Track(matchedCamTrack->farTrack, evalTime, farZ);
        nearZ   = SampleRtcFloatComp12Track(matchedCamTrack->nearTrack, evalTime, nearZ);
    }

    fovRad  = IsFiniteF(fovRad) ? ClampF(fovRad, 0.15f, 2.85f) : 1.04719755f;
    rollRad = IsFiniteF(rollRad) ? WrapAnglePi(rollRad) : 0.0f;
    nearZ   = (IsFiniteF(nearZ) && nearZ >= 0.05f && nearZ <= 100.0f) ? nearZ : 0.5f;
    farZ    = (IsFiniteF(farZ) && farZ > nearZ + 5.0f && farZ <= 100000.0f) ? farZ : 5000.0f;

    out->fovRadians  = fovRad;
    out->rollRadians = rollRad;
    out->nearZ       = nearZ;
    out->farZ        = farZ;
    // Convert Zouna 4:3 horizontal camera FOV radians (`projY = 0.75 * tan(fov / 2)`) into vertical FOV degrees.
    out->fovDeg      = ClampF(2.0f * atanf(0.75f * tanf(0.5f * fovRad)) * kRadToDeg, 20.0f, 115.0f);

    // 6. Camera basis with roll around the view axis (0x006639D0).
    const axes::CameraBasis basis = axes::RollCamera(axes::MakeCameraBasis(Sub3(out->target, out->eye)), rollRad);
    out->right   = basis.right;
    out->up      = basis.up;
    out->forward = basis.forward;
    out->valid   = true;
    return true;
}

void ApplyRtcPoseToChaseCamera(const RtcCameraPose& pose, const Vec3f* worldOffset, ChaseCameraState* outCam)
{
    if (!outCam || !pose.valid)
        return;

    const Vec3f ofs = (worldOffset && IsFiniteVec3(*worldOffset)) ? *worldOffset : Vec3f{0.0f, 0.0f, 0.0f};
    outCam->initialized = true;
    outCam->eye         = Add3(pose.eye, ofs);
    outCam->target      = Add3(pose.target, ofs);

    outCam->rollRad     = pose.rollRadians;
    outCam->fovDeg = ClampF(pose.fovDeg, 20.0f, 115.0f);
    outCam->nearZ  = (IsFiniteF(pose.nearZ) && pose.nearZ >= 0.05f) ? pose.nearZ : 0.25f;
    outCam->farZ   = (IsFiniteF(pose.farZ) && pose.farZ > outCam->nearZ + 5.0f) ? pose.farZ : 5000.0f;
    if (!IsFiniteF(outCam->aspect) || outCam->aspect <= 0.1f)
        outCam->aspect = 960.0f / 544.0f;

    RebuildChaseCameraMatrices(outCam);
}

// ---------------------------------------------------------------------------------------------------------
// 4. Live In-Game `Rtc_Z` Cutscene Player (`RtcCutscenePlayer`)
// ---------------------------------------------------------------------------------------------------------

static void EvaluateProceduralCutsceneOutput(const RtcCutscenePlayer& player, RtcCutsceneOutput* out)
{
    const float dur = std::max(0.5f, player.durationSec);
    const float u = ClampF(player.timeSec / dur, 0.0f, 1.0f);
    const float s = u * u * (3.0f - 2.0f * u); // smoothstep

    Vec3f eyeOffset = {0.0f, 6.0f, -18.0f};
    Vec3f tgtOffset = {0.0f, 1.5f, 0.0f};
    float fovDeg = 58.0f;

    switch (player.kind)
    {
        case RtcCutsceneKind::HeliportAirlift:
        {
            const float ang = player.anchorYawRad + s * kPi * 1.35f;
            const float rad = 12.0f + 22.0f * s;
            eyeOffset = {sinf(ang) * rad, 4.0f + 28.0f * s, cosf(ang) * rad};
            tgtOffset = {0.0f, 1.0f + 8.0f * s, 0.0f};
            fovDeg = 56.0f + 8.0f * s;
            break;
        }
        case RtcCutsceneKind::Intro:
        {
            const float ang = player.anchorYawRad - 0.8f + s * 2.1f;
            const float rad = 20.0f - 9.0f * s;
            eyeOffset = {sinf(ang) * rad, 3.0f + 3.5f * (1.0f - s), cosf(ang) * rad};
            tgtOffset = {0.0f, 1.2f, 0.0f};
            fovDeg = 55.0f;
            break;
        }
        case RtcCutsceneKind::HubUnlock:
        {
            const float ang = player.anchorYawRad + 0.5f + s * 1.8f;
            eyeOffset = {sinf(ang) * (32.0f - 10.0f * s), 16.0f - 9.0f * s, cosf(ang) * (32.0f - 10.0f * s)};
            tgtOffset = {0.0f, 2.5f, 0.0f};
            fovDeg = 60.0f;
            break;
        }
        case RtcCutsceneKind::VictoryPodium:
        {
            const float ang = player.anchorYawRad + u * kPi * 1.5f;
            eyeOffset = {sinf(ang) * 9.5f, 2.2f + 1.2f * sinf(u * kPi), cosf(ang) * 9.5f};
            tgtOffset = {0.0f, 1.1f, 0.0f};
            fovDeg = 50.0f;
            break;
        }
        case RtcCutsceneKind::RaceStart:
        case RtcCutsceneKind::None:
            break;
    }

    out->eye = Add3(player.anchorPos, eyeOffset);
    out->target = Add3(player.anchorPos, tgtOffset);
    out->up = {0.0f, 1.0f, 0.0f};
    out->fovDeg = fovDeg;
    out->cutIndex = 0u;
    out->usedRtcScene = false;
}

bool StartRtcCutscene(RtcCutscenePlayer* player,
                      RtcCutsceneKind kind,
                      const Vec3f& anchorPos,
                      float anchorYawRad,
                      const char* rtcDpcPath,
                      const RtcScene* preloadedScene,
                      uint32_t sequenceIndex,
                      float fallbackDurationSec)
{
    if (!player || kind == RtcCutsceneKind::None)
        return false;

    StopRtcCutscene(player);
    player->kind = kind;
    player->active = true;
    player->finished = false;
    player->skippable = true;
    player->timeSec = 0.0f;
    player->anchorPos = anchorPos;
    player->anchorYawRad = anchorYawRad;
    player->sequenceIndex = sequenceIndex;
    player->hasLoadedScene = false;

    const float defaultDur = (fallbackDurationSec > 0.5f)
                                 ? fallbackDurationSec
                                 : 6.0f;
    player->durationSec = defaultDur;

    if (preloadedScene && !preloadedScene->sequences.empty())
    {
        player->scene = *preloadedScene;
        player->hasLoadedScene = true;
    }
    else if (rtcDpcPath && rtcDpcPath[0] != '\0')
    {
        if (LoadRtcSceneFromFile(rtcDpcPath, &player->scene) && !player->scene.sequences.empty())
            player->hasLoadedScene = true;
    }

    if (player->hasLoadedScene)
    {
        if (player->sequenceIndex >= static_cast<uint32_t>(player->scene.sequences.size()))
            player->sequenceIndex = 0u;
        const float seqDur = player->scene.sequences[player->sequenceIndex].durationSec;
        if (IsFiniteF(seqDur) && seqDur > 0.25f)
            player->durationSec = seqDur;
    }

    player->letterboxRatio = 0.12f;
    if (kind == RtcCutsceneKind::HeliportAirlift && player->hasLoadedScene)
        player->letterboxRatio = 0.0f; // the same flight as before a race
    if (kind == RtcCutsceneKind::RaceStart)
    {
        if (!player->hasLoadedScene)
        {
            StopRtcCutscene(player);
            return false;
        }
        player->letterboxRatio = 0.0f;
    }
    return StepRtcCutscene(player, 0.0f, &player->lastOutput);
}

bool StepRtcCutscene(RtcCutscenePlayer* player, float dt, RtcCutsceneOutput* outOutput)
{
    if (!player || !player->active)
    {
        if (outOutput)
            *outOutput = RtcCutsceneOutput();
        return false;
    }

    const float safeDt = (IsFiniteF(dt) && dt > 0.0f) ? dt : 0.0f;
    player->timeSec += safeDt;
    if (player->timeSec >= player->durationSec)
    {
        player->timeSec = player->durationSec;
        player->finished = true;
        player->active = false;
    }

    RtcCutsceneOutput out;
    out.active = player->active;
    out.finished = player->finished;
    out.skippable = player->skippable;
    out.kind = player->kind;
    out.timeSec = player->timeSec;
    out.durationSec = player->durationSec;

    // Ease letterbox bars smoothly over first/last 0.45 s.
    const float fadeIn = ClampF(player->timeSec / 0.45f, 0.0f, 1.0f);
    const float fadeOut = ClampF((player->durationSec - player->timeSec) / 0.45f, 0.0f, 1.0f);
    out.letterboxRatio = player->letterboxRatio * std::min(fadeIn, fadeOut);

    bool evaluatedRtc = false;
    if (player->hasLoadedScene && player->sequenceIndex < static_cast<uint32_t>(player->scene.sequences.size()))
    {
        RtcCameraPose pose;
        if (EvaluateRtcCamera(player->scene, player->sequenceIndex, player->timeSec, &pose) && pose.valid)
        {
            out.eye = Add3(player->anchorPos, pose.eye);
            out.target = Add3(player->anchorPos, pose.target);
            out.up = pose.up;
            out.fovDeg = (IsFiniteF(pose.fovDeg) && pose.fovDeg > 10.0f && pose.fovDeg < 140.0f) ? pose.fovDeg : 60.0f;
            if (player->kind == RtcCutsceneKind::RaceStart || player->kind == RtcCutsceneKind::HeliportAirlift)
            {
                // The sequence lies in the frame of the start: +Z ahead, +X to the left.
                const float s = std::sin(player->anchorYawRad), c = std::cos(player->anchorYawRad);
                const auto turn = [s, c](const Vec3f& v) { return Vec3f{v.x * c + v.z * s, v.y, v.z * c - v.x * s}; };
                out.eye = Add3(player->anchorPos, turn(pose.eye));
                out.target = Add3(player->anchorPos, turn(pose.target));
                out.up = turn(pose.up);
            }
            out.cutIndex = pose.cutIndex;
            out.usedRtcScene = true;
            evaluatedRtc = true;
        }
    }

    if (!evaluatedRtc)
        EvaluateProceduralCutsceneOutput(*player, &out);

    player->lastOutput = out;
    if (outOutput)
        *outOutput = out;
    return true;
}

bool SkipRtcCutscene(RtcCutscenePlayer* player)
{
    if (!player || !player->active || !player->skippable)
        return false;
    player->timeSec = player->durationSec;
    player->finished = true;
    player->active = false;
    player->lastOutput.active = false;
    player->lastOutput.finished = true;
    player->lastOutput.letterboxRatio = 0.0f;
    player->lastOutput.timeSec = player->durationSec;
    return true;
}

void StopRtcCutscene(RtcCutscenePlayer* player)
{
    if (!player)
        return;
    player->kind = RtcCutsceneKind::None;
    player->active = false;
    player->finished = false;
    player->hasLoadedScene = false;
    player->sequenceIndex = 0u;
    player->timeSec = 0.0f;
    player->durationSec = 6.0f;
    player->scene = RtcScene();
    player->lastOutput = RtcCutsceneOutput();
}

} // namespace fuelgx
