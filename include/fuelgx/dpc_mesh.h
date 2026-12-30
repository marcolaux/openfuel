// fuelgx/dpc_mesh.h
//
// Portable C++17 loader for retail FUEL .DPC BigFile 3D geometry and linked material/bitmap records:
//   - BigFile container + streamed resource bank enumerator, UnPack_Z::DecodeRS (0x00696960), Name_Z::GetID (0x00669160)
//   - Mesh_Z / MeshPc_Z (0x00808CB0 / 0x00808D80 / 0x007CC160)
//   - Skin_Z / SkinPc_Z (0x0087FC30 / 0x00842770) and Skel_Z (0x007B4830)
//   - Lod_Z (0x00883770)
//   - Surface_Z / SurfacePc_Z (0x0080F220 / 0x00848710) with patch triangulation
//   - Bitmap_Z (0x00728630 / 0x007286A0), Material_Z (0x006DDC50 / 0x00695F70), MaterialObj_Z (0x007B77A0)
//
// Compiles cleanly on both 64-bit host (unit tests) and 32-bit PS Vita (-fno-exceptions -fno-rtti).
// Under __vita__, UploadSceneToGxm creates GXM vertex/index buffers and ready-to-enqueue EngineMesh,
// EngineMaterial, and EngineBitmap records.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <vector>

#include "fuelgx/renderer.h"
#include "fuelgx/vehicle_rig.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Zouna Name_Z CRC32 & UnPack_Z::DecodeRS
// ---------------------------------------------------------------------------------------------------------

// Case-insensitive Name_Z::GetID (0x00669160): ASCII 'A'..'Z' lowered, MSB-first 0x04C11DB7 table stepped right.
uint32_t DpcNameId(const char* name, uint32_t seed = 0);

// Bounds-checked UnPack_Z::DecodeRS (0x00696960). `src` begins with `<uint32_t unpackedSize, uint32_t packedSize>`
// followed by the RS LZ bitstream at `src + 8`. Returns false if truncated or out-of-window.
bool DpcDecodeRS(const uint8_t* src, size_t srcSize, uint8_t* dst, size_t dstSize);

// Known class-name CRCs (DpcNameId("<ClassName>")).
constexpr uint32_t kClassCrcMeshZ        = 0x52B12EB5u; // "Mesh_Z" (creates MeshPc_Z on PC)
constexpr uint32_t kClassCrcSkinZ        = 0x53415807u; // "Skin_Z" (creates SkinPc_Z on PC)
constexpr uint32_t kClassCrcSkelZ        = 0xD73B85ECu; // "Skel_Z"
constexpr uint32_t kClassCrcLodZ         = 0x73DC6A13u; // "Lod_Z"
constexpr uint32_t kClassCrcSurfaceZ     = 0x65B38A8Du; // "Surface_Z" (creates SurfacePc_Z on PC)
constexpr uint32_t kClassCrcBitmapZ      = 0x57B1F99Eu; // "Bitmap_Z"
constexpr uint32_t kClassCrcMaterialZ    = 0x8362982Bu; // "Material_Z"
constexpr uint32_t kClassCrcMaterialObjZ = 0x32A7DC67u; // "MaterialObj_Z"
constexpr uint32_t kClassCrcAnimatedMaterialZ = 0xE48C96A6u; // "MaterialAnim_Z"

// True when `shaderId` is within the engine's vertex-format range [0, 0x2F] and not the unmapped 0x2E slot.
bool IsValidMeshShaderId(uint16_t shaderId);
// Expected stream-0 vertex stride in bytes for common 3D mesh shaderIds (0 -> unknown/variable).
uint32_t ExpectedStrideForShaderId(uint16_t shaderId);

// ---------------------------------------------------------------------------------------------------------
// 2. Parsed 3D geometry, skeleton/LOD, material, and bitmap records
// ---------------------------------------------------------------------------------------------------------

struct DpcObjectHeader
{
    uint32_t nameCrc = 0;
    uint32_t datasLinkId = 0;
    uint32_t objectFlags = 0; // Object_Z +0x60 (bit 0x02 gates extra strip u32 array in Mesh_Z::Load)
    uint16_t geometryType = 0;
    Vec3f bsphereCenter = {0.0f, 0.0f, 0.0f};
    float bsphereRadius = 0.0f;
    float fadeDistance = 0.0f; // Object_Z +0x5C, in units of 10 m * node scale (0 = never faded, world_lod.h)
    bool valid = false;
};

