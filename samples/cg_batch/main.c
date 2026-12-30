/*
 * Cg batch compile check (emulator or console).
 *
 * Reads ux0:data/fuel_cgbatch/in/manifest.tsv, one program per line, tab separated:
 *     id  stage(vp|fp)  entry  file          (file relative to in/)
 * An optional first line "#chunk N" makes the program stop after N compiles in this launch (no DONE marker),
 * so the host can restart it (memory growth of the compiler, long runs). "#opt N" sets the optimization level (2) and
 * "#save" keeps the programs (out/<id>.gxp) of the lines after it. Results go to
 * ux0:data/fuel_cgbatch/out/:
 *     results.tsv   id  status(OK|ERROR|NULL|CRASH|NOFILE)  gxp_bytes  usec  ndiag   (appended per program)
 *     diag.log      "@@ id" then one line per diagnostic: level<TAB>code<TAB>line<TAB>col<TAB>message
 *                   (newlines in messages shown as "\n"), then "@@end"
 *     current.txt   id being compiled right now (a leftover one at start means the previous launch died on it:
 *                   recorded as CRASH and skipped)
 *     DONE          written when every manifest entry has a result
 * Every record is written with open/append/close, so a crash loses at most the program in flight. Programs that
 * already have a result are skipped, so a re-launch resumes.
 * Compile code is the same as samples/gxm_smoke (module load, callbacks, options).
 */
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/shacccg.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned int _newlib_heap_size_user = 160u * 1024u * 1024u;

#define LOG(...) sceClibPrintf("[cg_batch] " __VA_ARGS__)
#define BASE "ux0:data/fuel_cgbatch/"

static SceShaccCgSourceFile g_in;
static SceShaccCgCallbackList g_cb;
static int g_opt = 2, g_save; /* "#opt N": optimization level; "#save": keep each program as out/<id>.gxp */

static SceShaccCgSourceFile *cg_open_file(const char *name, const SceShaccCgSourceLocation *from,
	const SceShaccCgCompileOptions *opts, const char **err)
{
	(void)name; (void)from; (void)opts; (void)err;
	return &g_in;
}

static char *read_file(const char *path, unsigned *size)
{
	SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (fd < 0) return NULL;
	SceOff len = sceIoLseek(fd, 0, SCE_SEEK_END);
	sceIoLseek(fd, 0, SCE_SEEK_SET);
	char *buf = malloc((size_t)len + 1);
	if (!buf) { sceIoClose(fd); return NULL; }
	int got = 0;
	while (got < len) {
		int r = sceIoRead(fd, buf + got, (unsigned)(len - got));
		if (r <= 0) break;
		got += r;
	}
	sceIoClose(fd);
	buf[got] = 0;
	if (size) *size = (unsigned)got;
	return buf;
}

static void append(const char *path, const char *data, unsigned n)
{
	SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (fd < 0) { LOG("cannot append %s -> 0x%08X\n", path, (unsigned)fd); return; }
	sceIoWrite(fd, data, n);
	sceIoClose(fd);
}

static void put(const char *path, const char *s)
{
	SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0) return;
	sceIoWrite(fd, s, (unsigned)strlen(s));
	sceIoClose(fd);
}

static int cg_load(void)
{
	static const char *paths[] = {
		"ur0:/data/libshacccg.suprx", "ux0:/data/libshacccg.suprx", "ux0:/data/fuel_smoke/libshacccg.suprx",
	};
	SceUID mod = -1;
	for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		mod = sceKernelLoadStartModule(paths[i], 0, NULL, 0, NULL, NULL);
		LOG("sceKernelLoadStartModule(%s) -> 0x%08X\n", paths[i], (unsigned)mod);
		if (mod >= 0) break;
	}
	if (mod < 0) return -1;
	sceShaccCgSetDefaultAllocator(malloc, free);
	sceShaccCgInitializeCallbackList(&g_cb, SCE_SHACCCG_TRIVIAL);
	g_cb.openFile = cg_open_file;
	const char *ver = sceShaccCgGetVersionString();
	LOG("SceShaccCg version: %s\n", ver ? ver : "(null)");
	return 0;
}

/* append `s` to buf (size cap), turning control characters into visible escapes */
static void esc(char *buf, unsigned cap, unsigned *n, const char *s)
{
	for (; s && *s && *n + 3 < cap; s++) {
		if (*s == '\n') { buf[(*n)++] = '\\'; buf[(*n)++] = 'n'; }
		else if (*s == '\t' || *s == '\r') buf[(*n)++] = ' ';
		else buf[(*n)++] = *s;
	}
}

