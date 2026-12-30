// Mesh draw path: bind a vertex / fragment program, apply the stored render state, upload the uniforms of the state
// blocks (UploadUniformsForDraw) and draw one indexed mesh. The vertex layout and the programs are the caller's; the
// uniform side is the register layout of layout.h (vertex parameter "c", fragment fields by name). The first user is
// the self-test in gxm_draw3d_selftest.cpp; the engine-side entry (EnqueueDrawItem and the mesh virtuals) is not
// written. Conventions and results: docs/BACKEND.md.
#include <string.h>

#include "gxm_internal.h"

namespace fuelgx
{
namespace gxm
{

bool CreateMeshProgram(SceGxmShaderPatcher* patcher, const SceGxmProgram* vs, const SceGxmProgram* fs,
                       const MeshAttribute* attrs, uint32_t attrCount, uint32_t vertexStride, const SceGxmBlendInfo* blend,
                       MeshProgram& out)
{
    out = MeshProgram();
    if (!patcher || !vs || !fs || !attrs || attrCount == 0 || attrCount > 16)
        return false;
    out.vs = vs;
    out.fs = fs;
    int r = sceGxmShaderPatcherRegisterProgram(patcher, vs, &out.vid);
    if (r >= 0)
        r = sceGxmShaderPatcherRegisterProgram(patcher, fs, &out.fid);
    if (r < 0)
    {
        FUELGX_LOG("FAIL RegisterProgram(mesh) -> 0x%08X\n", (unsigned)r);
        DestroyMeshProgram(patcher, out);
        return false;
    }
    SceGxmVertexAttribute at[16];
    memset(at, 0, sizeof(at));
    for (uint32_t i = 0; i < attrCount; ++i)
    {
        const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(vs, attrs[i].name);
        if (!p)
        {
            FUELGX_LOG("FAIL mesh program: vertex attribute \"%s\" not in the program\n", attrs[i].name);
            DestroyMeshProgram(patcher, out);
            return false;
        }
        at[i].streamIndex = 0;
        at[i].offset = (uint16_t)attrs[i].offset;
        at[i].format = (uint8_t)attrs[i].format;
        at[i].componentCount = attrs[i].componentCount;
        at[i].regIndex = (uint16_t)sceGxmProgramParameterGetResourceIndex(p);
    }
    SceGxmVertexStream st;
    st.stride = (uint16_t)vertexStride;
    st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    r = sceGxmShaderPatcherCreateVertexProgram(patcher, out.vid, at, attrCount, &st, 1, &out.vp);
    if (r >= 0)
        r = sceGxmShaderPatcherCreateFragmentProgram(patcher, out.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     SCE_GXM_MULTISAMPLE_NONE, blend, vs, &out.fp);
    if (r < 0)
    {
        FUELGX_LOG("FAIL Create{Vertex,Fragment}Program(mesh) -> 0x%08X\n", (unsigned)r);
        DestroyMeshProgram(patcher, out);
        return false;
    }
    return true;
}

void DestroyMeshProgram(SceGxmShaderPatcher* patcher, MeshProgram& p)
{
    if (patcher)
    {
        if (p.fp) sceGxmShaderPatcherReleaseFragmentProgram(patcher, p.fp);
        if (p.vp) sceGxmShaderPatcherReleaseVertexProgram(patcher, p.vp);
        if (p.fid) sceGxmShaderPatcherUnregisterProgram(patcher, p.fid);
        if (p.vid) sceGxmShaderPatcherUnregisterProgram(patcher, p.vid);
    }
    p = MeshProgram();
}

bool DrawMeshIndexed(SceGxmContext* ctx, const MeshProgram& program, const void* vertices, const void* indices,
                     uint32_t indexCount, SceGxmPrimitiveType primitive, uint32_t packedFlags)
{
    if (!ctx || !program.vp || !program.fp || !vertices || !indices || indexCount == 0)
        return false;
    ApplyRenderFlags(ctx, packedFlags, ClipYFlipped());
    sceGxmSetVertexProgram(ctx, program.vp);
    sceGxmSetFragmentProgram(ctx, program.fp);
    // The default uniform buffers are reserved against the programs bound just above.
    const bool uploaded = UploadUniformsForDraw(ctx, program.vs, program.fs, packedFlags);
    sceGxmSetVertexStream(ctx, 0, vertices);
    const int r = sceGxmDraw(ctx, primitive, SCE_GXM_INDEX_FORMAT_U16, indices, indexCount);
    if (r < 0)
    {
        FUELGX_LOG("FAIL DrawMeshIndexed: sceGxmDraw -> 0x%08X\n", (unsigned)r);
        return false;
    }
    return uploaded;
}

} // namespace gxm
} // namespace fuelgx