// Named attachment sphere of a Mesh_Z header (24 bytes) or a Skel_Z body (28 bytes: plus owner bone).
// Vehicle parts use them as joints: LOCAL_LOOKAT, LOCAL_LINK*, LOCAL_ATTACH, LOCAL_LIMIT.
struct DpcNamedPoint
{
    uint32_t nameCrc = 0;
    Vec3f pos = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
};

// Named box of a Mesh_Z header or Lod_Z body (72 bytes) or a Skel_Z body (76 bytes): axes as rows.
struct DpcNamedBox
{
    uint32_t nameCrc = 0;
    float axes[3][3] = {};
    Vec3f center = {0.0f, 0.0f, 0.0f};
    Vec3f half = {0.0f, 0.0f, 0.0f};
};

// The three floats Lod_Z keeps at +0x7C..+0x84 and Mesh_Z at +0x11C..+0x124 (world_lod.h: units and formulas).
struct DpcDrawRange
{
    float nearFade = 0.0f;    // +0x7C / +0x11C
    float farCut = 0.0f;      // +0x80 / +0x124
    float lodDistance = 1.0f; // +0x84 (Lod_Z only)
};

struct DpcVertexStream
{
    uint32_t vertexCount = 0;
    uint32_t stride = 0;
    uint32_t flags = 0;
    std::vector<uint8_t> bytes; // Raw D3D9 vertex layout (DrawQueuedItem converts D3DCOLOR once on upload/use)
};

struct DpcIndexStream
{
    uint32_t indexCount = 0;
    uint32_t flags = 0;
    std::vector<uint16_t> indices;
};

struct DpcDrawGroup
{
    uint32_t vbIndex = 0;
    uint32_t ibIndex = 0;
    uint32_t extraStreams = 0;
    uint32_t extraIndex = 0;
    uint16_t primType = PrimitiveTriangleList;
    uint16_t shaderId = 0;
    uint16_t minVertexIndex = 0;
    uint32_t numVertices = 0;
    uint32_t startIndex = 0;
    uint32_t primCount = 0;
    int32_t baseVertexIndex = 0;
    uint32_t startVertex = 0;
    uint16_t stride = 0;
    int16_t materialIndex = -1;
    uint32_t materialLinkId = 0; // Resolved via Mesh_Z::materialLinkIds or Skin_Z + Skel_Z
    uint32_t firstPiece = 0, pieceCount = 0; // DpcMesh::pieces; count 0: not cut
};

// So many triangles of a draw group, one piece after the other, and their box (mesh_pieces.h).
struct DpcMeshPiece
{
    uint32_t triangles = 0;
    Vec3f lo = {}, hi = {};
};

struct DpcCollisionFace
{
    uint16_t points[3] = {}; // Into DpcMesh::collisionPoints
    uint16_t material = 0;   // Into DpcMesh::materialLinkIds
};

// The solid faces of a mesh with their points, in the order of the file (neighbours lie together).
struct DpcCollisionMesh
{
    static constexpr size_t kChunkFaces = 16u;
    struct Chunk
    {
        Vec3f low, high;
    };
    std::vector<Vec3f> points;
    std::vector<uint16_t> indices; // Three per face
    std::vector<Chunk> chunks;     // Bounds of every kChunkFaces faces
    Vec3f low = {0.0f, 0.0f, 0.0f}, high = {0.0f, 0.0f, 0.0f};
};

// Collision shapes of an Object_Z that has them (Lod_Z +0x6C / +0x74, Mesh_Z header). `flags` & 2: solid for
// vehicles (0x0071DD80); bits 26..28 tell the computer drivers what the box means to them (0x00619D70).
struct DpcCollisionBox
{
    float rows[3][4] = {}; // Row r: axis r, then component r of the centre (0x00743CE0)
    float half[3] = {};
    uint32_t flags = 0;
    bool ofBone = false; // From the skeleton: moves with its bone when the object falls (falling_scenery.h)
};

struct DpcCollisionSphere
{
    Vec3f center = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
    uint32_t flags = 0;
};

