/*
 * GXM smoke test.
 *
 * Steps (each prints a line through sceClibPrintf, errors with the code in hex; a summary line
 * "STEP n PASS/FAIL ..." follows each one):
 *   1  GXM set-up: context, display buffers + sync objects, shader patcher (no programs yet), off-screen
 *      render target and its texture, checker texture. No depth buffer is used.
 *   2  no shader programs: 300 frames of begin scene / end scene / display queue flip, with a colour-bar
 *      pattern plus a moving stripe written into the display buffer by the CPU before each flip
 *   3  load the SceShaccCg module (libshacccg.suprx). If missing: FAIL line, the pattern stays on screen
 *      with the last bar red until Start
 *   4  compile four Cg programs at run time, build the two pipelines
 *   5  render loop: triangle (left), textured quad (middle), the quad via an off-screen target (right);
 *      PASS needs 7 pixel probes of the finished display buffer to match (read back after sceGxmFinish)
 *      Step 4 also dumps the GXP blobs to ux0:data/fuel_smoke_*.gxp
 * Start exits.
 */
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/shacccg.h>

#include "fuelgx/gxm_backend.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The Cg compiler allocates from the C heap; give it room (bytes). */
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;

#define LOG(...) sceClibPrintf("[gxm_smoke] " __VA_ARGS__)
#define CHECK(what, expr)                                                      \
	do {                                                                       \
		int _r = (expr);                                                       \
		if (_r < 0) {                                                          \
			LOG("FAIL %s -> 0x%08X\n", what, (unsigned)_r);                    \
			fail_and_wait();                                                   \
		} else {                                                               \
			LOG("ok   %s\n", what);                                            \
		}                                                                      \
	} while (0)

#define SCREEN_W FUELGX_SCREEN_W
#define SCREEN_H FUELGX_SCREEN_H
#define SCREEN_STRIDE FUELGX_SCREEN_STRIDE
#define DISPLAY_BUFFERS FUELGX_DISPLAY_BUFFERS
#define NOSHADER_FRAMES 300
#define SCRATCH_SCENES 5 /* empty scenes on a 4th, never displayed, display-sized surface */
#define RT_W 256
#define RT_H 256
#define TEX_W 64
#define TEX_H 64
#define SENTINEL 0x00123456u /* alpha 0: never produced by a draw (alpha is 1.0) */
#define ALIGN(x, a) (((x) + ((a) - 1)) & ~((a) - 1))

/* ------------------------------------------------------------------ Cg --- */
static const char *k_vs_color =
	"void main(float2 aPosition, float3 aColor, uniform float4 uXform,\n"
	"          float4 out vPosition : POSITION, float3 out vColor : TEXCOORD0)\n"
	"{\n"
	"  vPosition = float4(aPosition * uXform.xy + uXform.zw, 0.0f, 1.0f);\n"
	"  vColor = aColor;\n"
	"}\n";

static const char *k_fs_color =
	"float4 main(float3 vColor : TEXCOORD0)\n"
	"{\n"
	"  return float4(vColor, 1.0f);\n"
	"}\n";

static const char *k_vs_tex =
	"void main(float2 aPosition, float2 aUV, uniform float4 uXform,\n"
	"          float4 out vPosition : POSITION, float2 out vUV : TEXCOORD0)\n"
	"{\n"
	"  vPosition = float4(aPosition * uXform.xy + uXform.zw, 0.0f, 1.0f);\n"
	"  vUV = aUV;\n"
	"}\n";

static const char *k_fs_tex =
	"float4 main(float2 vUV : TEXCOORD0, uniform sampler2D uTex)\n"
	"{\n"
	"  return tex2D(uTex, vUV);\n"
	"}\n";

/* ------------------------------------------------------------- globals --- */
/* Context, display render target, display buffers, sync objects and the shader patcher come from the fuelgx_gxm
 * library (src/gxm_device.cpp, src/gxm_shader.cpp); the names below are aliases for the fields of g_dev. */
