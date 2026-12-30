// Stage E1.4 picture verification phases for samples/backend_gameshader:
//   - skinned_mesh: Vertex1Blend_Z::GetMorphDecl() (decl 4, shaderId 5, selector 2 -> v3, kind 0).
//       Draws three spheres in one draw call with an identity object matrix:
//         * bone 0 (matid 0, slot 19 c[125..130]) translates left to (-1.35, -0.25, 0) -> (296, 306)
//         * bone 1 (matid 6, slot 19 c[131..136]) translates right to (+1.35, -0.25, 0) -> (664, 306)
//         * bone 2 (matid 12, slot 19 c[137..142] identity) + morph_d0 (0, +1.05, 0) in stream 1 with
//           slot 28 c[122].x = 1.0 shifts the third sphere up to (0, +1.05, 0) -> (480, 129)
//       Origin (480, 272) remains clear, proving both skinning and vertex morphing displaced the geometry.
//   - pixel_omni: VertexND_Z::GetDecl() (decl 0, shaderId 0, selector 0 -> v1, kind 3, lightCount 2).
//       Zeroes directional/ambient light in slot 14 so illumination comes strictly from SetLights:
//         * pass 0 (ph_base:bOmni#, gOmni0): red omni light at (-1.6, 0, -0.6), radius 1.4 -> (262, 272) domR
//         * pass 1 (ph_base_omni:bOmni#bOmni12#, gOmni1, additive): blue omni light at (+1.6, 0, -0.6),
//           radius 1.4 -> (698, 272) domB
//       Center (480, 272) is dark (outside both radii) and (480, 60) above the quad is clear.
#pragma once

static void WriteSkinBone(uint8_t* block19, int matid, float tx, float ty, float tz)
{
    // BlendMatPacket_Z (slot 19, c[125..250]): 6 vec4 per bone starting at c[125 + matid].
    // First 3 vec4 = transposed 4x3 position matrix (row translation in .w); next 3 vec4 = 3x3 rotation.
    const uint32_t base = 0x10u + (uint32_t)matid * 16u;
    SetBlockVec(block19, base + 0x00u, 1.0f, 0.0f, 0.0f, tx);
    SetBlockVec(block19, base + 0x10u, 0.0f, 1.0f, 0.0f, ty);
    SetBlockVec(block19, base + 0x20u, 0.0f, 0.0f, 1.0f, tz);
    SetBlockVec(block19, base + 0x30u, 1.0f, 0.0f, 0.0f, 0.0f);
    SetBlockVec(block19, base + 0x40u, 0.0f, 1.0f, 0.0f, 0.0f);
    SetBlockVec(block19, base + 0x50u, 0.0f, 0.0f, 1.0f, 0.0f);
}

static void AppendSkinnedMorphSphere(uint8_t* s0, float* d0, uint16_t* ix, uint32_t vBase, uint32_t iBase,
                                     float radius, int seg, int rings, uint8_t matid, float mx, float my, float mz)
{
    // Declaration 4 (Vertex1Blend_Z::GetMorphDecl()):
    //   stream 0 (32 B): pos F3 @0, tan D3DCOLOR @12, normal D3DCOLOR @16, uv SHORT2N @20, matid UBYTE4 @24, blend F1 @28
    //   stream 1 (12 B): morph_d0 F3 @0
    const float one = 1.0f;
    for (int r = 0; r <= rings; ++r)
        for (int s = 0; s <= seg; ++s)
        {
            const float th = 3.14159265f * (float)r / (float)rings;
            const float ph = 6.28318531f * (float)s / (float)seg;
            const float n[3] = {sinf(th) * cosf(ph), cosf(th), sinf(th) * sinf(ph)};
            const float p[3] = {n[0] * radius, n[1] * radius, n[2] * radius};
            const uint32_t vi = vBase + (uint32_t)(r * (seg + 1) + s);
            uint8_t* dst = s0 + (size_t)vi * 32u;
            memcpy(dst + 0, p, 12);
            const uint8_t tan[4] = {255, 128, 128, 255}; // raw D3DCOLOR (B, G, R, A)
            memcpy(dst + 12, tan, 4);
            const uint8_t nb[4] = {
                (uint8_t)lroundf((n[2] * 0.5f + 0.5f) * 255.0f),
                (uint8_t)lroundf((n[1] * 0.5f + 0.5f) * 255.0f),
                (uint8_t)lroundf((n[0] * 0.5f + 0.5f) * 255.0f),
                255,
            };
            memcpy(dst + 16, nb, 4);
            const int16_t uv[2] = {0, 0};
            memcpy(dst + 20, uv, 4);
            const uint8_t mid[4] = {matid, 0, 0, 0};
            memcpy(dst + 24, mid, 4);
            memcpy(dst + 28, &one, 4);
            d0[vi * 3u + 0u] = mx;
            d0[vi * 3u + 1u] = my;
            d0[vi * 3u + 2u] = mz;
        }
    uint32_t k = iBase;
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < seg; ++s)
        {
            const uint16_t a = (uint16_t)(vBase + (uint32_t)(r * (seg + 1) + s));
            const uint16_t b = (uint16_t)(a + 1u);
            const uint16_t c = (uint16_t)(a + (uint32_t)(seg + 1));
            const uint16_t d = (uint16_t)(c + 1u);
            ix[k++] = a; ix[k++] = c; ix[k++] = b;
            ix[k++] = b; ix[k++] = c; ix[k++] = d;
        }
}

