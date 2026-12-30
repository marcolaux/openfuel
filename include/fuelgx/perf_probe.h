// Console performance measurements (docs/CONSOLE_TESTING.md, "Wave H4"). Active only when
// ux0:data/fuelgx/perf.cfg exists; without the file every call returns at once.
//
// perf.cfg, one "key value" per line:
//   arm / bus / gpu / xbar <MHz>   clocks set with scePower...ClockFrequency, read back and logged
//   core4 1                        worker threads go to the 4th core (needs CapUnlocker; else they stay on three)
//   novsync 1                      the display takes a finished frame at once, so no frame waits for the screen
//   laps 2                         as 1, and the steps inside a draw (about 10 marks more per draw)
//   laps 1                         times the parts of the frame and of every draw (10 marks per draw, a few ms per
//                                  frame), "PERFLAPS" lines
//   pb <MiB>                       size of the GXM parameter buffer
//   idle 1                         lowest-priority probe threads count the free time of each core in every segment
//   set <name> <value>             a number of the program, see tunable.h; one line each
//   off <name> ...                 parts left out from the start: shadows cube veg water fx postfx sound physics ground world
#pragma once

#include <psp2/gxm.h>

#include <stdint.h>

namespace fuelgx
{
namespace perf
{

enum Part : uint32_t
{
    kShadows = 1u << 0,
    kCube = 1u << 1,
    kVegetation = 1u << 2,
    kWater = 1u << 3,
    kEffects = 1u << 4,
    kPostFx = 1u << 5,
    kSound = 1u << 6,
    kPhysics = 1u << 7,
    kGround = 1u << 8,
    kWorld = 1u << 9,
};
uint32_t PartByName(const char* name); // 0 = unknown

// Times the caller adds to the current frame, extra columns of the csv files.
enum Column : uint32_t
{
    kColSim,     // vehicles, computer drivers, contacts
    kColSound,   // the sound step of the game thread
    kColStream,  // world streaming, all of it
    kColTerrain, // of which: terrain and road recentring
    kColSector,  //           sector streaming and upload
    kColPhysic,  //           collision index
    kColGround,  // ground update
    kColVeg,     // vegetation update
    kColRacers,  // of kColSim: the computer drivers of a race decide
    kColTraffic, //             the traffic decides
    kColMove,    //             all vehicles and loose objects move
    kColEffects, // wheel dust, smoke, skid marks, debris (simulation only)
    kColShaderLoad, // inside the submission, first use of a program: read from the card (or compiled) and registered
    kColShaderMake, //                        first use of a program with this vertex layout or blending: patched
    kColJoin,       // the game thread waits for the submission of the frame before (submit_ahead.h)
    kColPropList,   // of kColSector: the step of the props list
    kColPropTake,   // of kColPropList: a finished list is taken over
    kColNear,       // of kColSector: every 15th tick, what of the map is near
    kColPlaced,     //                the same for the generated props, and what the reader has brought
    kColArchives,   //                the archives of camps and races
    kColUpload,     //                meshes and textures to the graphics memory
    kColTrunks,     // of kColMove: the trees and bushes near every body are looked up
    // Jobs of the frame's workers, for which the game thread waits before it closes the picture (kSecJobWait). Line PERFJOBS.
    kColWalls,      // great walls, before the ground of the same worker (great_walls.h)
    kColGroundJob,  // the ground after them
    kColRoadJob,    // roads of the small map after it
    kColPlantJob,   // the other worker: trees and bushes
    kColRiderJob,   //                   poses of the drivers
    kColCount
};

bool Enabled();
void Init();       // reads perf.cfg, sets the clocks, finds the free time of the cores; before any thread of the program
bool NoVsync();
bool Laps(); // parts of a frame are measured: everything stays on the game thread
uint32_t ParameterBufferBytes(uint32_t standard); // the "pb" line of perf.cfg, else the standard size
bool Off(Part part);
void SetOff(uint32_t mask);
uint32_t ConfigOff(); // the "off" line of perf.cfg
struct HeapWatch // src/heap_watch.cpp
{
    uint32_t bytes = 0, peak = 0;             // of the C heap ("arena")
    uint32_t lately = 0;                      // its highest size since WatchHeapAnew
    uint32_t limit = 0;                       // _newlib_heap_size_user, 0: not known
    uint32_t base = 0;                        // address of its first byte
    uint32_t failed = 0, failedBytes = 0;     // enlargements refused at _newlib_heap_size_user, size of the last one
};
HeapWatch Heap();
void WatchHeapAnew();
#ifdef FUELGX_HEAP_SITES
void DumpHeapSites(const char* when); // src/heap_sites.cpp
#endif

void LogState(const char* when);                  // clocks, power, memory, heap
void LogUnknownTunables();                       // settings of perf.cfg or a segment that no code asks for
void PlaceWorker(int threadId, const char* name); // after sceKernelCreateThread, before or after its start
// For sceGxmEndScene; null when nothing measures. `display`: the buffer the scene draws into, when it is one for the screen.
const SceGxmNotification* SceneNotification(const char* scene, const void* display = nullptr);
// After it, for the same scene: the notification at the end of its vertices (nullptr without perf.cfg).
const SceGxmNotification* SceneVertexNotification();
// The first vertices of the scene that is open were given to the GPU before its end (midflush): its time begins here.
void SceneStartsNow();
// The GPU clock of the normal game (autores): the same notifications without perf.cfg, one per scene, and one thread that
// waits for them. A picture's time is what the GPU had work of its scenes, the wait for a buffer on the screen left out.
void GpuClock(bool on);
void GpuPicture(uint32_t id);              // the scenes from now on belong to this picture, id > 0
bool GpuPictureMs(uint32_t id, float* ms); // false: not through yet (or long ago)
void DisplayReleased(const void* buffer);  // display queue thread: this buffer has left the screen
void SetFlipColumn(const char* name);      // a last column of the csv files with NoteFlip's bits (flip.h); "": none
void NoteFlip(uint32_t bits);              // the switches of the pictures from now on
void NoteResolution(uint32_t percent);     // the "res" column of the csv files
void NoteDetail(uint32_t percent);         // "detail": where the parts of the objects are (objauto)
void AddColumn(Column column, uint32_t micros);
void FrameEnd(uint32_t presentMicros, uint32_t submitMicros); // once per presented frame
void SetFrameDraws(uint32_t draws);
// Draws, triangles and vertices of the same picture by GeometryCategory (csv columns n:, t: and v:<category>).
constexpr uint32_t kGeometryKinds = 6u;
void SetFrameGeometry(const uint32_t (&draws)[kGeometryKinds], const uint32_t (&triangles)[kGeometryKinds],
                      const uint32_t (&vertices)[kGeometryKinds]);
// Where the present picture was taken and what is in it, the last columns of the csv files: to name the slow places of a race.
struct Picture
{
    int32_t x = 0, z = 0;    // the player's vehicle, metres
    float y = 0.0f;
    float eye[3] = {}, forward[3] = {}, fov = 0.0f; // the camera, for a "cam" at the same place (fov: degrees, upright)
    uint32_t gates = 0;      // of a race: passed so far
    uint32_t cars = 0;       // opponents in front of the camera, up to 60 m away
    uint32_t dust = 0;       // quads of dust, stones and spray
    uint32_t tracks = 0;     // draws of wheel tracks
    uint32_t screen = 0;     // draws of drops and splashes on the screen
    uint32_t bodies = 0, loose = 0; // knocked-over things that are bodies, and those of them the last step moved
    uint32_t steps = 0;      // of 1/60 s the simulation made for this picture
    uint32_t awake = 0;      // knocked-over things fully computed, all steps together
    uint32_t contacts = 0, impulses = 0; // of vehicles and those things, all steps together (RetailStepWork)
    uint32_t behind = 0;     // meshes left out behind walls (wallcull)
};
void NotePicture(const Picture& picture);
void Note(const char* text); // game thread: a line PERFNOTE with the picture's number after the measured part, for the first 32
void InputRead(); // the input of the next picture was read now
void Queued();    // this picture is given to the GPU and then to the display queue
void SubmitBegins(); // the scenes from here on belong to the present frame, whichever thread ends them
// The same thread, after sceDisplaySetFrameBuf: with "counter 1" notes the number that a plugin (PSVshell, mode FPS) has drawn
// into the picture, a second opinion on the frame rate. PERFCOUNTER lists the pixels of every number and how often it was there.
void ReadCounter(const void* picture, uint32_t pitch);
void Shown(uint32_t blanks); // display queue thread: a new picture is on the screen, the one before was there for so many blanks
// The parts of a frame of the game thread. Mark(x) charges the time since the previous mark to x, so the parts add up to the
// whole frame. The parts up to kSecPresent are always measured: the columns "p:<name>" of the csv files and the line
// PERFPARTS. With "laps 1" the parts per draw come too, and those up to kSecPresent also get the thread's run time (a
// system call each, some dozens per frame): a part whose wall time is well above its run time waits.
enum Section : uint32_t
{
    kSecUpdate,      // what lies between two frames and has no part of its own: input, menus, rules of the game
    kSecSim,         // vehicles, computer drivers, contacts (as the column "sim")
    kSecCamera,      // the camera's steps: ground and contacts under it
    kSecFx,          // steps of dust, tracks, debris, drops on the screen (as the column "effects")
    kSecRiderStep,   // steps of the drivers' motions
    kSecRules,       // race rules, standings
    kSecStream,      // world streaming (as the column "stream")
    kSecSound,       // vehicles, voices, music
    kSecJoin,        // waits for the submit thread (as the column "join")
    kSecWeather,     // light, haze and weather of the frame
    kSecSetup,       // camera, viewport, post settings, headlights
    kSecSigns,       // the signs of a race, placed anew once a second
    kSecVegUpdate,
    kSecGroundUpdate,
    kSecCastWorld,   // culling and queueing of the shadow casters, all slices
    kSecCastGround,
    kSecCastPlants,
    kSecCastVehicle,
    kSecCube,
    kSecSky,         // sky dome and light uploads
    kSecGroundQueue,
    kSecPlantQueue,
    kSecWater,
    kSecWorldQueue,  // culling and queueing of the streamed world
    kSecParticles,
    kSecPoi,         // wrecks and race start markers
    kSecVehicleQueue, // the player's vehicle and driver
    kSecOthersQueue, // the other vehicles
    kSecRidersQueue, // their drivers
    kSecTracks,      // debris and wheel tracks
    kSecDust,        // particles of the vehicles
    kSecNavigator,   // helicopter and the arrows to the next gate
    kSecEffects,     // disasters, water on the screen, weather
    kSecHud,         // HUD and menu
    kSecJobWait,     // waits for the frame workers (ground and plants)
    kSecSort,        // sorting and target of every queued item
    kSecLoop,        // run time of the whole draw loop; its wall time is in the parts below
    kSecPresent,     // end of the frame: queueing the picture, waiting for the screen
    // Per draw, wall time only; draws into the shadow atlas are counted apart.
    kSecScene,       // sceGxmBeginScene / EndScene
    kSecPost,        // screen copies and post effects
    kSecQueue,       // the draw loop between two draws
    kSecLib,         // 2D draws, dynamic batch, quad pool
    kSecApply,       // the item's state blocks
    kSecTechnique,   // technique selection
    kSecItem,        // textures of the item
    kSecGeometry,    // vertex colour order, buffer use
    kSecPrograms,    // vertex and fragment programs
    kSecState,       // render state and textures
    kSecUniforms,
    kSecDraw,        // streams and sceGxmDraw
    // With "laps 2" only, taken out of the part before that they belong to (MarkFine).
    kSecPickTexture, // programs: the material's first texture and its alpha test
    kSecPickPixel,   // programs: which form of the pixel program
    kSecBindProgram, // state: render flags, vertex and fragment program
    kSecBindTexture, // state: only sceGxmSetFragmentTexture and what it takes; finding the textures stays in "state"
    kSecFlushBlocks, // uniforms: state blocks to registers
    kSecVertexReserve,
    kSecVertexWrite,
    kSecPixelReserve,
    kSecPixelGather, // uniforms: what changed for the pixel program
    kSecPixelWrite,  // uniforms: its copy into the ring
    kSecCount
};
void Mark(Section section);
inline bool g_fineLaps = false; // laps 2
inline void MarkFine(Section section)
{
    if (g_fineLaps)
        Mark(section);
}
// The time until the end of the block belongs to `section`, what came before it to kSecUpdate. Not inside another one.
struct SectionScope
{
    const Section section;
    explicit SectionScope(Section s, Section before = kSecUpdate) : section(s) { Mark(before); }
    ~SectionScope() { Mark(section); }
    SectionScope(const SectionScope&) = delete;
    SectionScope& operator=(const SectionScope&) = delete;
};
void SetShadowPass(bool shadow); // the parts per draw that follow belong to the shadow atlas

// Counts per frame, "PERFCOUNT" lines.
enum Counter : uint32_t
{
    kCntVertexBuffers,  // default uniform buffers written
    kCntVertexReused,   // draws that kept the buffer of the draw before
    kCntFragmentBuffers,
    kCntFragmentReused,
    kCntUniformBytes,
    kCntBitmaps,        // bitmaps resolved to texture slots
    kCntSmokes,         // placed smoke and fire: effects there are
    kCntSmokeSteps,     // steps of whole effects
    kCntSmokeParticles, // particles moved in them
    kCntSmokeToned,     // quads of them brighter than white, fitted by ToneSmoke
    kCntVehicles,       // other vehicles and drivers queued
    kCntShadowSolid,    // triangles drawn into the shadow map without the alpha test
    kCntShadowTested,   // and with it
    kCntRenames,        // buffers that a lock gave new memory, because the GPU may still read the old
    kCntGpuBlocks,      // blocks of GPU memory asked of the system (gxm_memory.cpp): dear, about 25 ms on the console
    kCntCount
};
void Count(Counter counter, uint32_t n = 1u);

void Begin(const char* name); // a measured run; the frames until End are recorded
void End();                   // waits for the GPU, logs "PERF" lines and writes ux0:data/fuelgx/perf_<name>.csv

} // namespace perf
} // namespace fuelgx