// How a mesh looks when it is hit (0x007CB4E0, 0x007CB550): each collision point that a hit reaches moves its vertices by an
// offset the artists made. The vertices are those of the second stream of the groups with shaderId 8.
struct DpcDamageMorph
{
    std::vector<uint16_t> points;  // Pairs: collision point, start in `links`
    std::vector<Vec3f> at;         // By pair: where that point is
    std::vector<uint16_t> links;   // Offset, count, then the vertices
    std::vector<int16_t> offsets;  // x, y, z, unused; 1/4096 m
    uint32_t vertexCount = 0;
};

struct DpcMesh
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    DpcDrawRange drawRange;
    bool bodyLoaded = false;
    std::vector<Vec3f> cpuPoints;
    std::vector<uint32_t> materialLinkIds;
    std::vector<uint32_t> materialNameCrcs; // Populated in legacy .07 meshes
    std::vector<DpcVertexStream> vbs;
    std::vector<DpcIndexStream> ibs;
    std::vector<DpcDrawGroup> groups;
    std::vector<DpcMeshPiece> pieces;
    DpcDamageMorph damageMorph; // Empty for most
    std::vector<DpcCollisionFace> collisionFaces; // Until BuildCollisionMesh, like the points
    std::vector<Vec3f> collisionPoints;
    std::shared_ptr<const DpcCollisionMesh> collision;
    std::vector<DpcCollisionBox> collisionBoxes; // Count only for a mesh that is placed itself, not as part of a Lod_Z
    std::vector<DpcCollisionSphere> collisionSpheres;
    std::vector<DpcNamedPoint> namedPoints;
    std::vector<DpcNamedBox> namedBoxes; // The kBox* names only
    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    bool hasBounds = false;
    bool isVehiclePart = false; // One part of a VehicleRig, not a model of its own
};

struct DpcSkinSection
{
    uint32_t skelMaterialIndex = 0;
    int32_t bonePalette[21] = {};
    uint32_t morphCount = 0;
};

struct DpcSkinMeshBinding
{
    uint32_t meshLinkId = 0;
    std::vector<DpcSkinSection> sections;
};

struct DpcSkin
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    bool bodyLoaded = false;
    std::vector<uint32_t> meshLinkIds;
    std::vector<DpcSkinMeshBinding> bindings;
};

struct DpcSkelBone
{
    uint32_t nameCrc = 0;
    int32_t parentIndex = -1;
    float localMatrix[16] = {};
    float inverseBindMatrix[16] = {};
    // The record as the retail skeletons have it: name at +0xF4, parent at +0xE8.
    uint32_t boneNameCrc = 0;
    int32_t treeParent = -1;
};

struct DpcSkel
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    bool bodyLoaded = false;
    std::vector<DpcSkelBone> bones;
    std::vector<uint32_t> materialLinkIds;
    std::vector<DpcNamedPoint> namedPoints;
    std::vector<DpcNamedBox> namedBoxes; // The kBox* names only
    std::vector<DpcCollisionBox> restBoxes; // All of them, in object space for the rest pose of their bones
    std::vector<uint8_t> restBoxBones;      // For each of them its bone, an index into `bones`
};

// What clone.tsc makes of an object: IT_DECORDYNMESH_G breaks into pieces, IT_DYNOBJ_G is a loose body.
enum class PropKind : uint8_t
{
    Fixed,
    Breaks,
    Loose,
    Animated, // IT_ANIMATED: falls when the player comes near (DpcLod::falls); in PropKinds only, its `prop` is Fixed
};

// The loop of a burnt trunk, the only sound that objects of the world carry (docs/GAME_AUDIO.md).
constexpr uint32_t kFireSoundLinkId = 0xEFE65BEBu;