static Mesh MakeFlatQuadDecl0(float halfW, float halfH, int nx, int ny)
{
    // Declaration 0 (VertexND_Z::GetDecl(), 36 B): subdivided flat quad at z = 0 facing -Z (normal = 0, 0, -1).
    Mesh m;
    const uint32_t nv = (uint32_t)((nx + 1) * (ny + 1));
    m.indexCount = (uint32_t)(nx * ny * 6);
    m.vb = ArenaAlloc(nv * 36u);
    m.ib = ArenaAlloc(m.indexCount * 2u);
    if (!m.vb || !m.ib)
        return Mesh();
    uint8_t* v = (uint8_t*)m.vb;
    for (int iy = 0; iy <= ny; ++iy)
        for (int ix = 0; ix <= nx; ++ix)
        {
            const float u = (float)ix / (float)nx;
            const float t = (float)iy / (float)ny;
            const float p[3] = {(u * 2.0f - 1.0f) * halfW, (1.0f - t * 2.0f) * halfH, 0.0f};
            const float uv[2] = {u, t};
            uint8_t* d = v + (size_t)(iy * (nx + 1) + ix) * 36u;
            memcpy(d + 0, p, 12);
            const uint8_t tan[4] = {128, 128, 255, 255}; // tangent (1, 0, 0) in D3DCOLOR (B, G, R, A)
            memcpy(d + 12, tan, 4);
            const uint8_t nb[4] = {0, 128, 128, 255};    // normal (0, 0, -1) in D3DCOLOR (B, G, R, A)
            memcpy(d + 16, nb, 4);
            memcpy(d + 20, uv, 8);
            memcpy(d + 28, uv, 8);
        }
    gs::SwapD3dColorElements(0, 0, m.vb, nv);
    uint16_t* idx = (uint16_t*)m.ib;
    uint32_t k = 0;
    for (int iy = 0; iy < ny; ++iy)
        for (int ix = 0; ix < nx; ++ix)
        {
            const uint16_t a = (uint16_t)(iy * (nx + 1) + ix);
            const uint16_t b = (uint16_t)(a + 1u);
            const uint16_t c = (uint16_t)(a + (uint32_t)(nx + 1));
            const uint16_t d = (uint16_t)(c + 1u);
            idx[k++] = a; idx[k++] = c; idx[k++] = b;
            idx[k++] = b; idx[k++] = c; idx[k++] = d;
        }
    return m;
}

