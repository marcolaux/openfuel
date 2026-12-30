// Step 5 (Wave H2): PowerVR SGX543MP4+ TBDR `discard` vs opaque HSR fill-rate micro-benchmark.
//
// Every translated single-colour pixel program currently contains the synthetic `gAlphaTest` conditional `discard`:
//   `if (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;`
// On PowerVR SGX543MP4+ (TBDR), compiling `discard` (`texkill`) into a fragment program tags its ISP pass-type as
// punch-through, forcing ISP visibility feedback to wait on USSE execution rather than culling occluded fragments in
// hardware Hidden Surface Removal (HSR) before fragment shading runs.
//
// This probe compiles an otherwise-identical copy of the `VLight` game pixel shader WITHOUT `discard`, then renders
// 1, 8, 16, and 32 full-screen 960x544 layers (0.522..16.712 MPix/scene) into `kTargetMain` (960x544 U8U8U8U8 + S8D24
// depth, off-screen so 60 Hz VSync never clamps the measurement) in both front-to-back (occluded) and back-to-front
// depth order, synchronizing with `FinishTargetScenes()` (`sceGxmFinish`) to measure exact GPU microseconds/scene.
#pragma once

static void ProfileTbdrDiscard(Renderer* R)
{
    const Pair pairLit = Pick("tbdr_vlight", 2, 0, 0);
    if (!pairLit.ok || pairLit.sel.pass[0].psRequest < 0)
    {
        LOG("STEP 5 FAIL: tbdr_vlight technique lookup failed\n");
        g_fail = true;
        return;
    }

    const uint32_t psReq = static_cast<uint32_t>(pairLit.sel.pass[0].psRequest);
    int32_t psNoDiscard = -1;
    uint32_t noDiscBytes = 0, noDiscCompileUs = 0;
    const bool compiledOk = shaders::CompilePixelRequestWithoutDiscard(psReq, &psNoDiscard, &noDiscBytes, &noDiscCompileUs);
    shaders::ReleaseCompiler();
    if (!compiledOk || psNoDiscard < 0)
    {
        LOG("STEP 5 FAIL: CompilePixelRequestWithoutDiscard(req %u) failed\n", psReq);
        g_fail = true;
        return;
    }
    const shaders::ProgramInfo* shippedInfo = shaders::Program(static_cast<uint32_t>(pairLit.ps));
    LOG("TBDR DISCARD setup: req %u [%s] shipped_ps=%d (%u B GXP) nodiscard_ps=%d (%u B GXP, compile %u us)\n",
        psReq, shaders::Request(psReq)->key, pairLit.ps, shippedInfo ? shippedInfo->gxpBytes : 0u,
        psNoDiscard, noDiscBytes, noDiscCompileUs);

    // Full-screen quad in declaration 0 (`VertexND`, 36 B): camera at z = -4 looking +Z with yScale = 2 has frustum
    // half-extents (3.53 * z_eye/2, z_eye/2); at max z_eye = 6.3, halfW = 12, halfH = 7 covers 100% of 960x544.
    const Mesh fsQuad = MakeFlatQuadDecl0(12.0f, 7.0f, 1, 1);

    // 8x8 opaque texture (alpha = 255) and 8x8 50% checkerboard alpha texture (alpha = 0 / 255).
    uint32_t opaquePx[64], punchPx[64];
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            const bool odd = ((x + y) & 1) != 0;
            opaquePx[y * 8 + x] = odd ? 0xE0C080FFu : 0x80C0E0FFu;
            punchPx[y * 8 + x] = odd ? 0xE0C080FFu : 0x80C0E000u;
        }
    }
    const uint16_t texOpaque = MakeTexture(8, 8, opaquePx);
    const uint16_t texPunch50 = MakeTexture(8, 8, punchPx);
    if (!fsQuad.vb || texOpaque == kNoTextureSlot || texPunch50 == kNoTextureSlot)
    {
        LOG("STEP 5 FAIL: resource allocation for TBDR discard profile\n");
        g_fail = true;
        return;
    }

    ViewportRecord vr;
    vr.x = vr.y = 0;
    vr.w = 960;
    vr.h = 544;
    SetViewportRecord(0, vr);
    R->SetupViewport(0, 0.0f);

    const SceneInputs sceneIn = {{0.0f, 0.0f, -1.0f}, {0.6f, 0.5f, 0.4f}, {0.05f, 0.05f, 0.05f}, true, 0.15f, 2};

    struct Mode
    {
        const char* name;
        int ps;
        uint32_t flags;
        uint16_t diffSlot;
    };
    const uint32_t baseFlags = flag::kDefault & ~static_cast<uint32_t>(flag::kCullCCW);
    const Mode modes[4] = {
        {"opaque_no_discard", psNoDiscard, baseFlags | flag::kAlphaTestOff, texOpaque},
        {"discard_branch_off", pairLit.ps, baseFlags | flag::kAlphaTestOff, texOpaque},
        {"discard_active_keep", pairLit.ps, baseFlags | flag::kAlphaRef80, texOpaque},
        {"discard_active_50pct", pairLit.ps, baseFlags | flag::kAlphaRef80, texPunch50},
    };
    const int layerCounts[4] = {1, 8, 16, 32};
    const int kTimedScenes = 16;

    // Pre-warm fragment program variants before timing.
    const int fragVar = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, baseFlags);
    (void)shaders::GetFragmentProgram(static_cast<uint32_t>(psNoDiscard), static_cast<uint32_t>(pairLit.vs), fragVar);
    (void)shaders::GetFragmentProgram(static_cast<uint32_t>(pairLit.ps), static_cast<uint32_t>(pairLit.vs), fragVar);

    int drawErrs = 0;
    for (int order = 0; order < 2; ++order)
    {
        const bool frontToBack = (order == 0);
        for (int mi = 0; mi < 4; ++mi)
        {
            const Mode& m = modes[mi];
            uint64_t usByLayers[4] = {};
            for (int li = 0; li < 4; ++li)
            {
                const int layers = layerCounts[li];
                auto runOneScene = [&]() {
                    TargetSceneDesc sd;
                    sd.flags = 0;
                    sd.backgroundDepth = 1.0f;
                    sd.backgroundStencil = 0;
                    if (!BeginTargetScene(kTargetMain, sd))
                    {
                        ++drawErrs;
                        return;
                    }
                    SetScene(R, sceneIn);

                    gs::TextureBinding tb[2] = {
                        {"sDiffuse", m.diffSlot, gxm::SamplerState()},
                        {"sRadiosityMap", g_texRad, gxm::SamplerState()},
                    };
                    tb[0].state.minFilter = tb[0].state.magFilter = kFilterPoint;
                    tb[0].state.addrU = tb[0].state.addrV = kAddrRepeat;

                    gs::DrawRequest d;
                    d.vsProgram = pairLit.vs;
                    d.psProgram = m.ps;
                    d.decl = pairLit.decl;
                    d.fragmentVariant = fragVar;
                    d.packedFlags = m.flags;
                    d.geometry.stream[0] = fsQuad.vb;
                    d.geometry.indices = fsQuad.ib;
                    d.geometry.indexCount = fsQuad.indexCount;
                    d.textures = tb;
                    d.textureCount = 2;
                    d.defaultTexture2D = g_texWhite;
                    d.defaultTextureCube = g_texCube;

                    for (int l = 0; l < layers; ++l)
                    {
                        const int idx = frontToBack ? l : (layers - 1 - l);
                        Mat4 obj = Ident();
                        obj.m[14] = -1.5f + 0.08f * static_cast<float>(idx); // z_eye = 2.50 .. 4.98
                        R->SetObjectMatrix(obj);
                        const gs::DrawOutcome o = gs::Draw(d);
                        if (o.status != gs::DrawStatus::Ok)
                            ++drawErrs;
                    }
                    EndTargetScene();
                };

                // 2 warmup scenes + GPU finish, then kTimedScenes timed back-to-back scenes + GPU finish.
                runOneScene();
                runOneScene();
                FinishTargetScenes();

                const uint64_t t0 = sceKernelGetProcessTimeWide();
                for (int s = 0; s < kTimedScenes; ++s)
                    runOneScene();
                FinishTargetScenes();
                const uint64_t elapsedUs = sceKernelGetProcessTimeWide() - t0;
                usByLayers[li] = elapsedUs / static_cast<uint64_t>(kTimedScenes);
            }

            // Effective fill rate at 32 layers (32 * 960 * 544 = 16,711,680 submitted pixels).
            const double mpix32 = (32.0 * 960.0 * 544.0) / 1e6;
            const double mpixPerSec32 = usByLayers[3] > 0 ? (mpix32 * 1e6 / static_cast<double>(usByLayers[3])) : 0.0;
            LOG("GAMESHADER TBDR %-5s %-20s L1=%5llu us L8=%5llu us L16=%6llu us L32=%6llu us (L32/L1=%.2fx, %.1f MPix/s)\n",
                frontToBack ? "FTB" : "BTF", m.name,
                static_cast<unsigned long long>(usByLayers[0]),
                static_cast<unsigned long long>(usByLayers[1]),
                static_cast<unsigned long long>(usByLayers[2]),
                static_cast<unsigned long long>(usByLayers[3]),
                usByLayers[0] > 0 ? static_cast<double>(usByLayers[3]) / static_cast<double>(usByLayers[0]) : 0.0,
                mpixPerSec32);
        }
    }

    R->ReleaseTextureSlot(texOpaque);
    R->ReleaseTextureSlot(texPunch50);
    if (drawErrs)
    {
        LOG("STEP 5 FAIL: TBDR discard profile had %d draw error(s)\n", drawErrs);
        g_fail = true;
    }
    else
    {
        LOG("STEP 5 PASS: SGX543MP4+ TBDR discard HSR fill-rate profile complete\n");
    }
}