struct DpcLod
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    DpcDrawRange drawRange;
    bool bodyLoaded = false;
    std::vector<DpcCollisionBox> collisionBoxes;
    std::vector<DpcCollisionSphere> collisionSpheres;
    std::vector<uint32_t> partLinkIds; // Links to Skin_Z / Mesh_Z / Surface_Z objects
    uint32_t skelLinkId = 0;
    std::vector<uint32_t> clipLinkIds; // Animation_Z
    std::vector<uint32_t> clipKeys;    // Of each, such as kClipStanding (world_animation.h)
    uint32_t worldRefLinkId = 0;
    uint32_t soundLinkId = 0; // Sound_Z of the object's table of sounds, of the burnt trunks (kFireSoundLinkId)
    uint32_t hitSoundLinkIds[2] = {}; // Of keys 132 (a hit) and 131 (a hard hit) in that table, 0 = none
    std::vector<DpcNamedBox> namedBoxes; // The kBox* names only
    // Set by Usa1SectorStreamer, from clone.tsc and the object's UserDefine_Z
    PropKind prop = PropKind::Fixed;
    bool falls = false;                 // Class IT_ANIMATED
    float density = 50.0f;              // MASSEVOLUMIQUE of a loose body
    std::vector<uint32_t> pieceLinkIds; // Lod_Z of the pieces it breaks into
};

struct DpcSurfaceEdge
{
    uint16_t p0 = 0;
    uint16_t p1 = 0;
    uint16_t ctrl0 = 0;
    uint16_t ctrl1 = 0;
};

// A bicubic Bezier patch between four edges.
struct DpcSurfacePatch
{
    uint16_t flags = 0; // Bits 1..4: edge runs backwards; 7..8 and 9..10: cells less one, across and along
    uint16_t edgeIndices[4] = {};
    uint32_t materialLinkId = 0;
};

struct DpcSurface
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    bool bodyLoaded = false;
    std::vector<Vec3f> points;
    std::vector<DpcSurfaceEdge> edges;
    std::vector<DpcSurfacePatch> patches;
    std::shared_ptr<const DpcCollisionMesh> collision; // The decks of some bridges are nothing else
    // Triangulated patch mesh in VertexND_Z format (shaderId = 0, stride = 36) for hardware drawing.
    DpcVertexStream triVb;
    DpcIndexStream triIb;
    std::vector<DpcDrawGroup> triGroups;
    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    bool hasBounds = false;
};

struct DpcBitmap
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint16_t kind = 0;
    int32_t width = 0;
    int32_t height = 0;
    int32_t declaredDataSize = 0;
    uint8_t filterFlags = 4;
    float lodBias = 0.0f;
    uint8_t mipsMinusOne = 0;
    uint8_t formatCode = 0;
    uint8_t rawHeader28[0x1C] = {}; // Exact 28-byte slice corresponding to EngineBitmap +0x12..+0x2D
    bool headerLoaded = false;
    bool bodyLoaded = false;
    bool solid = false; // BitmapIsSolid, noted by NoteSolidBitmap: the upload may take the pixels
    uint8_t emptyPercent = 0; // BitmapEmptyPercent, noted with it
    uint8_t mean[4] = {};     // red, green, blue, alpha of the 1 x 1 mip (BitmapMean), noted with it; alpha 0: not known
    std::vector<uint8_t> pixels;
};

struct DpcMaterial
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    bool bodyLoaded = false;
    uint8_t rawParams[0x88] = {}; // Exact 0x88-byte slice corresponding to EngineMaterial +0x0C..+0x93
    Vec3f diffuse = {1.0f, 1.0f, 1.0f};
    float opacity = 1.0f;
    Vec3f emissive = {0.0f, 0.0f, 0.0f};
    uint32_t flags = 0;
    uint32_t textureLinkIds[9] = {}; // EngineMaterial +0x9C..+0xBF (slots 0..7 = sDiffuse..sAddNormalLocal)
    // Drawn only with the scattering techniques (variants 6 and 7): upload keeps every feature bit of the material
    // instead of reducing it to what the forward technique (variant 2) offers.
    bool scatteringOnly = false;
};

struct DpcMaterialObjEntry
{
    uint32_t keyCrc = 0;
    std::vector<uint32_t> linkIds;
};

struct DpcMaterialObj
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    bool bodyLoaded = false;
    std::vector<DpcMaterialObjEntry> entries;
};

struct DpcAnimatedMaterial // Surfaces name their material through one of these
{
    uint32_t linkId;
    uint32_t materialLinkId;
};

struct DpcScene
{
    char versionString[256] = {};
    bool isLegacy07 = false;
    uint32_t blockCount = 0;
    uint32_t totalObjects = 0;
    uint32_t streamedObjects = 0;
    uint32_t framingErrors = 0;
    uint32_t decompressionErrors = 0;
    uint32_t payloadParseErrors = 0;