static void compile_one(const char *id, const char *stage, const char *entry, const char *file, const char *src, unsigned srclen)
{
	char line[256];
	g_in.fileName = file;
	g_in.text = src;
	g_in.size = srclen;
	SceShaccCgCompileOptions o;
	memset(&o, 0, sizeof(o));
	o.mainSourceFile = file;
	o.targetProfile = strcmp(stage, "vp") == 0 ? SCE_SHACCCG_PROFILE_VP : SCE_SHACCCG_PROFILE_FP;
	o.entryFunctionName = entry;
	o.useFx = 1;
	o.locale = SCE_SHACCCG_ENGLISH;
	o.warningLevel = 2;
	o.optimizationLevel = g_opt;
	o.performanceWarnings = 1;

	put(BASE "out/current.txt", id);
	uint64_t t0 = sceKernelGetProcessTimeWide();
	const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&o, &g_cb, 0);
	uint64_t usec = sceKernelGetProcessTimeWide() - t0;

	const char *status = !out ? "NULL" : out->programData ? "OK" : "ERROR";
	int nd = out ? out->diagnosticCount : 0;
	static char dbuf[65536];
	unsigned n = 0;
	n += (unsigned)snprintf(dbuf + n, sizeof(dbuf) - n, "@@ %s\n", id);
	for (int i = 0; i < nd && n + 600 < sizeof(dbuf); i++) {
		const SceShaccCgDiagnosticMessage *d = &out->diagnostics[i];
		n += (unsigned)snprintf(dbuf + n, sizeof(dbuf) - n, "%s\t%u\t%d\t%d\t",
			d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR ? "ERROR" :
			d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING ? "WARNING" : "INFO",
			(unsigned)d->code, d->location ? (int)d->location->lineNumber : -1,
			d->location ? (int)d->location->columnNumber : -1);
		esc(dbuf, sizeof(dbuf) - 8, &n, d->message);
		dbuf[n++] = '\n';
	}
	n += (unsigned)snprintf(dbuf + n, sizeof(dbuf) - n, "@@end\n");
	append(BASE "out/diag.log", dbuf, n);
	int l = snprintf(line, sizeof(line), "%s\t%s\t%u\t%llu\t%d\n", id, status,
		out && out->programData ? (unsigned)out->programSize : 0u, (unsigned long long)usec, nd);
	append(BASE "out/results.tsv", line, (unsigned)l);
	if (g_save && out && out->programData) {
		char path[160];
		snprintf(path, sizeof(path), BASE "out/%s.gxp", id);
		sceIoRemove(path);
		append(path, (const char *)out->programData, (unsigned)out->programSize);
	}
	if (out) sceShaccCgDestroyCompileOutput(out);
	sceIoRemove(BASE "out/current.txt");
}

/* in-place line splitter: returns next line start, NUL-terminates this one */
static char *next_line(char **p)
{
	char *s = *p;
	if (!s || !*s) return NULL;
	char *e = strchr(s, '\n');
	if (e) { *e = 0; *p = e + 1; } else *p = s + strlen(s);
	if (e && e > s && e[-1] == '\r') e[-1] = 0;
	return s;
}

int main(void)
{
	LOG("start\n");
	sceIoMkdir("ux0:data/fuel_cgbatch", 0777);
	sceIoMkdir(BASE "in", 0777);
	sceIoMkdir(BASE "out", 0777);
	char *man = read_file(BASE "in/manifest.tsv", NULL);
	if (!man) { LOG("FAIL no manifest\n"); put(BASE "out/ERROR", "no manifest"); sceKernelExitProcess(1); return 1; }
	if (cg_load() < 0) { LOG("FAIL compiler module\n"); put(BASE "out/ERROR", "compiler module not loadable"); sceKernelExitProcess(1); return 1; }

	/* previous results: skip those ids; a leftover current.txt is a crash/hang on that id */
	char *res = read_file(BASE "out/results.tsv", NULL);
	char *cur = read_file(BASE "out/current.txt", NULL);
	if (cur && cur[0]) {
		int found = 0;
		if (res) {
			size_t L = strlen(cur);
			for (const char *p = res; (p = strstr(p, cur)); p++)
				if ((p == res || p[-1] == '\n') && p[L] == '\t') { found = 1; break; }
		}
		if (!found) {
			char line[160];
			int l = snprintf(line, sizeof(line), "%s\tCRASH\t0\t0\t0\n", cur);
			append(BASE "out/results.tsv", line, (unsigned)l);
			LOG("previous launch died on %s\n", cur);
			free(res);
			res = read_file(BASE "out/results.tsv", NULL);
		}
		sceIoRemove(BASE "out/current.txt");
	}
	free(cur);

	int chunk = 0, compiled = 0, pending = 0;
	char *p = man, *ln;
	while ((ln = next_line(&p))) {
		if (!*ln) continue;
		if (strncmp(ln, "#chunk ", 7) == 0) { chunk = atoi(ln + 7); continue; }
		if (strncmp(ln, "#opt ", 5) == 0) { g_opt = atoi(ln + 5); continue; }
		if (strcmp(ln, "#save") == 0) { g_save = 1; continue; }
		if (*ln == '#') continue;
		char *f[4] = {0}; int nf = 0;
		for (char *q = ln; nf < 4;) { f[nf++] = q; q = strchr(q, '\t'); if (!q) break; *q++ = 0; }
		if (nf < 4) continue;
		const char *id = f[0];
		int done = 0;
		if (res) {
			size_t L = strlen(id);
			for (const char *r = res; (r = strstr(r, id)); r++)
				if ((r == res || r[-1] == '\n') && r[L] == '\t') { done = 1; break; }
		}
		if (done) continue;
		if (chunk && compiled >= chunk) { pending = 1; break; }
		char path[160];
		snprintf(path, sizeof(path), BASE "in/%s", f[3]);
		unsigned len = 0;
		char *src = read_file(path, &len);
		if (!src) {
			char line[160];
			int l = snprintf(line, sizeof(line), "%s\tNOFILE\t0\t0\t0\n", id);
			append(BASE "out/results.tsv", line, (unsigned)l);
			continue;
		}
		compile_one(id, f[1], f[2], f[3], src, len);
		free(src);
		compiled++;
		if (compiled % 25 == 0) LOG("%d compiled this launch (last %s)\n", compiled, id);
	}
	if (pending) {
		LOG("chunk of %d done, more pending; exiting without DONE\n", compiled);
		put(BASE "out/CHUNK", "more pending");
	} else {
		put(BASE "out/DONE", "done");
		LOG("DONE (%d compiled this launch)\n", compiled);
	}
	sceKernelDelayThread(500 * 1000);
	sceKernelExitProcess(0);
	return 0;
}
