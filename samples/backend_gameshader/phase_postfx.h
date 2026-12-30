// Phase 14 (Stage E1.1): postfx — exercises the 0x008562C0 & 0x00878280 post-processing & pass-kind transition
// driver, GPU scene-copy blits (T03 -> T04 / T05 -> T11 -> T01), gSampleOffsetWeight kernels, and real translated
// fx.phl / fx_blur.phl shaders in a 100% queued frame with 0 "RunQueues: ending the open scene" lines.
//
// Included by samples/backend_gameshader/main.cpp and called at the end of Pictures(Renderer*).
#pragma once

#include "fuelgx/gxm_postfx.h"

static void PhasePostFx(Renderer* R)
{
    static uint8_t pfDiffuseBmp[0x30] __attribute__((aligned(16)));
    static uint8_t pfRadBmp[0x30] __attribute__((aligned(16)));
    static uint8_t pfDiffusePx[4 * 4 * 4] __attribute__((aligned(16)));
    static uint8_t pfRadPx[4 * 4 * 4] __attribute__((aligned(16)));
    for (int i = 0; i < 16; ++i)
    {
        pfDiffusePx[i * 4 + 0] = 0xFF; pfDiffusePx[i * 4 + 1] = 0xFF; pfDiffusePx[i * 4 + 2] = 0xFF; pfDiffusePx[i * 4 + 3] = 0xFF;
        pfRadPx[i * 4 + 0] = 0x80; pfRadPx[i * 4 + 1] = 0x80; pfRadPx[i * 4 + 2] = 0x80; pfRadPx[i * 4 + 3] = 0xFF;
    }
    auto initBmp = [](uint8_t* rec, uint32_t hash, const void* px) {
        memset(rec, 0, 0x30);
        const uint32_t addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(px));
        const int16_t slot = -1;
        const uint16_t kind = 0;
        const int32_t w = 4, h = 4, sz = 4 * 4 * 4;
        memcpy(rec + 0x04, &hash, 4);
        memcpy(rec + 0x0C, &addr, 4);
        memcpy(rec + 0x10, &slot, 2);
        memcpy(rec + 0x12, &kind, 2);
        memcpy(rec + 0x14, &w, 4);
        memcpy(rec + 0x18, &h, 4);
        memcpy(rec + 0x1C, &sz, 4);
        rec[0x20] = 4;  // linear filter flag
        rec[0x29] = 0;  // 1 mip level
        rec[0x2C] = 12; // A8R8G8B8
    };
    initBmp(pfDiffuseBmp, 0x33333333u, pfDiffusePx);
    initBmp(pfRadBmp, 0x44444444u, pfRadPx);
    SetEngineHandleResolver([](uint32_t h) -> void* {
        if (h == 1u) return pfDiffuseBmp;
        if (h == 2u) return pfRadBmp;
        return nullptr;
    });

    static uint8_t matRed[0xC0] __attribute__((aligned(16)));
    static uint8_t matWhite[0xC0] __attribute__((aligned(16)));
    static uint8_t matGreen[0xC0] __attribute__((aligned(16)));
    auto initMat = [](uint8_t* m, float r, float g, float b) {
        memset(m, 0, 0xC0);
        const float col[3] = {r, g, b};
        const float one = 1.0f;
        const uint16_t bits = 1;
        const uint32_t hDiff = 1u, hRad = 2u;
        memcpy(m + 0x0C, col, 12); // diffuse
        memcpy(m + 0x18, &one, 4); // fade
        memcpy(m + 0x1C, col, 12); // emissive (flat bright disc out to silhouette)
        memcpy(m + 0x2C, &one, 4);
        memcpy(m + 0x40, &one, 4);
        memcpy(m + 0x44, &bits, 2);
        memcpy(m + 0x9C, &hDiff, 4);
        memcpy(m + 0xA4, &hRad, 4);
    };
    initMat(matRed, 0.5f, 0.0f, 0.0f);
    initMat(matWhite, 0.5f, 0.5f, 0.5f);
    initMat(matGreen, 0.0f, 0.5f, 0.0f);

    const int seg = 48, rings = 32;
    const int nv = (seg + 1) * (rings + 1);
    const uint32_t indexCount = static_cast<uint32_t>(seg * rings * 6);
    VertexBuffer* vbCenter = R->CreateVertexBuffer(static_cast<uint32_t>(nv) * 36u, BufferPoolManaged | BufferWriteOnly);
    VertexBuffer* vbSide = R->CreateVertexBuffer(static_cast<uint32_t>(nv) * 36u, BufferPoolManaged | BufferWriteOnly);
    IndexBuffer* ib = R->CreateIndexBuffer(indexCount, BufferPoolManaged | BufferWriteOnly);
    if (!vbCenter || !vbSide || !ib)
    {
        LOG("FAIL postfx: buffer creation\n");
        g_fail = true;
        return;
    }
    {
        void* vc = gxm::LockVertexBuffer(vbCenter, 0, 0, 0);
        void* vs = gxm::LockVertexBuffer(vbSide, 0, 0, 0);
        void* ip = gxm::LockIndexBuffer(ib, 0, 0, 0);
        std::vector<uint16_t> tmpIdx(indexCount);
        if (vc && ip)
            FillSphereRaw(vc, static_cast<uint16_t*>(ip), 0.75f, seg, rings);
        if (vs)
            FillSphereRaw(vs, tmpIdx.data(), 0.55f, seg, rings);
        if (vc) gxm::UnlockVertexBuffer(vbCenter);
        if (vs) gxm::UnlockVertexBuffer(vbSide);
        if (ip) gxm::UnlockIndexBuffer(ib);
    }

    EngineMesh meshCenter;
    meshCenter.stream0 = vbCenter;
    meshCenter.indices = ib;
    meshCenter.primType = PrimitiveTriangleList;
    meshCenter.shaderId = 0;
    meshCenter.numVertices = static_cast<uint32_t>(nv);
    meshCenter.primCount = indexCount / 3u;
    meshCenter.stride = 36;

    EngineMesh meshSide = meshCenter;
    meshSide.stream0 = vbSide;

    static uint8_t quadLayoutSentinel[0x20] = {};

    Mat4 proj;
    memset(&proj, 0, sizeof(proj));
    const float aspect = 960.0f / 544.0f, zn = 1.0f, zf = 100.0f;
    proj.m[5] = 2.0f;
    proj.m[0] = 2.0f / aspect;
    proj.m[10] = zf / (zf - zn);
    proj.m[11] = 1.0f;
    proj.m[14] = -zn * zf / (zf - zn);
    Mat4 view = Ident();
    view.m[14] = -4.0f;
    Mat4 objLeft = Ident();
    objLeft.m[12] = -2.2f;
    Mat4 objCenter = Ident();
    Mat4 objRight = Ident();
    objRight.m[12] = 2.2f;

    // 13 probes covering all four quadrants of the 960x544 output:
    //   Q1 (0..480,   0..272): raw GPU scene copy T03 -> T04 (kTargetScreenCopy)
    //   Q2 (480..960, 0..272): downsampled scene copy T03 -> T05 (kTargetShrunkCopy)
    //   Q3 (0..480,   272..544): fx.phl separable Gaussian bloom (ph_hdrbloominit + ph_hdrbloom H/V, gSampleOffsetWeight)
    //   Q4 (480..960, 272..544): fx.phl ph_tonemapping composite with slot-32 gTintLerp (blue tint) + bloom
    const Probe pPostFx[13] = {
        {90, 136, "red", "postfx: Q1 T04 scene copy left sphere is red"},
        {240, 136, "white", "postfx: Q1 T04 scene copy centre sphere is white"},
        {390, 136, "green", "postfx: Q1 T04 scene copy right sphere is green"},
        {296, 136, "dark", "postfx: Q1 T04 outside centre sphere is dark (no bloom)"},
        {570, 136, "red", "postfx: Q2 T05 shrunk copy left sphere is red"},
        {720, 136, "white", "postfx: Q2 T05 shrunk copy centre sphere is white"},
        {870, 136, "green", "postfx: Q2 T05 shrunk copy right sphere is green"},
        {240, 408, "white", "postfx: Q3 T11 bloom centre core is white"},
        {296, 408, "lit", "postfx: Q3 T11 Gaussian bloom halo spreads outside sphere edge"},
        {240, 312, "dark", "postfx: Q3 T11 far outside bloom core stays dark"},
        {720, 408, "blue", "postfx: Q4 ph_tonemapping slot-32 tint turns white sphere blue"},
        {870, 408, "bluish", "postfx: Q4 ph_tonemapping slot-32 tint turns green sphere blue"},
        {720, 312, "dark", "postfx: Q4 ph_tonemapping background stays dark"},
    };
    for (const Probe& pr : pPostFx)
        LOG("GAMESHADER PROBE postfx %d %d %s %s\n", pr.x, pr.y, pr.want, pr.label);

    // Configure RunQueues 0x008562C0 post-FX routing and reset counters.
    postfx::ResetStats();
    postfx::Config pfCfg;
    pfCfg.sceneCopyEnabled = true;
    pfCfg.bloomEnabled = true;
    pfCfg.toneMappingEnabled = true;
    pfCfg.motionBlurEnabled = false;
    pfCfg.motionBlurDecay = 0.95f;
    postfx::SetConfig(pfCfg);

    // One-shot verification of fx.phl#ph_lumlogavg (0x2C), fx.phl#ph_lumavg (0x2D), and fx_blur.phl#ph_motionblur
    // (0x31, 0x00878280) with zero unmapped/no-data uniforms and zero unbound samplers.
    int extraFxErrs = 0;
    {
        postfx::WriteDefaultThreadViewport(R);
        gs::DrawOutcome oLog, oAvg, oMb;
        gxm::SetPostFxDownsampleKernel(960, 544);
        postfx::FxPassDesc pLog;
        pLog.fxKind = 0x2C;
        pLog.dst = kTargetBloomB;
        pLog.samplerSlot[1] = TargetTextureSlot(kTargetMain);
        pLog.samplerLinear[1] = false;
        if (!postfx::RunFxPass(pLog, &oLog) || oLog.unmappedUniforms || oLog.noDataUniforms || oLog.unboundSamplers)
            ++extraFxErrs;

        gxm::SetPostFxDownsampleKernel(480, 272);
        postfx::FxPassDesc pAvg;
        pAvg.fxKind = 0x2D;
        pAvg.dst = kTargetBloomA;
        pAvg.samplerSlot[0] = TargetTextureSlot(kTargetBloomB);
        pAvg.samplerLinear[0] = false;
        if (!postfx::RunFxPass(pAvg, &oAvg) || oAvg.unmappedUniforms || oAvg.noDataUniforms || oAvg.unboundSamplers)
            ++extraFxErrs;

        gxm::SetPostFxMotionBlurKernel(0.95f);
        postfx::FxPassDesc pMb;
        pMb.fxKind = 0x31;
        pMb.dst = kTargetBloomB;
        pMb.samplerSlot[0] = TargetTextureSlot(kTargetShrunkCopy);
        pMb.samplerLinear[0] = true;
        if (!postfx::RunFxPass(pMb, &oMb) || oMb.unmappedUniforms || oMb.noDataUniforms || oMb.unboundSamplers)
            ++extraFxErrs;

        LOG("postfx fx smoke: lumlogavg=%s(u=%u n=%u s=%u) lumavg=%s(u=%u n=%u s=%u) motionblur=%s(u=%u n=%u s=%u)\n",
            gs::StatusName(oLog.status), oLog.unmappedUniforms, oLog.noDataUniforms, oLog.unboundSamplers,
            gs::StatusName(oAvg.status), oAvg.unmappedUniforms, oAvg.noDataUniforms, oAvg.unboundSamplers,
            gs::StatusName(oMb.status), oMb.unmappedUniforms, oMb.noDataUniforms, oMb.unboundSamplers);
    }

    struct PostFxCbCtx
    {
        int errs = 0;
        gs::DrawOutcome lastTone;
    } cbCtx;

    QueueCallbacks cb;
    cb.user = &cbCtx;
    cb.draw = [](const QueueDrawInfo& info, void* user) -> bool {
        PostFxCbCtx* c = static_cast<PostFxCbCtx*>(user);
        if (info.marker)
            return true;
        const void* meshPtr = reinterpret_cast<const void*>(static_cast<uintptr_t>(info.item->mesh()));
        if (meshPtr == quadLayoutSentinel)
        {
            // Runs inside the already-open kTargetBackBuffer scene right after RunQueues' kind 0x17 composite.
            if (!postfx::CopyTargetRect(kTargetScreenCopy, kTargetBackBuffer, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 1.0f, 1.0f, true, true))
                ++c->errs;
            if (!postfx::CopyTargetRect(kTargetShrunkCopy, kTargetBackBuffer, 480.0f, 0.0f, 960.0f, 272.0f,
                                        0.0f, 0.0f, 1.0f, 1.0f, true, true))
                ++c->errs;
            if (!postfx::CopyTargetRect(kTargetBloomA, kTargetBackBuffer, 0.0f, 272.0f, 480.0f, 544.0f,
                                        0.0f, 0.0f, 1.0f, 1.0f, true, true))
                ++c->errs;

            postfx::FxPassDesc toneQ4;
            toneQ4.fxKind = 0x2A;
            toneQ4.dst = kTargetBackBuffer;
            toneQ4.dstX = 480.0f;
            toneQ4.dstY = 272.0f;
            toneQ4.dstW = 480.0f;
            toneQ4.dstH = 272.0f;
            toneQ4.samplerSlot[0] = TargetTextureSlot(kTargetScreenCopy);
            toneQ4.samplerSlot[1] = kNoTextureSlot; // 1x1 white adapted luminance (1.0)
            toneQ4.samplerSlot[2] = TargetTextureSlot(kTargetBloomA);
            toneQ4.samplerLinear[0] = true;
            toneQ4.samplerLinear[1] = false;
            toneQ4.samplerLinear[2] = true;
            toneQ4.keepDstSceneOpen = true;
            if (!postfx::RunFxPass(toneQ4, &c->lastTone))
                ++c->errs;
            return true;
        }
        gs::DrawOutcome o;
        if (!gs::DrawQueuedItem(info, &o))
            ++c->errs;
        return true;
    };
    SetQueueCallbacks(cb);

    ViewportRecord fullVp;
    fullVp.x = fullVp.y = 0;
    fullVp.w = 960;
    fullVp.h = 544;
    SetViewportRecord(0, fullVp);

    const Vec4f black = {0.0f, 0.0f, 0.0f, 1.0f};
    for (int f = 0; f < 150; ++f)
    {
        R->SetupViewport(0, 1.0f / 60.0f);
        // Deferred clear -> replayed onto kTargetMain (T03) by RunQueues.
        R->Clear(0, 0, 960, 544, &black, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);

        // Slot 32 (ThreadViewportConstant_Z) uniforms for ph_hdrbloominit and ph_tonemapping:
        // Fake HDR = 4.0 (> 1.0, as in 0x00665F40's 2.0f) so 8-bit U8U8U8U8 white sphere exceeds bloom bias while
        // black background stays at 0; blue tint via gTintLerp = (0.1, 0.2, 1.0, 0.95).
        postfx::WriteDefaultThreadViewport(R);
        if (uint8_t* blk32 = static_cast<uint8_t*>(R->AcquireStateBlock(32)))
        {
            SetBlockVec(blk32, 0x20, 0.1f, 0.2f, 1.0f, 1000.0f); // gBlueShift (.w high -> disabled on bright cores)
            SetBlockVec(blk32, 0x30, 1.5f, 0.4f, 2.0f, 0.0f);    // gBloom (lumScale, bias, scale, star)
            SetBlockVec(blk32, 0x40, 0.02f, 0.3f, 0.0f, 4.0f);   // gHDRSettings (dtime, screenLum, 0, fakeHDR)
            SetBlockVec(blk32, 0x50, 0.1f, 0.2f, 1.0f, 0.95f);   // gTintLerp (strong blue tint)
        }

        R->SetProjectionMatrix(proj);
        R->SetViewMatrix(view);
        uint8_t* light = static_cast<uint8_t*>(R->AcquireStateBlock(14));
        memset(light + 0x10, 0, 7 * 16);
        SetBlockVec(light, 0x10, 1, 1, 1, 1);
        SetBlockVec(light, 0x20, 0, 0, -1, 0);
        SetBlockVec(light, 0x30, 0.1f, 0.1f, 0.1f, 1);
        SetBlockVec(light, 0x40, 1, 1, 1, 1);
        uint8_t* fog = static_cast<uint8_t*>(R->AcquireStateBlock(15));
        memset(fog + 0x10, 0, 32);
        SetBlockVec(fog, 0x10, 0, 0, 0, 1.0f);

        SetDefaultBitmap(reinterpret_cast<EngineBitmap*>(pfRadBmp));

        // 3 queued 3D EngineMesh spheres drawn into kTargetMain (T03) with shared S8D24 depth.
        auto queueSphere = [&](const Mat4& obj, const uint8_t* mat, const EngineMesh* m, float depthKey) {
            R->SetObjectMatrix(obj);
            R->SetMaterial(reinterpret_cast<const EngineMaterial*>(mat));
            QueueItem& q = CurrentQueueItem();
            q.setKind(1);
            q.setSort(0, 0, 0);
            q.setVariant(2);
            q.setRenderFlags(flag::kDefault & ~flag::kCullCCW);
            q.setDepthKey(depthKey);
            q.setTargetDescriptor(0);
            R->EnqueueDrawItem(m, 0);
        };
        queueSphere(objLeft, matRed, &meshSide, 1.0f);
        queueSphere(objCenter, matWhite, &meshCenter, 2.0f);
        queueSphere(objRight, matGreen, &meshSide, 3.0f);

        // Pass-kind markers (0x0E stencil setup/reset, 0x10 screen copy T03 -> T04/T05, 0x17 bloom + tone-map).
        {
            QueueItem& q = CurrentQueueItem();
            q.setSort(0, 0, 0);
            q.setDepthKey(0.0f);
            q.setTargetDescriptor(0);
            q.setKind(0x0E);
            R->EnqueueDrawItem(MarkerMesh(), 0);
            q.setKind(0x10);
            R->EnqueueDrawItem(MarkerMesh(), 0);
            q.setKind(0x17);
            R->EnqueueDrawItem(MarkerMesh(), 0);
        }

        // Post-composite UI callback item (sortA = 3): runs inside open kTargetBackBuffer after kind 0x17.
        {
            QueueItem& q = CurrentQueueItem();
            q.setKind(0);
            q.setSort(3, 0, 0);
            q.setDepthKey(0.0f);
            q.setTargetDescriptor(0);
            R->EnqueueDrawItem(quadLayoutSentinel, 0);
        }

        R->RenderAndPresent(1.0f / 60.0f);
        R->Virtual5();
        if (f == 60)
            LOG("GAMESHADER SHOW postfx\n");
    }

    const postfx::Stats& st = postfx::GetStats();
    LOG("GAMESHADER PHASE postfx: tone %s (unmapped %u nodata %u unbound %u), copies %u fx %u sc10 %u sc15 %u stencil %u/%u, errs %d extra %d\n",
        gs::StatusName(cbCtx.lastTone.status), cbCtx.lastTone.unmappedUniforms, cbCtx.lastTone.noDataUniforms,
        cbCtx.lastTone.unboundSamplers, (unsigned)st.copyCount, (unsigned)st.fxPassCount, (unsigned)st.screenCopyOk10,
        (unsigned)st.screenCopyOk15, (unsigned)st.stencilEnters, (unsigned)st.stencilLeaves, cbCtx.errs, extraFxErrs);
    if (cbCtx.errs || extraFxErrs || st.copyCount == 0 || st.fxPassCount == 0 || st.screenCopyOk10 == 0 ||
        st.stencilEnters == 0 || st.stencilLeaves == 0 || cbCtx.lastTone.unmappedUniforms != 0 ||
        cbCtx.lastTone.noDataUniforms != 0 || cbCtx.lastTone.unboundSamplers != 0)
    {
        LOG("FAIL postfx phase checks\n");
        g_fail = true;
    }

    // Restore clean state before Coverage().
    SetQueueCallbacks(QueueCallbacks());
    postfx::SetConfig(postfx::Config());
    int16_t sDiff = -1, sRad = -1;
    memcpy(&sDiff, pfDiffuseBmp + 0x10, 2);
    memcpy(&sRad, pfRadBmp + 0x10, 2);
    if (sDiff >= 0) R->ReleaseTextureSlot(static_cast<uint32_t>(sDiff));
    if (sRad >= 0) R->ReleaseTextureSlot(static_cast<uint32_t>(sRad));
    R->DestroyVertexBuffer(vbCenter);
    R->DestroyVertexBuffer(vbSide);
    R->DestroyIndexBuffer(ib);
    SetDefaultBitmap(nullptr);
    SetEngineHandleResolver(nullptr);
    R->SetupViewport(0, 0.0f);
    R->Virtual5();
}