    std::vector<DpcMesh> meshes;
    std::vector<DpcSkin> skins;
    std::vector<DpcSkel> skels;
    std::vector<DpcLod> lods;
    std::vector<DpcSurface> surfaces;
    std::vector<DpcBitmap> bitmaps;
    std::vector<DpcMaterial> materials;
    std::vector<DpcMaterialObj> materialObjs;
    std::vector<DpcAnimatedMaterial> animatedMaterials;
    std::vector<VehicleRig> vehicleRigs;

    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    bool hasBounds = false;

    const DpcMesh* FindMesh(uint32_t linkId) const;
    const DpcSkin* FindSkin(uint32_t linkId) const;
    const DpcSkel* FindSkel(uint32_t linkId) const;
    const DpcLod* FindLod(uint32_t linkId) const;
    const DpcSurface* FindSurface(uint32_t linkId) const;
    const DpcBitmap* FindBitmap(uint32_t linkId) const;
    const DpcMaterial* FindMaterial(uint32_t linkId) const;
};

// ---------------------------------------------------------------------------------------------------------
// 3. Direct raw-slice parsers & full .DPC archive loaders
// ---------------------------------------------------------------------------------------------------------

bool ParseObjectHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcObjectHeader* out,
                              size_t* consumedOut = nullptr, bool legacy07 = false);
bool ParseMeshHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcMesh* out, bool legacy07 = false);
bool ParseMeshPcPayload(const uint8_t* data, size_t size, uint32_t objectFlags, DpcMesh* out, bool legacy07 = false);
// An object with this flag also has the boxes on the bones of its first part (0x00884DC0).
constexpr uint32_t kObjectSkinCollides = 0x00400000u;
// Adds those the object does not have itself already.
void AddSkeletonBoxes(const DpcSkel& skel, DpcLod* lod);

// Turns collisionFaces into `collision`, without the faces of materials that `solid` refuses.
void BuildCollisionMesh(DpcMesh* mesh, bool (*solid)(void* user, uint32_t materialLinkId), void* user);
// The same for the curved patches of a surface.
void BuildSurfaceCollision(DpcSurface* surface, bool (*solid)(void* user, uint32_t materialLinkId), void* user);
bool MaterialIsSolid(const DpcMaterial& material); // For vehicles: EngineMaterial +0x38

bool ParseSkinPcPayload(const uint8_t* data, size_t size, DpcSkin* out, bool legacy07 = false);
bool ParseSkelPayload(const uint8_t* data, size_t size, DpcSkel* out);
bool ParseLodPayload(const uint8_t* data, size_t size, DpcLod* out);
bool ParseSurfacePcPayload(const uint8_t* data, size_t size, DpcSurface* out);
bool ParseBitmapHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcBitmap* out, bool legacy07 = false);
bool ParseBitmapPayload(const uint8_t* data, size_t size, DpcBitmap* out, bool legacy07 = false);
bool ParseMaterialPayload(const uint8_t* data, size_t size, DpcMaterial* out, bool legacy07 = false);
bool ParseMaterialObjPayload(const uint8_t* data, size_t size, DpcMaterialObj* out);

bool LoadDpcSceneFromMemory(const uint8_t* data, size_t size, DpcScene* out);
bool LoadDpcSceneFromFile(const char* path, DpcScene* out);

// ---------------------------------------------------------------------------------------------------------
// 4. Vita GXM GPU upload helpers
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

struct GxmDrawSubmesh
{
    EngineMesh mesh;
    const EngineMaterial* material = nullptr;
    uint32_t meshLinkId = 0;
    uint32_t materialLinkId = 0;
    uint32_t materialNameCrc = 0;
    uint32_t meshIndex = 0;
    uint32_t groupIndex = 0;
    bool isSurface = false;
    bool usesSkinning = false;
};

class UploadPieces; // upload_pieces.h

struct GxmUploadedScene
{
    std::vector<VertexBuffer*> vertexBuffers;
    std::vector<IndexBuffer*> indexBuffers;

