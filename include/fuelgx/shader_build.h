// fuelgx/shader_build.h
//
// Read-only view of the run-time shader build (docs/SHADERS.md): the request table, the programs that
// were built or loaded from the cache, the per-program uniform mapping, the technique table, and the lazily created
// fragment-program variants. The build itself is driven through Renderer::BuildShaderPrograms and
// Renderer::StartShaderCompileThread (src/gxm_shader.cpp); Configure() is optional and must precede them.
//
// Vita only (SDK headers).
#pragma once

#include <psp2/gxm.h>

#include <stdint.h>
#include <string>

namespace fuelgx
{
namespace shaders
{

struct Config
{
    // Folder with the user's game data (docs/SHADERS.md "Data folder"): shaders/ (the game's HLSL sources),
    // shaderlib/requests.tsv, shaderlib/techniques.tsv. Trailing slash required.
    const char* dataDir = "ux0:/data/fuel/";
    // Compiled-program cache (docs/SHADERS.md "Cache"). Trailing slash required.
    const char* cacheDir = "ux0:/data/fuelgx/shadercache/";
    // When set, one line per processed request is appended here the moment it is done (open / append / close), so a
    // crash loses at most the request in flight. Used by samples/backend_shaders.
    const char* journalPath = nullptr;
    // Test aid: only requests with index % stride == 0 are processed (1 = all).
    uint32_t stride = 1;
    // Stop the pass after this many compiles in this launch (0 = no limit). The pass is then reported incomplete
    // (BuildStats::complete false); the relaunch resumes from the cache. Used to bound the compiler's memory growth.
    uint32_t maxCompiles = 0;
    // Call fuelgx_cg_release() when a pass that compiled something has finished.
    bool releaseCompilerAfterBuild = true;
    // StartShaderCompileThread: worker stack size in KiB.
    uint32_t workerStackKiB = 1024;
};

void Configure(const Config& c);

enum class Status : uint8_t
{
    Pending,
    Ok,
    SkippedTwoColour, // pixel program with two colour outputs: dropped by decision
    TranslateFailed,
    CompileFailed,
    NoInput // translator could not read the sources
};

enum class Origin : uint8_t
{
    None,
    Compiled,   // compiled in this launch
    Cache,      // program loaded from a cache blob after translation (text hash known)
    CacheIndex  // program loaded through the request index: no translation, no compile
};

struct RequestInfo
{
    const char* key;      // "stem#entry#define#define" (the original's request key)
    uint8_t stage;        // 0 vertex, 1 pixel
    Status status;
    Origin origin;
    int32_t program;      // index into the program table, -1 if none
    uint32_t translateUsec, compileUsec, loadUsec;
    uint32_t gxpBytes;
    uint8_t sha1Full[20]; // SHA-1 of the complete translated text (header included); zero when not translated
    uint8_t sha1Body[20]; // SHA-1 of the text after its two header lines (the cache key)
    const char* error;    // first line of the failure, "" otherwise
};

// One uniform / sampler / attribute parameter of a compiled program, from sceGxmProgram parameter queries, joined with
// the translator manifest where the names agree.
struct ParamUse
{
    char name[56];
    uint8_t category;        // SceGxmParameterCategory
    uint8_t componentCount;
    uint16_t arraySize;
    uint16_t resourceIndex;  // register / texture unit / attribute register
    int16_t layoutField;     // index into fuelgx::kFragmentFields; kFragmentFieldCount = alpha test, +1 = colour correction; -1 none
    int16_t d3dRegister;     // first D3D register from the manifest, -1 unknown
    uint16_t d3dVec4;        // vec4 registers the manifest entry spans (arrays: array length), 0 unknown
};

struct ProgramInfo
{
    uint8_t stage;                   // 0 vertex, 1 pixel
    const SceGxmProgram* program;    // owned by the library; valid until the renderer is shut down
    uint32_t gxpBytes;
    uint8_t sha1Body[20];
    SceGxmShaderPatcherId patcherId; // nullptr until registered
    uint32_t paramCount;
    const ParamUse* params;
    uint64_t layoutFieldMask;        // bit i: parameter named like kFragmentFields[i] exists (pixel programs)
    bool usesVertexC;                // vertex program declares the register array "c"
    uint16_t cVec4;                  // its length in vec4
    uint64_t cBlocks;                // vertex: the registers of "c" it reads, a bit per four (src/vertex_registers.h)
    uint8_t colorTargets;            // from the translator manifest (pixel), 0 unknown
    uint8_t samplerCount;
    uint8_t samplerUnit[16];         // manifest sampler -> unit order
    char samplerName[16][24];
};

struct BuildStats
{
    bool inputsLoaded;
    bool phase1Done;              // phase 1 has ended (complete, or stopped by Config::maxCompiles, or inputs missing)
    bool complete;                // phase 1 finished for every selected request
    bool registered;              // phase 2 (patcher registration) finished
    bool indexHit;                // the request index was valid: no translation needed for cached requests
    uint32_t requests;            // rows of requests.tsv
    uint32_t selected;            // after Config::stride
    uint32_t processed;
    uint32_t translated;          // translations run in this launch
    uint32_t compiled;            // compiles run in this launch (successful or not)
    uint32_t loadedFromCache;     // requests satisfied by a blob (with or without translation)
    uint32_t viaIndex;            // ... of which without translation
    uint32_t okRequests, skippedTwoColour, translateFailed, compileFailed, noInput;
    uint32_t distinctPrograms;    // programs in the table
    uint32_t skippedTwoColourDistinct; // distinct translated bodies among the skipped requests
    uint32_t registeredPrograms;
    uint32_t cacheBlobsWritten, cacheBlobsCorrupt;
    uint64_t translateUsec, compileUsec, loadUsec, registerUsec, totalUsec;
    uint32_t heapArenaPeakKiB, heapInUsePeakKiB, heapArenaBeforeKiB, heapArenaAfterKiB;
    uint32_t compilerModuleKiB;   // memsz of the libshacccg segments, 0 when it was not loaded
    bool compilerLoaded;
    bool compilerReleased;
    char compilerVersion[48];
    uint32_t techniques;
    bool packHit;                 // shadercache.pack was loaded and valid
    bool packWritten;             // shadercache.pack was written/refreshed at the end of phase 1
    uint32_t viaPack;             // distinct programs satisfied from shadercache.pack without per-file sceIoOpen
    uint64_t packReadUsec;        // wall time spent reading and CRC-checking shadercache.pack
    uint32_t opaquePrograms;      // non-discard opaque pixel GXP variants registered for kAlphaTestOff draws
    uint32_t opaqueCompiled;      // opaque pixel GXP variants compiled in this launch
    uint32_t opaqueFromCache;     // opaque pixel GXP variants loaded from fo_*.gxp cache blobs
    uint32_t misses;              // programs compiled after the start-up build ("shader MISS" lines); 0 with a pre-built cache
};

const BuildStats& Stats();
bool BuildFinished();
uint32_t RequestCount();
const RequestInfo* Request(uint32_t i);
uint32_t ProgramCount();
const ProgramInfo* Program(uint32_t i);

// Techniques (shaderlib/techniques.tsv): the renderer's pass records, each with up to three (vertex, pixel) request pairs.
struct Technique
{
    uint32_t shaderId;
    uint16_t mask;
    uint8_t variant, kind, flags, decl, passCount;
    uint16_t vsRequest[3], psRequest[3];
};
uint32_t TechniqueCount();
const Technique* TechniqueAt(uint32_t i);
const Technique* FindTechnique(uint8_t variant, uint32_t shaderId, uint8_t kind, uint8_t flags, uint16_t mask);

// Fragment program for (pixel program, vertex program, FragmentVariantIndex) created on first use (the patcher links it to
// the vertex program's outputs) and kept until the renderer is shut down. nullptr on failure. Only after registration.
SceGxmFragmentProgram* GetFragmentProgram(uint32_t pixelProgram, uint32_t vertexProgram, int variant);
// Same as GetFragmentProgram with an explicit GXM output register format (UCHAR4, FLOAT for F32_R shadow atlas, HALF4 for F16x4).
SceGxmFragmentProgram* GetFragmentProgramEx(uint32_t pixelProgram, uint32_t vertexProgram, int variant,
                                            SceGxmOutputRegisterFormat outputFormat);
uint32_t FragmentProgramCount();
// Variants of a pixel program (docs/CONSOLE_TESTING.md, "Wave H4"), made from the translated Cg. Looked up in the variant pack
// and the cache folder before anything is translated; tools/prebuild_shaders.sh makes all of them, so that none is compiled
// during play. Fields that cannot change the program at hand (a ground tier on a prop, shadow reads on a program without
// shadows) are ignored, so they never make a second copy. Returns -1 when nothing is left to change or it cannot be built.
struct PixelVariant
{
    bool opaque = false;       // without the alpha-test discard
    int shadowReads = 9;       // 9: original, 4, 1, 0: no lookup (shadow = 1)
    bool optimize = false;     // compiler optimisation level 3
    bool noWetness = false;    // define bNoWetness (removes reflection cube branch when dry)
    bool halfPs = false;       // keep original HLSL half precision on hot shaders (ground/scat_mesh/scat_part)
    uint8_t tier = 0;          // 0: retail, 1: 1-bump ground, 2: 0-bump ground, 3: distant water
    bool directBb = false;     // inline FUEL tone curve to U8 back buffer (directbb=1)
    bool screen = false;       // with directBb, additive cards: alpha before the curve, for BlendMode::Screen
    // GetFastPair alone:
    bool premultiplied = false;  // blended meshes: alpha before the curve, for BlendMode::Premultiplied; smoke: BlendMode::Smoke
    uint8_t fast = 0;            // 1: ground, 2: objects and vehicles, 4: dust and smoke, 8: plants, 16: wheel tracks
    bool oneShadowSlice = false; // the vertex program can place the point in the shadow map
    bool softShadow = false;     // four shadow reads on the ground
    bool softWide = false;       // instead of the four the blurred copy (soft_fp.inc), wheel tracks included
    bool softBlend = false;      // with softShadow: also on this mesh (painted ground next to the car, objects of the world, plants with softWide)
    bool headlights = false;     // night: the fast ground and object pairs show the headlights
    bool headNear = false;       // with headlights: ground near the lamps, its relief in the beam
    bool headPlants = false;     // with headlights: on plants too (tunable headplants)
    bool flatTracks = false;     // wheel tracks lit as flat ground, without their normal map
    bool gloss = false;          // the sun mirrored in the ground (tunable groundgloss)
    bool fullExtinction = false; // ground with a decal by day: extinction above 1 is not cut off (tunable groundext)
    bool haze = false;           // meshes and riders: the haze comes from constants (object_haze.h)
    bool skinBlend = false;      // riders with four bones: one blended matrix instead of four transforms (tunable skinblend)
};
int32_t GetPixelVariant(uint32_t pixelProgram, const PixelVariant& variant);
// The fast pair of src/fast_shaders for a ground or object surface drawn directly to the back buffer: the light vectors, texture
// and shadow map places come from the vertex program. False when there is none (another shader, wet ground, several shadow slices).
// Of `variant` only fast, directBb, opaque, noWetness, oneShadowSlice, softShadow, softWide, softBlend, premultiplied, flatTracks, gloss, fullExtinction, haze and skinBlend count.
bool GetFastPair(uint32_t pixelProgram, uint32_t vertexProgram, const PixelVariant& variant, int32_t* fastPixel, int32_t* fastVertex);
// The variant with `opaque` alone, for draws with flag::kAlphaTestOff (hidden surface removal). A clip() of the original stays.
int32_t GetOpaquePixelProgram(uint32_t pixelProgram);
int32_t GetPaintPixelProgram(int kind); // tests: 0 a tenth of white, 1 black, 2 black with the holes of the texture
int32_t GetFlatPixelProgram();        // a constant colour, no discard
int32_t GetFlatDiscardPixelProgram(); // a constant colour with an unreachable discard (SCE_GXM_PASS_TYPE_DISCARD)

// Makes the cache files of the given variants, without registering them, for the program pairs that the techniques of the
// renderer variants in use (1, 3, 6, 7) request, in the order of `variants`. Writes the names of all that exist (and of the
// built-in programs) to `listPath`, one per line. Stops after `maxCompiles` (0 = no limit); the next launch goes on from the
// files.
struct PrebuildStats
{
    uint32_t wanted = 0, present = 0, compiled = 0, failed = 0;
    uint32_t missing = 0; // Check
    bool complete = false;
};
enum class PrebuildMode : uint8_t
{
    Files,   // every program as a file in the cache folder, for the packs of a computer
    Check,   // compiles nothing and counts what is neither in a pack nor in the cache folder; the list names all that is wanted
    Missing, // compiles what Check would count: a player's console with other shader files
};
// Except with Files `listPath` may be null.
PrebuildStats PrebuildVariants(const PixelVariant* variants, uint32_t count, uint32_t maxCompiles, const char* listPath,
                               PrebuildMode mode = PrebuildMode::Files);
// How far the build is, for a picture that another thread shows. Step 1: BuildShaderPrograms, step 2: PrebuildVariants; 0: neither.
struct WorkProgress
{
    uint32_t step, done, total;
};
WorkProgress WorkDone();
// Programs that were used once are read at the start of the next launch: reading one takes 5.5 to 9 ms, which a picture of a race
// does not have. AppendUsedVariants adds what this launch asked for beyond the list; it writes to the card, so only while a
// picture may take long, and with no picture being submitted. LoadUsedVariants reads and registers the programs of the present
// quality setting that are not there yet, at most 1000 (used_shaders.h); it compiles nothing and passes over names it does not
// know. Lists that came with the shader packs, in the package or on the card, serve a player's first launch; any may be missing.
struct UsedVariants
{
    uint32_t listed = 0, loaded = 0, bytes = 0, micros = 0;
    // In no pack: found as a file of its own (part of `loaded`), not found, left out because the time was up (usedloose)
    uint32_t loose = 0, missing = 0, left = 0, looseMicros = 0;
};
UsedVariants LoadUsedVariants(const char* listPath);
bool AppendUsedVariants(const char* listPath);
// A program that is not on the list and first shows up in a race. While `on`, GetPixelVariant and GetFastPair do not wait for
// the card: a thread reads the file, they answer kLateProgram until it is there, and the draw is left out of those pictures.
// 6 ms from a pack, but 435 ms for a file of its own in the cache folder: with thousands of files there the card is searched
// through for each name. Off (the default): they wait, for pictures that must be whole at once.
constexpr int32_t kLateProgram = -2;
void SetLateReads(bool on);
struct LateStats // since the last call
{
    uint32_t programs = 0, loose = 0;  // read late; of these not in a pack
    uint32_t longestUs = 0, waitUs = 0; // the longest read; the longest time from asking until it was there
    uint32_t pictureUs = 0;            // the longest time one program still took in a picture
    char longest[48] = {};             // its file
};
LateStats TakeLateStats(); // not while a picture is submitted
// libshacccg.suprx is on the card. Without it only cached programs exist.
bool CompilerAvailable();
// The shader cache folder, with its final slash.
const char* CacheFolder();
void MakeFolders(const char* path); // every level of "ux0:data/fuelgx/packtest/"
// ux0:data/fuelgx/packtest.flag is there: the program acts as on a console that only has the VPK and the game's files (docs/SHADERS.md 11.11).
bool OnlyPackage();
// Hash of the game's shader files, the request table and this program's translator, as hex; zeros before the build.
std::string SourceStamp();
// The request table's programs were made for these game files, here or for the package (reads the inputs of the build).
bool RequestIndexFits();
// Both pack files are whole and were made for this program, each in the program package or in the cache folder.
bool ShaderPacksUsable();

// Test aid: translate and compile one request again, bypassing the cache (loads the compiler when needed).
bool RecompileRequest(uint32_t request, uint32_t* gxpBytes, uint32_t* compileUsec);
// Test/profiling aid: translate a single-output pixel request, strip the synthetic `gAlphaTest` `discard` statement,
// compile and register the resulting opaque GXP with the active patcher, and return its new program index.
bool CompilePixelRequestWithoutDiscard(uint32_t request, int32_t* outProgram, uint32_t* gxpBytes, uint32_t* compileUsec);
// Releases the compiler (no-op when it was never loaded); later compiles load it again.
void ReleaseCompiler();

// --- gameshader --- (docs/SHADERS.md section 12): read-only views of the translator manifest kept per program.
// One vertex input of a vertex program: the HLSL semantic (usage name and index, as the D3D vertex declaration
// elements are matched), the type as the translator wrote it and the ATTRn register name.
struct VertexInput
{
    char name[40];      // manifest name of the member ("position", "morph_d0"); the compiled parameter is this or "<struct>.<name>"
    char usage[16];     // POSITION, NORMAL, TEXCOORD, BLENDINDICES, COLOR, ...
    uint8_t usageIndex;
    char type[10];      // float4, float3, int4, ...
    uint8_t components; // 1..4 from the type
    bool isInt;
};
uint32_t VertexInputCount(uint32_t program);
bool VertexInputAt(uint32_t program, uint32_t i, VertexInput* out);
// True when sampler `i` (manifest order, as ProgramInfo::samplerName) is a samplerCUBE.
bool SamplerIsCube(uint32_t program, uint32_t i);
// The patcher the programs were registered with (nullptr before registration).
SceGxmShaderPatcher* Patcher();
// --- end gameshader ---

} // namespace shaders
} // namespace fuelgx
