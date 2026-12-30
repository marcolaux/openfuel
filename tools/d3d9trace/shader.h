// D3D9 shader bytecode: constant table (CTAB), used constants and a vertex shader interpreter.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace d3dt {

using Vec4 = std::array<double, 4>;

struct NamedConstant {
    std::string name;  // struct members are flattened: gMaterial.Diffuse, gShadowMatrices.Slices[1].Mat
    char set = 'c';    // b, i, c or s, as in D3DXREGISTER_SET order
    unsigned reg = 0, count = 0;
};

struct RegisterSemantic {
    unsigned reg, usage, index, mask;
};

struct SourceName {
    std::string file, entry;
    std::vector<std::string> defines; // every define set that compiles to this bytecode
};

struct Shader {
    bool vertex = false;
    std::string id;
    std::vector<uint32_t> code;
    std::string assembly;
    std::vector<NamedConstant> constants;     // from CTAB, structs flattened
    std::vector<NamedConstant> named;         // constants to report: `constants`, or VS_Const.h names of the used registers
    std::vector<std::pair<unsigned, std::string>> samplers;
    std::vector<RegisterSemantic> inputs, outputs;
    std::vector<bool> used;                   // float constant registers the code reads
    bool relative = false;                    // uses a0-relative constants
    std::map<unsigned, Vec4> defs;
    std::vector<SourceName> source;
    bool written = false;

    void Parse();
    std::string SourceText() const; // "file:entry [defines]"
    const char* File() const { return source.empty() ? "" : source[0].file.c_str(); }
    const char* Entry() const { return source.empty() ? "" : source[0].entry.c_str(); }
};

// Names of the engine's shared vertex constants (VS_Const.h), restricted to registers `used`.
std::vector<NamedConstant> EngineVertexConstants(const Shader& shader);

class VertexInterpreter {
public:
    VertexInterpreter(const Shader& shader, const float (*constants)[4]);
    // in: 16 input registers, out: 12 output registers. Returns false on an unsupported instruction.
    bool Run(const Vec4* in, Vec4* out);
    const std::string& Error() const { return error_; }

private:
    struct Ins {
        unsigned op, control, first, count; // operand token range in code
        bool predicated;
        int jump = -1; // matching else/endif/endloop/loop start
    };
    double Src(size_t& tok, Vec4& out);
    const Shader& shader_;
    std::vector<Vec4> consts_;
    std::vector<Ins> ins_;
    std::map<unsigned, std::array<int, 4>> ints_;
    std::map<unsigned, bool> bools_;
    Vec4 temp_[32], addr_{}, pred_{};
    const Vec4* in_ = nullptr;
    Vec4* outRegs_ = nullptr;
    int loopReg_ = 0;
    std::string error_;
};

uint64_t Fnv1a(const void* data, size_t size);

} // namespace d3dt