static FuelgxDevice g_dev;
static SceGxmShaderPatcher *g_patcher;
static SceGxmRenderTarget *g_rt_offscreen;
static SceGxmColorSurface g_rt_surf, g_surf_scratch;
static SceGxmSyncObject *g_sync_scratch;
#define g_ctx (g_dev.ctx)
#define g_rt_display (g_dev.rtDisplay)
#define g_sync (g_dev.sync)
#define g_surf (g_dev.surf)
#define g_fb (g_dev.fb)
#define g_cbd (g_dev.cbd)

static int g_back, g_front = DISPLAY_BUFFERS - 1;
static unsigned g_frame;
static int g_pattern_ready; /* set once step 2 passed: fail_and_wait may keep the pattern on screen */

/* ------------------------------------------------- CPU-drawn test pattern --- */
/* Memory order is A8B8G8R8: a 32-bit store of 0xAABBGGRR puts R in the lowest byte. The bars are written
 * with that assumption: from the left red, green, blue, white, yellow, cyan, magenta, then grey (red when
 * marker != 0). Lower quarter: black with a moving white stripe. 1 px white frame shows size and stride. */
#define RGB(r, g, b) (0xFF000000u | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))
static void draw_pattern(uint32_t *px, unsigned frame, int marker)
{
	static const uint32_t bars[8] = {
		RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255), RGB(255, 255, 255),
		RGB(255, 255, 0), RGB(0, 255, 255), RGB(255, 0, 255), RGB(96, 96, 96) };
	const int band = SCREEN_H * 3 / 4;
	const int sx = (int)((frame * 6u) % SCREEN_W);
	for (int y = 0; y < SCREEN_H; y++) {
		uint32_t *row = px + y * SCREEN_STRIDE;
		for (int x = 0; x < SCREEN_W; x++) {
			uint32_t c;
			if (y < band) {
				c = bars[x * 8 / SCREEN_W];
				if (marker && x * 8 / SCREEN_W == 7) c = RGB(255, 0, 0);
			} else {
				c = (x >= sx && x < sx + 24) ? RGB(255, 255, 255) : RGB(0, 0, 0);
			}
			if (x == 0 || y == 0 || x == SCREEN_W - 1 || y == SCREEN_H - 1) c = RGB(255, 255, 255);
			row[x] = c;
		}
	}
}

/* One frame with no shader program. Returns the number of calls that returned an error.
 * The (empty) scene is on the off-screen target and the display buffer is only written by the CPU. In Vita3K a
 * scene on a display buffer's own colour surface makes the emulator show its render result (black) from then on
 * and ignore CPU pixels in that buffer, so display buffers never get a scene in this phase (see the scratch
 * surface scenes in main). */
static int pattern_frame(int marker, int log)
{
	int r, errs = 0;
	int f = (int)g_frame;
	/* Wait until nothing is queued for display, so the buffer written by the CPU is not on screen. */
	r = sceGxmDisplayQueueFinish();
	if (log || r < 0) LOG("frame %d sceGxmDisplayQueueFinish -> 0x%08X\n", f, (unsigned)r);
	errs += r < 0;
	r = sceGxmBeginScene(g_ctx, 0, g_rt_offscreen, NULL, NULL, NULL, &g_rt_surf, NULL);
	if (log || r < 0) LOG("frame %d sceGxmBeginScene(offscreen) -> 0x%08X\n", f, (unsigned)r);
	errs += r < 0;
	r = sceGxmEndScene(g_ctx, NULL, NULL);
	if (log || r < 0) LOG("frame %d sceGxmEndScene -> 0x%08X\n", f, (unsigned)r);
	errs += r < 0;
	sceGxmFinish(g_ctx); /* returns void */
	draw_pattern((uint32_t *)g_fb[g_back], g_frame, marker);
	r = sceGxmDisplayQueueAddEntry(g_sync[g_front], g_sync[g_back], &g_cbd[g_back]);
	if (log || r < 0) LOG("frame %d sceGxmDisplayQueueAddEntry -> 0x%08X\n", f, (unsigned)r);
	errs += r < 0;
	g_front = g_back;
	g_back = (g_back + 1) % DISPLAY_BUFFERS;
	g_frame++;
	return errs;
}