    // Contiguous 0x30-byte EngineBitmap records and 0xC4-byte EngineMaterial records (stable addresses after upload).
    // Empty for every bitmap whose texture exists; the upload makes them. A copy here would be a second one of every texture.
    std::vector<std::vector<uint8_t>> bitmapPixels;
    uint32_t bitmapBytes = 0; // of the pixels it was given
    std::vector<uint8_t> bitmapStorage;             // N * 0x30 bytes; synthetic handle `handleBase + i` -> &bitmapStorage[i * 0x30]
    std::vector<uint32_t> bitmapLinkIds;            // linkId for bitmap `i`
    uint32_t handleBase = 0x10000u;                 // Distinct base so multiple uploaded scenes can coexist

    std::vector<uint8_t> materialStorage; // M * 0xC4 bytes
    std::vector<uint32_t> materialLinkIds;

    std::vector<GxmDrawSubmesh> submeshes;
    std::vector<EngineMesh> coarseMeshes; // by submesh, stream0 where a coarser one casts the shadow (coarse_shadow.h)
    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    bool hasBounds = false;

    // While UploadSceneBitmaps is at work: how many are done, and which of them have a texture
    std::vector<uint8_t> bitmapUsable;
    size_t bitmapsDone = 0;
    // While UploadSceneSome is at work, behind the textures
    bool materialsDone = false;
    size_t meshesDone = 0, surfacesDone = 0;

    void* ResolveBitmapHandle(uint32_t handle) const;
};

// Uploads all renderable MeshPc_Z (and triangulated SurfacePc_Z) VBs/IBs, builds EngineBitmap & EngineMaterial
// records, resolves material->bitmap links, and populates `out->submeshes` ready for EnqueueDrawItem.
// `inScene`: the meshes are drawn with RetailSceneVariant(); their materials keep every map and technique type that
// those techniques have (normal and specular maps, car types). Otherwise the check is against variant 2.
// `takePixels`: `scene` itself when it does not need its pixels any more; they are moved instead of copied.
bool UploadSceneToGxm(Renderer* r, const DpcScene& scene, GxmUploadedScene* out, uint32_t handleBase = 0x10000u,
                      bool inScene = false, DpcScene* takePixels = nullptr);

// The textures of UploadSceneToGxm in pieces, for a scene that comes into the picture on the way: each call makes some until
// `maxBytes` are passed and takes their pixels. True when all are made; UploadSceneToGxm with the same scene, `out` and
// `handleBase` then does the rest. `out` must be empty before the first call.
bool UploadSceneBitmaps(DpcScene* scene, GxmUploadedScene* out, uint32_t handleBase, uint32_t maxBytes);

// All of UploadSceneToGxm (`inScene`, the pixels are taken) in pieces: called once a picture until it is not `More` any more. After
// `Failed` (no memory) the next call goes on with the same piece. `out` must be empty before the first call.
enum class SceneUpload { More, Done, Failed };
SceneUpload UploadSceneSome(Renderer* r, DpcScene* scene, GxmUploadedScene* out, uint32_t handleBase, UploadPieces* pieces);

// Makes the texture of a 0x30-byte bitmap record now instead of at its first draw, and frees the pixels it points to.
// False: no texture, the pixels stay.
bool UploadBitmapRecord(uint8_t* bitmapRecord, std::vector<uint8_t>* pixels);

// Destroys all VertexBuffers, IndexBuffers, and created GXM texture slots owned by `u`.
void ReleaseUploadedScene(Renderer* r, GxmUploadedScene* u);

// Materials whose diffuse texture is not there: not in the scene, not found by its handle, or not made. They are drawn white.
uint32_t CountMissingDiffuse(const GxmUploadedScene& u);

// Installs up to 32 live GxmUploadedScene instances into a static handle table and calls SetEngineHandleResolver
// unless a custom chained resolver has opted in via SetPreserveCustomHandleResolver(true).
void RegisterUploadedSceneHandles(const GxmUploadedScene* u);
void UnregisterUploadedSceneHandles(const GxmUploadedScene* u);
void* ResolveRegisteredUploadedSceneHandle(uint32_t handle);
void SetPreserveCustomHandleResolver(bool preserve);
bool IsCustomHandleResolverPreserved();

// Populates skinning slot 19 (c[125..250], 21 bones x 6 vec4s) with identity 3x4 position & rotation matrices
// and clears morph slot 28 (c[122]) so skinned retail meshes (Vertex1Blend_Z / Vertex4Blend_Z) draw in bind pose.
void UploadIdentityBonePalette(Renderer* r);

#endif // __vita__

} // namespace fuelgx