static void RunSkinAndOmniPhases(Renderer* R)
{
    // ---- Phase: skinned_mesh (skinning slot 19 + morph slot 28 in one Vertex1Blend_Z::GetMorphDecl() draw) ----
    {
        const Pair pairSkin = Pick("skin_morph", 2, 5, 0);
        const int seg = 32, rings = 20;
        const uint32_t nvPer = (uint32_t)((seg + 1) * (rings + 1));
        const uint32_t niPer = (uint32_t)(seg * rings * 6);
        const uint32_t nvAll = nvPer * 3u;
        const uint32_t niAll = niPer * 3u;

        uint8_t* s0 = (uint8_t*)ArenaAlloc(nvAll * 32u);
        float* d0 = (float*)ArenaAlloc(nvAll * 12u);
        uint8_t* dZero = (uint8_t*)ArenaAlloc(nvAll * 12u);
        uint16_t* ib = (uint16_t*)ArenaAlloc(niAll * 2u);
        if (!pairSkin.ok || !s0 || !d0 || !dZero || !ib)
        {
            LOG("FAIL skinned_mesh: setup (ok=%d s0=%p d0=%p dZero=%p ib=%p)\n", (int)pairSkin.ok, (void*)s0, (void*)d0, (void*)dZero, (void*)ib);
            g_fail = true;
        }
        else
        {
            AppendSkinnedMorphSphere(s0, d0, ib, 0u * nvPer, 0u * niPer, 0.65f, seg, rings, 0, 0.0f, 0.0f, 0.0f);
            AppendSkinnedMorphSphere(s0, d0, ib, 1u * nvPer, 1u * niPer, 0.65f, seg, rings, 6, 0.0f, 0.0f, 0.0f);
            AppendSkinnedMorphSphere(s0, d0, ib, 2u * nvPer, 2u * niPer, 0.65f, seg, rings, 12, 0.0f, 1.05f, 0.0f);
            gs::SwapD3dColorElements(4, 0, s0, nvAll);

            const Probe pSkin[4] = {
                {296, 306, "lit", "skinned_mesh: bone 0 sphere displaced left is lit"},
                {664, 306, "lit", "skinned_mesh: bone 1 sphere displaced right is lit"},
                {480, 129, "lit", "skinned_mesh: bone 2 + morph_d0 sphere displaced up is lit"},
                {480, 272, "clear", "skinned_mesh: un-skinned/un-morphed origin is clear"},
            };
            for (const Probe& pr : pSkin)
                LOG("GAMESHADER PROBE skinned_mesh %d %d %s %s\n", pr.x, pr.y, pr.want, pr.label);

            SceneInputs in = {{0.0f, 0.0f, -1.0f}, {0.4f, 0.4f, 0.4f}, {0.0f, 0.0f, 0.0f}, false, 0.1f, 0};
            int errs = 0;
            gs::DrawOutcome last;
            for (int f = 0; f < 150; ++f)
            {
                BeginFrameScene(R);
                SetScene(R, in);
                R->SetLights(nullptr);
                uint8_t* skin = (uint8_t*)R->AcquireStateBlock(19);
                memset(skin + 0x10, 0, 126u * 16u);
                WriteSkinBone(skin, 0, -1.35f, -0.25f, 0.0f);
                WriteSkinBone(skin, 6, 1.35f, -0.25f, 0.0f);
                WriteSkinBone(skin, 12, 0.0f, 0.0f, 0.0f);
                uint8_t* morph = (uint8_t*)R->AcquireStateBlock(28);
                SetBlockVec(morph, 0x10u, 1.0f, 0.0f, 0.0f, 0.0f);

                gs::DrawRequest d;
                d.vsProgram = pairSkin.vs;
                d.psProgram = pairSkin.ps;
                d.decl = pairSkin.decl;
                d.fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, flag::kDefault);
                d.packedFlags = flag::kDefault & ~flag::kCullCCW;
                d.geometry.stream[0] = s0;
                d.geometry.stream[1] = d0;
                d.geometry.stream[2] = dZero;
                d.geometry.stream[3] = dZero;
                d.geometry.stream[4] = dZero;
                d.geometry.indices = ib;
                d.geometry.indexCount = niAll;
                d.defaultTexture2D = g_texWhite;
                d.defaultTextureCube = g_texCube;
                last = gs::Draw(d);
                if (last.status != gs::DrawStatus::Ok)
                    ++errs;
                Frame(R);
                if (f == 60)
                    LOG("GAMESHADER SHOW skinned_mesh\n");
            }
            LOG("GAMESHADER PHASE skinned_mesh: %s (unmapped %u nodata %u unbound %u), draw errors %d\n",
                gs::StatusName(last.status), last.unmappedUniforms, last.noDataUniforms, last.unboundSamplers, errs);
            if (errs)
                g_fail = true;
        }
    }

    // ---- Phase: pixel_omni (per-pixel omni lighting via SetLights: pass 0 gOmni0 red, pass 1 gOmni1 blue) ----
    {
        gs::PassKey k;
        k.variantSelector = 0; // remaps to v1: no radiosity required
        k.rendererMaskA = 0;
        k.shaderId = 0;
        k.kind = 3;
        k.lightCount = 2; // pass 0 = ph_base:bOmni# (gOmni0), pass 1 = ph_base_omni:bOmni#bOmni12# (gOmni1, gOmni2)
        gs::Selection sel;
        const bool selOk = gs::SelectTechnique(k, &sel) && sel.passCount >= 2 &&
                           sel.pass[0].vsProgram >= 0 && sel.pass[0].psProgram >= 0 &&
                           sel.pass[1].vsProgram >= 0 && sel.pass[1].psProgram >= 0;
        LOG("PAIR pixel_omni: variant %u passes %d decl %d p0=(vs %d [%s], ps %d [%s]) p1=(vs %d [%s], ps %d [%s])\n",
            (unsigned)sel.variant, sel.passCount, sel.decl,
            sel.pass[0].vsProgram, sel.pass[0].vsProgram >= 0 ? ProgKey(sel.pass[0].vsProgram) : "-",
            sel.pass[0].psProgram, sel.pass[0].psProgram >= 0 ? ProgKey(sel.pass[0].psProgram) : "-",
            sel.pass[1].vsProgram, sel.pass[1].vsProgram >= 0 ? ProgKey(sel.pass[1].vsProgram) : "-",
            sel.pass[1].psProgram, sel.pass[1].psProgram >= 0 ? ProgKey(sel.pass[1].psProgram) : "-");

        const Mesh quad = MakeFlatQuadDecl0(2.5f, 1.2f, 24, 12);
        if (!selOk || !quad.vb)
        {
            LOG("FAIL pixel_omni: setup (selOk=%d vb=%p)\n", (int)selOk, quad.vb);
            g_fail = true;
        }
        else
        {
            // Synthetic 32-bit engine lightSet matching GxmRenderer::SetLights (0x0084F1C0) and PackOmniLight (0x0084F240).
            static uint8_t lightSet[0x3090] __attribute__((aligned(16)));
            static uint8_t lightObj[2][0x60] __attribute__((aligned(16)));
            static uint8_t lightHolder[2][0x70] __attribute__((aligned(16)));
            static uint8_t lightData[2][0x140] __attribute__((aligned(16)));
            memset(lightSet, 0, sizeof(lightSet));
            memset(lightObj, 0, sizeof(lightObj));
            memset(lightHolder, 0, sizeof(lightHolder));
            memset(lightData, 0, sizeof(lightData));

            const float radius = 1.4f;
            const float invR = 1.0f / radius;
            // vh_base / vh_base_omni pass object-local i.position (z = 0, normal = (0, 0, -1)) in TexSpace.pos, so
            // omni positions sit at z = -0.6 in front of the z = 0 quad face.
            const float pos[2][3] = {{-1.6f, 0.0f, -0.6f}, {1.6f, 0.0f, -0.6f}};
            const float col[2][3] = {{1.5f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.5f}};
            const float dir[3] = {0.0f, 0.0f, 1.0f};
            const float startDistSqr = 0.0f;
            const float invRangeSqr = 1.0f / (radius * radius);
            const float coneScale = 0.0f;
            const float coneBias = 0.0f; // omnidirectional: saturate(1 - (dot * 0 + 0)) == 1

            for (int i = 0; i < 2; ++i)
            {
                // 0x00690700 -> 0x00690D30: transposed world-to-local unit-sphere matrix ((p - pos) / radius).
                const float worldToLocalT[16] = {
                    invR, 0.0f, 0.0f, -pos[i][0] * invR,
                    0.0f, invR, 0.0f, -pos[i][1] * invR,
                    0.0f, 0.0f, invR, -pos[i][2] * invR,
                    0.0f, 0.0f, 0.0f, 1.0f,
                };
                const float projTexT[16] = {
                    0.0f, 0.0f, 0.0f, 0.5f,
                    0.0f, 0.0f, 0.0f, 0.5f,
                    0.0f, 0.0f, 0.0f, 0.5f,
                    0.0f, 0.0f, 0.0f, 1.0f,
                };
                memcpy(lightObj[i] + 0x10, pos[i], 12);
                memcpy(lightObj[i] + 0x20, dir, 12);
                memcpy(lightObj[i] + 0x38, &startDistSqr, 4);
                memcpy(lightObj[i] + 0x3C, &invRangeSqr, 4);
                memcpy(lightObj[i] + 0x40, &coneScale, 4);
                memcpy(lightObj[i] + 0x44, &coneBias, 4);
                const uint32_t holderPtr = (uint32_t)(uintptr_t)lightHolder[i];
                const uint32_t dataPtr = (uint32_t)(uintptr_t)lightData[i];
                memcpy(lightObj[i] + 0x4C, &holderPtr, 4);
                memcpy(lightHolder[i] + 0x60, &dataPtr, 4);
                memcpy(lightData[i] + 0x6C, projTexT, 64);     // OMNI_PROJMATTEX: constant UV (0.5, 0.5, 0.5, 1.0)
                memcpy(lightData[i] + 0xAC, worldToLocalT, 64); // OMNI_WORLDTOLOCAL
                memcpy(lightData[i] + 0xFC, col[i], 12);
                const uint32_t lp = (uint32_t)(uintptr_t)lightObj[i];
                memcpy(lightSet + 0x3078 + 4 * i, &lp, 4);
            }
            const int32_t lightCount = 2;
            memcpy(lightSet + 0x3070, &lightCount, 4);

            const Probe pOmni[4] = {
                {262, 272, "domR", "pixel_omni: gOmni0 red light on left"},
                {698, 272, "domB", "pixel_omni: gOmni1 blue light on right"},
                {480, 272, "dark", "pixel_omni: center outside both omni radii is dark"},
                {480, 60, "clear", "pixel_omni: outside quad is clear"},
            };
            for (const Probe& pr : pOmni)
                LOG("GAMESHADER PROBE pixel_omni %d %d %s %s\n", pr.x, pr.y, pr.want, pr.label);

            SceneInputs in = {{0.0f, 0.0f, -1.0f}, {0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 0.0f}, false, 0.0f, 6};
            Mat4 objAt4 = Ident();
            objAt4.m[14] = 4.0f;
            const uint32_t flags0 = flag::kDefault & ~flag::kCullCCW;
            const uint32_t flags1 = (flags0 | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
            const gs::TextureBinding omniTb[1] = {{"sRadiosityMap", g_texRad, gxm::SamplerState()}};
            int errs = 0;
            gs::DrawOutcome last0, last1;
            for (int f = 0; f < 150; ++f)
            {
                BeginFrameScene(R);
                SetScene(R, in);
                // Camera at origin (0, 0, 0), quad at z = +4.0 so world and camera-relative coordinates coincide.
                R->SetViewMatrix(Ident());
                R->SetObjectMatrix(objAt4);
                // Zero directional/ambient light in slot 14 so only gOmni0 / gOmni1 illuminate the quad,
                // keeping +0x1C = 1.0f because slot 14 +0x1C scales gMaterial.Emissive.w (opacity).
                uint8_t* dl = (uint8_t*)R->AcquireStateBlock(14);
                memset(dl + 0x10, 0, 7u * 16u);
                SetBlockVec(dl, 0x10, 0.0f, 0.0f, 0.0f, 1.0f);
                R->SetLights(reinterpret_cast<const EngineObject*>(lightSet));

                gs::DrawRequest d;
                d.vsProgram = sel.pass[0].vsProgram;
                d.psProgram = sel.pass[0].psProgram;
                d.decl = sel.decl;
                d.fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, flags0);
                d.packedFlags = flags0;
                d.geometry.stream[0] = quad.vb;
                d.geometry.indices = quad.ib;
                d.geometry.indexCount = quad.indexCount;
                d.textures = omniTb;
                d.textureCount = 1;
                d.defaultTexture2D = g_texWhite;
                d.defaultTextureCube = g_texCube;
                last0 = gs::Draw(d);
                if (last0.status != gs::DrawStatus::Ok)
                    ++errs;

                d.vsProgram = sel.pass[1].vsProgram;
                d.psProgram = sel.pass[1].psProgram;
                d.fragmentVariant = FragmentVariantIndex(true, BlendMode::SrcAlphaOne, flags1);
                d.packedFlags = flags1;
                last1 = gs::Draw(d);
                if (last1.status != gs::DrawStatus::Ok)
                    ++errs;

                Frame(R);
                if (f == 60)
                    LOG("GAMESHADER SHOW pixel_omni\n");
            }
            R->SetLights(nullptr);
            LOG("GAMESHADER PHASE pixel_omni: p0 %s (unmapped %u nodata %u unbound %u), p1 %s (unmapped %u nodata %u unbound %u), draw errors %d\n",
                gs::StatusName(last0.status), last0.unmappedUniforms, last0.noDataUniforms, last0.unboundSamplers,
                gs::StatusName(last1.status), last1.unmappedUniforms, last1.noDataUniforms, last1.unboundSamplers, errs);
            if (errs)
                g_fail = true;
        }
    }
}