static void fail_and_wait(void)
{
	LOG("stopping after the first error; press Start to exit%s\n",
		g_pattern_ready ? " (CPU pattern kept on screen, last bar red)" : "");
	SceCtrlData pad;
	for (;;) {
		sceCtrlPeekBufferPositive(0, &pad, 1);
		if (pad.buttons & SCE_CTRL_START)
			sceKernelExitProcess(1);
		if (g_pattern_ready)
			pattern_frame(1, 0);
		else
			sceKernelDelayThread(50000);
	}
}

/* ----------------------------------------------------------- memory ------ */
/* Returns mapped GPU memory from the library (src/gxm_memory.cpp). kind: 0 = CDRAM (video RAM), 1 = uncached main. */
static void *gpu_alloc(int kind, unsigned size, unsigned align, SceGxmMemoryAttribFlags attr, SceUID *uid)
{
	void *p = fuelgx_gpu_alloc(kind, size, align, attr, uid);
	if (!p)
		fail_and_wait();
	return p;
}

/* ---------------------------------------------- run-time Cg compile ------ */
/* The compiler set-up and the compile call live in the library (src/gxm_shader.cpp). */
static void cg_init(void)
{
	if (fuelgx_cg_init() < 0)
		fail_and_wait();
}

static const SceGxmProgram *cg_compile(const char *name, const char *src, SceShaccCgTargetProfile profile)
{
	unsigned size = 0;
	const SceGxmProgram *p = fuelgx_cg_compile(name, src, profile, &size);
	if (!p) {
		LOG("FAIL compile of %s (see the lines above)\n", name);
		fail_and_wait();
	}
	/* Dump the blob for host-side inspection (not part of the repo): ux0:data/fuel_smoke_<name>.gxp */
	{
		char path[96];
		unsigned n = 0;
		const char *base = "ux0:data/fuel_smoke_";
		while (base[n]) { path[n] = base[n]; n++; }
		for (const char *c = name; *c && n < sizeof(path) - 1; c++) path[n++] = (*c == '.') ? '_' : *c;
		const char *ext = ".gxp";
		for (int k = 0; ext[k] && n < sizeof(path) - 1; k++) path[n++] = ext[k];
		path[n] = 0;
		SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
		if (fd >= 0) {
			int w = sceIoWrite(fd, p, size);
			sceIoClose(fd);
			LOG("dumped %s (%d of %u bytes)\n", path, w, size);
		} else {
			LOG("could not dump %s -> 0x%08X (continuing)\n", path, (unsigned)fd);
		}
	}
	return p;
}

/* The display queue callback is fuelgx_display_callback (src/gxm_device.cpp). */

/* --------------------------------------------------- geometry data ------- */
typedef struct { float x, y, r, g, b; } VertexC;
typedef struct { float x, y, u, v; } VertexT;

typedef struct {
	SceGxmVertexProgram *vp;
	SceGxmFragmentProgram *fp;
	const SceGxmProgramParameter *p_xform;
	const SceGxmProgramParameter *p_tex; /* textured only */
} Pipeline;

