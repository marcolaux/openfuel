// hlsl2cg - FUEL HLSL (D3D9 shader model 3) -> Cg source for SceShaccCg. C++17 port of tools/hlsl2cg.py.
//
// Portable: standard library only, no exceptions, no RTTI, no iostream, no regex, no global mutable state.
// Output text is byte-identical to the Python reference (tests/hlsl2cg_host.cpp + tools/compare_hlsl2cg.py).
// Mapping between the Python functions and this code: docs/TRANSLATOR.md.
#pragma once
#include <map>
#include <string>
#include <vector>

namespace hlsl2cg {

enum class Stage { Vertex, Pixel };

// Resolves a source file. `name` is the file as written in the request or in an #include "name"; `from` is the id of the
// including file ("" for the request's main file). On success fill `id` (any stable string; the text after the last '/',
// '\\' or ':' is used as the file's display name) and `text` (raw bytes, CR/LF/CRLF line ends all accepted) and return
// true. The case-insensitive lookup that Python's find_file does (including file's own directory first) belongs here.
typedef bool (*ResolveFn)(void* user, const std::string& name, const std::string& from, std::string* id, std::string* text);

struct Options {
    std::string entry;                       // entry point function name
    Stage stage = Stage::Vertex;
    std::vector<std::string> defines;        // variant description; `_PC` is always defined in addition
    std::string wpos_bias = "0.5";           // spelled into the text as given (Python formats the float with %s)
    std::string cg_entry = "main";           // name of the generated wrapper
    // Pixel stage: tex2D(S, uv) of these samplers becomes a fetch with the mip bias of the uniform float
    // kLodBiasPrefix + S. Not in the Python reference; empty leaves the text as it is there.
    std::vector<std::string> lod_bias_samplers;
    // Pixel stage: these cube samplers become sampler2D, a strip of the six faces from top to bottom without filtering
    // across their edges. Faces of cube_strip_size texels. Not in the Python reference either.
    std::vector<std::string> cube_strip_samplers;
    int cube_strip_size = 128;
    bool keep_half = false; // experimental (Wave H4 C3): keep half/halfN types in pixel shader body
};

constexpr const char* kLodBiasPrefix = "fuelLodBias_";

// Cg text of `float4 fuel_cubeStrip(sampler2D s, float3 direction)`, which reads such a strip.
std::string CubeStripFunction(int faceTexels);

struct Sampler { std::string name, type; int unit = 0; bool has_register = false; std::string d3d_register; };
struct UniformMember { std::string name, d3d_register; };
struct Uniform {
    std::string name, type;
    bool vs = false;                         // declared register(vs, cN)
    bool has_register = false; int d3d_register = 0;
    bool has_array = false; std::string array;
    bool has_members = false; std::vector<UniformMember> members;
    bool alias_of_c = false;
};
struct VsInput { std::string name, usage; int index = 0; std::string type, cg; };

struct Manifest {                            // the JSON manifest of hlsl2cg.py
    std::vector<Sampler> samplers;
    std::vector<Uniform> uniforms;
    std::vector<VsInput> vs_inputs;
    std::vector<std::string> outputs;
    bool uses_wpos = false;
    bool has_color_targets = false; int color_targets = 0;   // pixel stage only
};

struct Result {
    bool ok = false;
    std::string cg;                          // translated source (starts with the 2-line header)
    std::string error;                       // when !ok (Python: TranslateError text)
    Manifest manifest;
    std::map<std::string, int> unhandled;    // Python's Translation.unhandled: constructs without a clean equivalent
};

// Translate `file` (resolved through `resolve`) for `opt`. Returns result.ok.
bool translate(const std::string& file, const Options& opt, ResolveFn resolve, void* user, Result* result);

}  // namespace hlsl2cg
