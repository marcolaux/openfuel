// Host test driver for src/hlsl2cg (clang++ on macOS/Linux). Not part of the Vita build.
//
//   hlsl2cg_host --src-dir DIR --list requests.tsv --out OUTDIR
//
// requests.tsv: one request per line, tab separated: ID, VS|PS, file, entry, defines (comma separated, may be empty).
// For each request writes OUTDIR/ID.cg (translated text) or OUTDIR/ID.err (error text), and OUTDIR/ID.meta
// (manifest as sorted-key compact JSON on line 1, then one "U<TAB>count<TAB>text" line per `unhandled` entry, sorted).
// Prints timing (translation only: sources are preloaded into memory) and memory figures on the last lines.
// tools/compare_hlsl2cg.py drives this program and the Python translator and compares the outputs.
#include <dirent.h>
#include <sys/resource.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <new>
#include <sstream>
#include <string>
#include <vector>
#include "hlsl2cg/hlsl2cg.h"

// ---- live heap accounting (peak per request)
static size_t g_cur = 0, g_peak = 0;
void* operator new(size_t n) {
    size_t* p = (size_t*)malloc(n + 16);
    if (!p) abort();
    p[0] = n;
    g_cur += n;
    if (g_cur > g_peak) g_peak = g_cur;
    return p + 2;
}
void operator delete(void* q) noexcept {
    if (!q) return;
    size_t* p = (size_t*)q - 2;
    g_cur -= p[0];
    free(p);
}
void operator delete(void* q, size_t) noexcept { operator delete(q); }

struct Src { std::string real, text; };
typedef std::map<std::string, Src> SrcMap;

static std::string lower(std::string s) {
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
    return s;
}
static bool read_file(const std::string& path, std::string* out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[65536];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}
static bool resolve(void* user, const std::string& name, const std::string&, std::string* id, std::string* text) {
    SrcMap* m = (SrcMap*)user;
    size_t p = name.find_last_of("/\\");
    SrcMap::iterator it = m->find(lower(p == std::string::npos ? name : name.substr(p + 1)));
    if (it == m->end()) return false;
    *id = it->second.real;
    *text = it->second.text;
    return true;
}