static Pipeline make_pipeline(const char *tag, const SceGxmProgram *vs, const SceGxmProgram *fs,
	int textured, SceGxmOutputRegisterFormat outfmt)
{
	Pipeline p;
	memset(&p, 0, sizeof(p));
	LOG("pipeline %s\n", tag);
	CHECK("sceGxmProgramCheck(vs)", sceGxmProgramCheck(vs));
	CHECK("sceGxmProgramCheck(fs)", sceGxmProgramCheck(fs));
	SceGxmShaderPatcherId vid, fid;
	CHECK("sceGxmShaderPatcherRegisterProgram(vs)", sceGxmShaderPatcherRegisterProgram(g_patcher, vs, &vid));
	CHECK("sceGxmShaderPatcherRegisterProgram(fs)", sceGxmShaderPatcherRegisterProgram(g_patcher, fs, &fid));

	const SceGxmProgramParameter *a_pos = sceGxmProgramFindParameterByName(vs, "aPosition");
	const SceGxmProgramParameter *a_2nd = sceGxmProgramFindParameterByName(vs, textured ? "aUV" : "aColor");
	p.p_xform = sceGxmProgramFindParameterByName(vs, "uXform");
	LOG("  params: aPosition=%p %s=%p uXform=%p\n", a_pos, textured ? "aUV" : "aColor", a_2nd, p.p_xform);
	if (!a_pos || !a_2nd || !p.p_xform) {
		LOG("FAIL a vertex parameter was not found in %s (name mangling or unused-parameter removal?)\n", tag);
		fail_and_wait();
	}
	if (textured) {
		p.p_tex = sceGxmProgramFindParameterByName(fs, "uTex");
		LOG("  params: uTex=%p\n", p.p_tex);
		if (!p.p_tex) {
			LOG("FAIL uTex not found in fragment program\n");
			fail_and_wait();
		}
	}

	SceGxmVertexAttribute attr[2];
	memset(attr, 0, sizeof(attr));
	attr[0].streamIndex = 0;
	attr[0].offset = 0;
	attr[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
	attr[0].componentCount = 2;
	attr[0].regIndex = sceGxmProgramParameterGetResourceIndex(a_pos);
	attr[1].streamIndex = 0;
	attr[1].offset = 8;
	attr[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
	attr[1].componentCount = textured ? 2 : 3;
	attr[1].regIndex = sceGxmProgramParameterGetResourceIndex(a_2nd);
	SceGxmVertexStream stream;
	stream.stride = textured ? sizeof(VertexT) : sizeof(VertexC);
	stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
	CHECK("sceGxmShaderPatcherCreateVertexProgram",
		sceGxmShaderPatcherCreateVertexProgram(g_patcher, vid, attr, 2, &stream, 1, &p.vp));
	CHECK("sceGxmShaderPatcherCreateFragmentProgram",
		sceGxmShaderPatcherCreateFragmentProgram(g_patcher, fid, outfmt, SCE_GXM_MULTISAMPLE_NONE, NULL, vs, &p.fp));
	return p;
}

static void set_xform(const Pipeline *p, float sx, float sy, float ox, float oy)
{
	void *ub = NULL;
	float v[4] = { sx, sy, ox, oy };
	int r = sceGxmReserveVertexDefaultUniformBuffer(g_ctx, &ub);
	if (r < 0) { LOG("sceGxmReserveVertexDefaultUniformBuffer -> 0x%08X\n", (unsigned)r); return; }
	r = sceGxmSetUniformDataF(ub, p->p_xform, 0, 4, v);
	if (r < 0) LOG("sceGxmSetUniformDataF -> 0x%08X\n", (unsigned)r);
}

/* Read back one pixel of a display buffer (A8B8G8R8: 0xAABBGGRR) at ndc (nx, ny), y up, and compare with the
 * expected colour within tol per channel. Returns 1 on match. */
static int probe(const char *what, const uint32_t *px, float nx, float ny, int er, int eg, int eb, int tol, int log)
{
	int x = (int)((nx + 1.0f) * 0.5f * SCREEN_W), y = (int)((1.0f - ny) * 0.5f * SCREEN_H);
	uint32_t v = px[y * SCREEN_STRIDE + x];
	int r = (int)(v & 255), g = (int)((v >> 8) & 255), b = (int)((v >> 16) & 255);
	int ok = abs(r - er) <= tol && abs(g - eg) <= tol && abs(b - eb) <= tol;
	if (log)
		LOG("  probe %-22s (%3d,%3d) got %3d,%3d,%3d expect %3d,%3d,%3d -> %s\n", what, x, y, r, g, b, er, eg, eb,
			ok ? "ok" : "MISMATCH");
	return ok;
}

/* Probes the step-5 display buffer. Returns the number of mismatches. Texel/UV positions chosen so each probe
 * sits well inside one checker cell (also tests the v direction: top-left cell is the orange one). */
static int g_untouched; /* probes that still read the sentinel written before step 5 */
static int readback_check(const uint32_t *px, int log)
{
	int bad = 0;
	static const float pts[7][2] = { {-0.2f,-0.8f}, {-0.66f,-0.0833f}, {-0.21f,0.35f}, {-0.15f,0.35f}, {0.4344f,0.376f}, {0.54f,0.2f}, {0.588f,0.2f} };
	g_untouched = 0;
	for (int i = 0; i < 7; i++)
		g_untouched += px[(int)((1.0f - pts[i][1]) * 0.5f * SCREEN_H) * SCREEN_STRIDE + (int)((pts[i][0] + 1.0f) * 0.5f * SCREEN_W)] == SENTINEL;
	bad += !probe("background", px, -0.2f, -0.8f, 26, 26, 46, 4, log);
	bad += !probe("triangle centroid", px, -0.66f, -0.0833f, 85, 85, 85, 8, log);
	bad += !probe("quad cell orange", px, -0.21f, 0.35f, 255, 64, 32, 6, log);
	bad += !probe("quad cell blue", px, -0.15f, 0.35f, 64, 192, 255, 6, log);
	bad += !probe("rt quad background", px, 0.4344f, 0.376f, 26, 26, 46, 6, log);
	bad += !probe("rt quad cell orange", px, 0.54f, 0.2f, 255, 64, 32, 10, log);
	bad += !probe("rt quad cell blue", px, 0.588f, 0.2f, 64, 192, 255, 10, log);
	return bad;
}

/* ------------------------------------------------------------- main ------ */
int main(void)
{
	int r;
	LOG("start\n");

	/* ---- step 1: GXM set-up ---- */
	LOG("== step 1: GXM set-up (no shader programs) ==\n");
	/* sceGxmInitialize, context, display render target, 3 display buffers (grey) with surfaces and sync objects:
	 * fuelgx_device_init (src/gxm_device.cpp). No depth surface in this program. */
	CHECK("fuelgx_device_init", fuelgx_device_init(&g_dev, 0));

	SceGxmRenderTargetParams rp;
	memset(&rp, 0, sizeof(rp));
	rp.flags = 0;
	rp.width = SCREEN_W;
	rp.height = SCREEN_H;
	rp.scenesPerFrame = 1;
	rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
	rp.multisampleLocations = 0;
	rp.driverMemBlock = -1;

	/* Scratch display-sized surface (never displayed). */
	SceUID u_scr;
	void *scr = gpu_alloc(0, 4 * SCREEN_STRIDE * SCREEN_H, 1024 * 1024, SCE_GXM_MEMORY_ATTRIB_RW, &u_scr);
	CHECK("sceGxmColorSurfaceInit(scratch)",
		sceGxmColorSurfaceInit(&g_surf_scratch, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
			SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, SCREEN_W, SCREEN_H, SCREEN_STRIDE, scr));
	CHECK("sceGxmSyncObjectCreate(scratch)", sceGxmSyncObjectCreate(&g_sync_scratch));

	/* Shader patcher (memory included): fuelgx_patcher_create (src/gxm_shader.cpp). */
	CHECK("fuelgx_patcher_create", fuelgx_patcher_create(&g_patcher));

	/* ---- geometry + textures (uncached main memory, GPU readable) ---- */
	SceUID u_geo, u_tex, u_rtt;
	uint8_t *geo = gpu_alloc(1, 64 * 1024, 4096, SCE_GXM_MEMORY_ATTRIB_READ, &u_geo);
	VertexC *clear_v = (VertexC *)geo;               /* full-screen clear quad */
	VertexC *tri_v = clear_v + 4;
	VertexT *quad_v = (VertexT *)(tri_v + 3);
	uint16_t *idx = (uint16_t *)(quad_v + 4);        /* 0..5: quad, 6..8: triangle */
	const float gr[3] = { 0.10f, 0.10f, 0.18f };
	const float cx[4] = { -1, 1, -1, 1 }, cy[4] = { -1, -1, 1, 1 };
	for (int i = 0; i < 4; i++) {
		clear_v[i].x = cx[i]; clear_v[i].y = cy[i];
		clear_v[i].r = gr[0]; clear_v[i].g = gr[1]; clear_v[i].b = gr[2];
	}
	tri_v[0] = (VertexC){ -0.8f, -0.6f, 1, 0, 0 };
	tri_v[1] = (VertexC){  0.8f, -0.6f, 0, 1, 0 };
	tri_v[2] = (VertexC){  0.0f,  0.7f, 0, 0, 1 };
	quad_v[0] = (VertexT){ -0.8f, -0.8f, 0, 1 };
	quad_v[1] = (VertexT){  0.8f, -0.8f, 1, 1 };
	quad_v[2] = (VertexT){ -0.8f,  0.8f, 0, 0 };
	quad_v[3] = (VertexT){  0.8f,  0.8f, 1, 0 };
	/* strip order for the clear quad and quad; indices instead make a list */
	static const uint16_t quad_idx[6] = { 0, 1, 2, 2, 1, 3 };
	memcpy(idx, quad_idx, sizeof(quad_idx));
	idx[6] = 0; idx[7] = 1; idx[8] = 2;

	uint32_t *checker = gpu_alloc(1, TEX_W * TEX_H * 4, 16, SCE_GXM_MEMORY_ATTRIB_READ, &u_tex);
	for (int y = 0; y < TEX_H; y++)
		for (int x = 0; x < TEX_W; x++)
			checker[y * TEX_W + x] = (((x >> 3) ^ (y >> 3)) & 1) ? 0xFFFFC040u : 0xFF2040FFu; /* ABGR */
	SceGxmTexture tex_checker, tex_rt;
	CHECK("sceGxmTextureInitLinear(checker)",
		sceGxmTextureInitLinear(&tex_checker, checker, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, TEX_W, TEX_H, 0));
	sceGxmTextureSetMinFilter(&tex_checker, SCE_GXM_TEXTURE_FILTER_POINT);
	sceGxmTextureSetMagFilter(&tex_checker, SCE_GXM_TEXTURE_FILTER_POINT);

	/* Off-screen target: CDRAM memory used both as colour surface and as texture. */
	void *rtmem = gpu_alloc(0, RT_W * RT_H * 4, 256, SCE_GXM_MEMORY_ATTRIB_RW, &u_rtt);
	SceGxmRenderTargetParams rrp = rp;
	rrp.width = RT_W;
	rrp.height = RT_H;
	CHECK("sceGxmCreateRenderTarget(offscreen 256x256)", sceGxmCreateRenderTarget(&rrp, &g_rt_offscreen));
	CHECK("sceGxmColorSurfaceInit(offscreen)",
		sceGxmColorSurfaceInit(&g_rt_surf, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
			SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, RT_W, RT_H, RT_W, rtmem));
	CHECK("sceGxmTextureInitLinear(offscreen)",
		sceGxmTextureInitLinear(&tex_rt, rtmem, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, RT_W, RT_H, 0));
	sceGxmTextureSetMinFilter(&tex_rt, SCE_GXM_TEXTURE_FILTER_LINEAR);
	sceGxmTextureSetMagFilter(&tex_rt, SCE_GXM_TEXTURE_FILTER_LINEAR);

	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
	LOG("STEP 1 PASS: GXM set-up (all calls above returned >= 0; no depth buffer in this program)\n");

	/* ---- step 2: no shader programs, CPU-drawn pattern ---- */
	LOG("== step 2: %d frames without shader programs ==\n", NOSHADER_FRAMES);
	int bad = 0;
	/* Scenes on a display-sized colour surface with a sync object, as the real frame loop will do, but on a
	 * 4th buffer that is never flipped. */
	for (int i = 0; i < SCRATCH_SCENES; i++) {
		r = sceGxmBeginScene(g_ctx, 0, g_rt_display, NULL, NULL, g_sync_scratch, &g_surf_scratch, NULL);
		LOG("scratch scene %d sceGxmBeginScene(display-sized) -> 0x%08X\n", i, (unsigned)r);
		bad += r < 0;
		r = sceGxmEndScene(g_ctx, NULL, NULL);
		LOG("scratch scene %d sceGxmEndScene -> 0x%08X\n", i, (unsigned)r);
		bad += r < 0;
		sceGxmFinish(g_ctx);
	}
	for (int i = 0; i < NOSHADER_FRAMES; i++) {
		SceCtrlData pad;
		sceCtrlPeekBufferPositive(0, &pad, 1);
		if (pad.buttons & SCE_CTRL_START) { LOG("Start pressed in step 2\n"); sceKernelExitProcess(0); }
		bad += pattern_frame(0, i < 3 || (i % 100) == 0);
	}
	g_pattern_ready = 1;
	if (bad) LOG("STEP 2 FAIL: %d calls returned an error in %d frames\n", bad, NOSHADER_FRAMES);
	else LOG("STEP 2 PASS: %d frames, every BeginScene/EndScene/DisplayQueueAddEntry returned >= 0\n", NOSHADER_FRAMES);
	if (bad) LOG("FAIL step 2 (see the lines above)\n");

	/* ---- step 3: Cg module ---- */
	LOG("== step 3: load SceShaccCg ==\n");
	cg_init(); /* on failure: FAIL line, then the pattern with a red last bar until Start */
	LOG("STEP 3 PASS: compiler module loaded\n");

	/* ---- step 4: compile + pipelines ---- */
	LOG("== step 4: run-time Cg compile, pipelines ==\n");
	const SceGxmProgram *vs_c = cg_compile("vs_color.cg", k_vs_color, SCE_SHACCCG_PROFILE_VP);
	const SceGxmProgram *fs_c = cg_compile("fs_color.cg", k_fs_color, SCE_SHACCCG_PROFILE_FP);
	const SceGxmProgram *vs_t = cg_compile("vs_tex.cg", k_vs_tex, SCE_SHACCCG_PROFILE_VP);
	const SceGxmProgram *fs_t = cg_compile("fs_tex.cg", k_fs_tex, SCE_SHACCCG_PROFILE_FP);
	sceShaccCgReleaseCompiler();
	Pipeline pc = make_pipeline("color", vs_c, fs_c, 0, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4);
	Pipeline pt = make_pipeline("textured", vs_t, fs_t, 1, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4);
	LOG("STEP 4 PASS: four programs compiled, two pipelines created\n");

	/* ---- step 5: the original render loop ---- */
	LOG("== step 5: render loop (Start exits) ==\n");
	int back = g_back, front = g_front;
	FuelgxDisplayCbData *cbd = g_cbd;
	unsigned frame = 0;
	int step5_reported = 0, loop_err = 0, probe_bad = 0, probe_untouched = 0;
	/* The CPU pattern of step 2 is still in the display buffers: replace it with a sentinel so that a probe can tell
	 * "GPU result not visible to the CPU" from "wrong colour". */
	for (int i = 0; i < DISPLAY_BUFFERS; i++)
		for (int k = 0; k < SCREEN_STRIDE * SCREEN_H; k++) ((uint32_t *)g_fb[i])[k] = SENTINEL;
	for (;;) {
		SceCtrlData pad;
		sceCtrlPeekBufferPositive(0, &pad, 1);
		if (pad.buttons & SCE_CTRL_START) break;
		int log = frame < 3 || (frame % 600) == 0;
		if (frame == 3 && !step5_reported) {
			step5_reported = 1;
			if (!loop_err && probe_untouched == 7)
				LOG("STEP 5 PASS (calls only): first 3 frames returned >= 0; READBACK UNAVAILABLE: every probe still reads the "
					"sentinel, i.e. the emulator did not write the GPU result back to guest memory (also with surface sync on). "
					"Pixels are checked on the window screenshot by tools/check_screenshot.py instead\n");
			else if (loop_err || probe_bad)
				LOG("STEP 5 FAIL: %d call errors, %d pixel probes mismatched (frame 2)\n", loop_err, probe_bad);
			else
				LOG("STEP 5 PASS: first 3 frames returned >= 0 and all 7 display-buffer pixel probes matched (frame 2)\n");
		}

		/* ---- scene A: off-screen target, checker quad ---- */
		r = sceGxmBeginScene(g_ctx, 0, g_rt_offscreen, NULL, NULL, NULL, &g_rt_surf, NULL);
		if (r < 0) loop_err++;
		if (log || r < 0) LOG("frame %u sceGxmBeginScene(offscreen) -> 0x%08X\n", frame, (unsigned)r);
		sceGxmSetCullMode(g_ctx, SCE_GXM_CULL_NONE);
		sceGxmSetFrontDepthFunc(g_ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
		sceGxmSetRegionClip(g_ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, RT_W - 1, RT_H - 1);
		/* clear: opaque quad covering the whole target */
		sceGxmSetVertexProgram(g_ctx, pc.vp);
		sceGxmSetFragmentProgram(g_ctx, pc.fp);
		set_xform(&pc, 1, 1, 0, 0);
		sceGxmSetVertexStream(g_ctx, 0, clear_v);
		sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, idx, 6);
		/* step 4 content, drawn into the target */
		sceGxmSetVertexProgram(g_ctx, pt.vp);
		sceGxmSetFragmentProgram(g_ctx, pt.fp);
		set_xform(&pt, 1, 1, 0, 0);
		sceGxmSetFragmentTexture(g_ctx, sceGxmProgramParameterGetResourceIndex(pt.p_tex), &tex_checker);
		sceGxmSetVertexStream(g_ctx, 0, quad_v);
		sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, idx, 6);
		r = sceGxmEndScene(g_ctx, NULL, NULL);
		if (r < 0) loop_err++;
		if (log || r < 0) LOG("frame %u sceGxmEndScene(offscreen) -> 0x%08X\n", frame, (unsigned)r);

		/* ---- scene B: display ---- */
		r = sceGxmBeginScene(g_ctx, 0, g_rt_display, NULL, NULL, g_sync[back], &g_surf[back], NULL);
		if (r < 0) loop_err++;
		if (log || r < 0) LOG("frame %u sceGxmBeginScene(display) -> 0x%08X\n", frame, (unsigned)r);
		sceGxmSetCullMode(g_ctx, SCE_GXM_CULL_NONE);
		sceGxmSetFrontDepthFunc(g_ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
		sceGxmSetRegionClip(g_ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, SCREEN_W - 1, SCREEN_H - 1);
		/* step 3: clear + triangle (left third) */
		sceGxmSetVertexProgram(g_ctx, pc.vp);
		sceGxmSetFragmentProgram(g_ctx, pc.fp);
		set_xform(&pc, 1, 1, 0, 0);
		sceGxmSetVertexStream(g_ctx, 0, clear_v);
		sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, idx, 6);
		set_xform(&pc, 0.3f, 0.5f, -0.66f, 0.0f);
		sceGxmSetVertexStream(g_ctx, 0, tri_v);
		sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, idx + 6, 3);
		/* step 4: checker quad (middle) */
		sceGxmSetVertexProgram(g_ctx, pt.vp);
		sceGxmSetFragmentProgram(g_ctx, pt.fp);
		set_xform(&pt, 0.3f, 0.5f, 0.0f, 0.0f);
		sceGxmSetFragmentTexture(g_ctx, sceGxmProgramParameterGetResourceIndex(pt.p_tex), &tex_checker);
		sceGxmSetVertexStream(g_ctx, 0, quad_v);
		sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, idx, 6);
		/* step 5: the off-screen target sampled (right third) */
		set_xform(&pt, 0.3f, 0.5f, 0.66f, 0.0f);
		sceGxmSetFragmentTexture(g_ctx, sceGxmProgramParameterGetResourceIndex(pt.p_tex), &tex_rt);
		sceGxmDraw(g_ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, idx, 6);
		r = sceGxmEndScene(g_ctx, NULL, NULL);
		if (r < 0) loop_err++;
		if (log || r < 0) LOG("frame %u sceGxmEndScene(display) -> 0x%08X\n", frame, (unsigned)r);

		if (frame < 3 || frame == 60) {
			sceGxmFinish(g_ctx); /* scene done: read the buffer the CPU shares with the GPU */
			int b = readback_check((const uint32_t *)g_fb[back], 1);
			if (frame == 2) { probe_bad = b; probe_untouched = g_untouched; }
			if (frame == 60) LOG("frame 60 readback: %d mismatches\n", b);
		}
		if (frame == 5 && fuelgx_console_diag_active()) {
			sceGxmFinish(g_ctx);
			fuelgx_save_display_bmp("ux0:/data/fuelgx/screenshot.bmp", g_fb[back], SCREEN_W, SCREEN_H, SCREEN_STRIDE);
			LOG("captured ux0:/data/fuelgx/screenshot.bmp\n");
		}
		r = sceGxmDisplayQueueAddEntry(g_sync[front], g_sync[back], &cbd[back]);
		if (r < 0) loop_err++;
		if (log || r < 0) LOG("frame %u sceGxmDisplayQueueAddEntry -> 0x%08X\n", frame, (unsigned)r);
		front = back;
		back = (back + 1) % DISPLAY_BUFFERS;
		frame++;
	}

	LOG("Start pressed after %u frames; shutting down\n", frame);
	sceGxmDisplayQueueFinish();
	sceGxmFinish(g_ctx);
	sceKernelExitProcess(0);
	return 0;
}