static std::string jstr(const std::string& s) {
    std::string r = "\"";
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '"' || s[i] == '\\') { r += '\\'; r += s[i]; }
        else r += s[i];
    }
    return r + "\"";
}
// json.dumps(manifest, sort_keys=True, separators=(',', ':')) of hlsl2cg.py
static std::string manifest_json(const hlsl2cg::Manifest& m, const hlsl2cg::Options& o) {
    using namespace hlsl2cg;
    std::string r = "{";
    r += "\"cgEntry\":" + jstr(o.cg_entry);
    if (o.stage == Stage::Pixel && m.has_color_targets) r += ",\"colorTargets\":" + std::to_string(m.color_targets);
    r += ",\"defines\":[";
    // python: sorted(set(defines), key=str.lower)
    std::vector<std::string> ds = o.defines;
    std::sort(ds.begin(), ds.end());
    ds.erase(std::unique(ds.begin(), ds.end()), ds.end());
    std::vector<std::string> dd;
    for (size_t i = 0; i < ds.size(); ++i) if (!ds[i].empty()) dd.push_back(ds[i]);
    std::stable_sort(dd.begin(), dd.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    for (size_t i = 0; i < dd.size(); ++i) r += (i ? "," : "") + jstr(dd[i]);
    r += "],\"entry\":" + jstr(o.entry);
    r += ",\"notes\":[],\"outputs\":[";
    for (size_t i = 0; i < m.outputs.size(); ++i) r += (i ? "," : "") + jstr(m.outputs[i]);
    r += "],\"samplers\":[";
    for (size_t i = 0; i < m.samplers.size(); ++i) {
        const Sampler& s = m.samplers[i];
        r += std::string(i ? "," : "") + "{\"d3dRegister\":" + (s.has_register ? jstr(s.d3d_register) : "null") +
             ",\"name\":" + jstr(s.name) + ",\"type\":" + jstr(s.type) + ",\"unit\":" + std::to_string(s.unit) + "}";
    }
    r += std::string("],\"stage\":") + (o.stage == Stage::Vertex ? "\"vs\"" : "\"ps\"") + ",\"uniforms\":[";
    for (size_t i = 0; i < m.uniforms.size(); ++i) {
        const Uniform& u = m.uniforms[i];
        r += i ? ",{" : "{";
        if (u.alias_of_c) r += "\"aliasOf\":\"c\",";
        if (u.has_array) r += "\"array\":" + jstr(u.array) + ",";
        r += std::string("\"d3dRegister\":") + (u.has_register ? std::to_string(u.d3d_register) : "null");
        if (u.has_members) {
            r += ",\"members\":[";
            for (size_t k = 0; k < u.members.size(); ++k)
                r += std::string(k ? "," : "") + "{\"d3dRegister\":" + jstr(u.members[k].d3d_register) + ",\"name\":" + jstr(u.members[k].name) + "}";
            r += "]";
        }
        r += ",\"name\":" + jstr(u.name) + std::string(",\"stage\":") + (u.vs ? "\"vs\"" : "null") + ",\"type\":" + jstr(u.type) + "}";
    }
    r += "]";
    if (m.uses_wpos) r += ",\"usesWpos\":true";
    r += ",\"vsInputs\":[";
    for (size_t i = 0; i < m.vs_inputs.size(); ++i) {
        const VsInput& v = m.vs_inputs[i];
        r += std::string(i ? "," : "") + "{\"cg\":" + jstr(v.cg) + ",\"index\":" + std::to_string(v.index) + ",\"name\":" + jstr(v.name) +
             ",\"type\":" + jstr(v.type) + ",\"usage\":" + jstr(v.usage) + "}";
    }
    r += "]}";
    return r;
}

int main(int argc, char** argv) {
    std::string src_dir, list, out;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--src-dir")) src_dir = argv[i + 1];
        else if (!strcmp(argv[i], "--list")) list = argv[i + 1];
        else if (!strcmp(argv[i], "--out")) out = argv[i + 1];
    }
    if (src_dir.empty() || list.empty() || out.empty()) {
        fprintf(stderr, "usage: hlsl2cg_host --src-dir DIR --list requests.tsv --out OUTDIR\n");
        return 2;
    }
    SrcMap sources;
    if (DIR* d = opendir(src_dir.c_str())) {
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            Src s;
            s.real = e->d_name;
            if (read_file(src_dir + "/" + s.real, &s.text)) sources[lower(s.real)] = s;
        }
        closedir(d);
    }
    std::ifstream in(list);
    std::string line;
    std::vector<double> times;
    std::vector<std::string> names;
    size_t peak_heap = 0, peak_name = 0, nok = 0, nfail = 0;
    size_t base = g_cur;
    while (std::getline(in, line)) {
        std::vector<std::string> f;
        size_t a = 0;
        for (;;) {
            size_t t = line.find('\t', a);
            f.push_back(line.substr(a, t == std::string::npos ? t : t - a));
            if (t == std::string::npos) break;
            a = t + 1;
        }
        if (f.size() < 4) continue;
        hlsl2cg::Options o;
        o.stage = f[1] == "VS" ? hlsl2cg::Stage::Vertex : hlsl2cg::Stage::Pixel;
        o.entry = f[3];
        if (f.size() > 4) {
            size_t b = 0;
            const std::string& ds = f[4];
            while (b <= ds.size() && !ds.empty()) {
                size_t c = ds.find(',', b);
                o.defines.push_back(ds.substr(b, c == std::string::npos ? c : c - b));
                if (c == std::string::npos) break;
                b = c + 1;
            }
        }
        hlsl2cg::Result* res = new hlsl2cg::Result();
        base = g_cur;
        g_peak = g_cur;
        auto t0 = std::chrono::steady_clock::now();
        hlsl2cg::translate(f[2], o, resolve, &sources, res);
        auto t1 = std::chrono::steady_clock::now();
        size_t heap = g_peak - base;
        if (heap > peak_heap) { peak_heap = heap; peak_name = times.size(); }
        times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
        names.push_back(f[0]);
        std::string base_path = out + "/" + f[0];
        if (res->ok) {
            nok++;
            std::ofstream(base_path + ".cg", std::ios::binary) << res->cg;
            std::string meta = manifest_json(res->manifest, o) + "\n";
            for (std::map<std::string, int>::const_iterator u = res->unhandled.begin(); u != res->unhandled.end(); ++u)
                meta += "U\t" + std::to_string(u->second) + "\t" + u->first + "\n";
            std::ofstream(base_path + ".meta", std::ios::binary) << meta;
        } else {
            nfail++;
            std::ofstream(base_path + ".err", std::ios::binary) << res->error;
        }
        delete res;
    }
    std::vector<double> s = times;
    std::sort(s.begin(), s.end());
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    size_t srcbytes = 0;
    for (SrcMap::iterator it = sources.begin(); it != sources.end(); ++it) srcbytes += it->second.text.size();
    printf("requests %zu, translated %zu, failed %zu\n", times.size(), nok, nfail);
    if (!s.empty()) {
        double sum = 0;
        for (size_t i = 0; i < s.size(); ++i) sum += s[i];
        printf("time per request (ms, translation only): min %.3f median %.3f mean %.3f p99 %.3f max %.3f (request %s)\n", s.front(),
               s[s.size() / 2], sum / s.size(), s[(size_t)(s.size() * 0.99)], s.back(),
               names[std::max_element(times.begin(), times.end()) - times.begin()].c_str());
    }
    printf("peak live heap during one translation: %.1f KiB (request %s; sources preloaded: %.1f KiB, not counted)\n", peak_heap / 1024.0,
           names.empty() ? "-" : names[peak_name].c_str(), srcbytes / 1024.0);
    printf("process peak RSS: %.1f MiB\n", ru.ru_maxrss / 1048576.0);
    return 0;
}
