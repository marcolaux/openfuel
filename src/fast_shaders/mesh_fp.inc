R"cg(
// scat_mesh.phl ph_base in one phase without a dependent read. The light vectors come from the vertex program, in the space
// of the normal map. Left out: the light buffer (always black in the port).
struct PixelMat { float4 Diffuse; float4 Emissive; float4 Specular; float4 Params; float4 FallOff; };
struct DLight { float4 Dir; float4 Color; float4 Ambient; };
uniform PixelMat gMaterial;
uniform DLight gDLight;
uniform float4 gDSkyColor;
uniform float4 gDSunColor;
uniform float3 gDSkyAmbient;
uniform sampler2D sDiffuse : TEXUNIT0;
#ifdef bSpecular
uniform sampler2D sSpecular : TEXUNIT1;
#endif
#ifdef bShadowMap
#ifdef FUEL_WIDE
uniform sampler2D sShadowSoft : TEXUNIT2;
#else
uniform sampler2D sShadowMap : TEXUNIT2;
#endif
#endif
#ifdef bNormal
uniform sampler2D sNormal : TEXUNIT3;
#define NORMAL_TEX(uv) ((half4)tex2D(sNormal, uv))
#define PER_PIXEL
#endif
#ifdef bNormalLocal
uniform sampler2D sNormalLocal : TEXUNIT3;
#define NORMAL_TEX(uv) ((half4)tex2D(sNormalLocal, uv))
#define PER_PIXEL
#endif
#if defined(bAddNormalLocal) && defined(bBroken) && defined(bCubemap) && !defined(PER_PIXEL)
uniform sampler2D sAddNormalLocal : TEXUNIT3; // of the damaged parts, in object space
#define BROKEN_NORMAL
#endif
#ifdef bOcclusion
uniform sampler2D sOcclusion : TEXUNIT4;
#endif
#ifdef bDirt
uniform sampler2D sDirt : TEXUNIT5;
#endif
#ifdef bCubemap
#ifdef FUEL_CUBE_STRIP // the emulator's form of the cube map (hlsl2cg)
uniform sampler2D sGlobalCube : TEXUNIT6;
#else
uniform samplerCUBE sGlobalCube : TEXUNIT6;
#endif
uniform float4x3 gLocalToWorldNormalMatrix;
uniform float3 gDSkyDir;
#endif
#ifdef bColoured
uniform float4 gGouraudDefault;
#endif
// Paint on the ground near the lamps: its triangles are metres long, so the cone is worked out per pixel (head_vp.inc).
#if defined(FUEL_HEAD_NEAR) && !defined(bCubemap) && !defined(bBroken) && !defined(FUEL_SOFT)
#define FUEL_HEAD_PIXEL
#endif
struct FuelV
{
	float2 uv : TEXCOORD0;
	half4 ext : TEXCOORD1; // extinction, damage
	half4 ins : TEXCOORD2; // in-scattering, dirtiness
#if defined(bCubemap)
	half3 w0 : TEXCOORD3; // the space of the normal map in the world, or the normal alone
#ifdef PER_PIXEL
	half3 w1 : TEXCOORD4;
	half3 w2 : TEXCOORD5;
#endif
	half4 eye : TEXCOORD9; // in the world; eye . sun
#elif defined(PER_PIXEL)
	half4 sun : TEXCOORD3; // in the space of the normal map; eye . sun
	half3 sky : TEXCOORD4;
	half3 eye : TEXCOORD5;
#else
	half4 dots : TEXCOORD3; // normal . sun, normal . sky, normal . eye, eye . sun
#endif
#ifdef bShadowMap
	float4 st : TEXCOORD6; // place in the shadow map, depth, fade
#endif
#ifdef bOmni
	half3 omni : TEXCOORD7;
#endif
#ifdef bBroken
	float4 uvb : TEXCOORD8; // the whole and the damaged half of the texture
#endif
#ifdef FUEL_SOFT // not with bCubemap or bBroken
	float4 st2 : TEXCOORD8;
	float4 st3 : TEXCOORD9;
#endif
#ifdef FUEL_HEAD_PIXEL
	float4 beam : TEXCOORD8; // from the point to the lamp in metres; the same along the beam's axis, scaled for the cone
	half3 lamp : TEXCOORD9; // extinction times the lamps' light over the night's, without the cone
#endif
};
half4 main(FuelV i, uniform float4 gHDRSettings, uniform float4 gAlphaTest) : COLOR
{
#ifdef bBroken
	half4 dif = lerp((half4)tex2D(sDiffuse, i.uvb.xy), (half4)tex2D(sDiffuse, i.uvb.zw), i.ext.w);
	half gloss = 1.0h - i.ext.w * 0.5h;
#else
	half4 dif = (half4)tex2D(sDiffuse, i.uv);
	half gloss = 1.0h;
#endif
#ifdef bColoured
	dif.rgb = lerp(half3(gGouraudDefault.rgb), dif.rgb, dif.a);
	dif.a = 1.0h;
#endif
#ifdef bDirt
	half4 dirt = (half4)tex2D(sDirt, i.uv);
	half dirty = saturate((dirt.a - 1.0h + i.ins.w) * 6.667h);
	dif.rgb = lerp(dif.rgb, dirt.rgb, dirty);
	gloss *= 1.0h - dirty;
#endif
	half occ = 1.0h;
#ifdef bOcclusion
	occ = ((half4)tex2D(sOcclusion, i.uv)).x;
	gloss *= occ;
#endif
#ifdef bOmni
	half3 o = i.omni * 2.0h - 1.0h;
	o = saturate(1.0h - o * o);
	occ *= 1.0h - o.x * o.y * o.z;
#endif
	occ *= half(gDLight.Ambient.w);
#ifdef PER_PIXEL
#ifdef bBroken
	half4 nt = lerp(NORMAL_TEX(i.uvb.xy), NORMAL_TEX(i.uvb.zw), i.ext.w) * 2.0h - 1.0h;
#else
	half4 nt = NORMAL_TEX(i.uv) * 2.0h - 1.0h;
#endif
#if defined(bNormal) && defined(bCompression)
	half3 n = half3(nt.wy, sqrt(saturate(1.0h - dot(nt.wy, nt.wy))));
#elif defined(bCompression)
	half3 n = nt.xyw;
#else
	half3 n = nt.xyz;
#endif
#endif
#if defined(bCubemap)
#ifdef PER_PIXEL
	half3 nw = n.x * i.w0 + n.y * i.w1 + n.z * i.w2;
#else
	half3 nw = i.w0;
#ifdef BROKEN_NORMAL
#ifdef bCompression
	half3 nb = ((half4)tex2D(sAddNormalLocal, i.uv)).xyw * 2.0h - 1.0h;
#else
	half3 nb = ((half4)tex2D(sAddNormalLocal, i.uv)).xyz * 2.0h - 1.0h;
#endif
	nw = lerp(nw, half3(mul(float3(nb), (float3x3)gLocalToWorldNormalMatrix)), i.ext.w);
#endif
#endif
	half nl = dot(nw, half3(mul(gDLight.Dir.xyz, (float3x3)gLocalToWorldNormalMatrix)));
	half nk = dot(nw, half3(mul(gDSkyDir, (float3x3)gLocalToWorldNormalMatrix)));
	half ne = dot(nw, i.eye.xyz), es = i.eye.w;
#elif defined(PER_PIXEL)
	half nl = dot(n, i.sun.xyz), nk = dot(n, i.sky), ne = dot(n, i.eye), es = i.sun.w;
#else
	half nl = i.dots.x, nk = i.dots.y, ne = i.dots.z, es = i.dots.w;
#endif
#ifdef bShadowMap
#ifdef FUEL_SOFT
	float4 m = float4(((float4)tex2D(sShadowMap, i.st2.xy)).x, ((float4)tex2D(sShadowMap, i.st2.zw)).x,
	                  ((float4)tex2D(sShadowMap, i.st3.xy)).x, ((float4)tex2D(sShadowMap, i.st3.zw)).x);
	// One by one, as in ground_fp.inc
	half4 tap = half4(step(m.x, i.st.z), step(m.y, i.st.z), step(m.z, i.st.z), step(m.w, i.st.z));
	half2 f = half2(frac(i.st.xy));
	tap.xy = lerp(tap.xy, tap.zw, f.y);
	half shadow = saturate(lerp(tap.x, tap.y, f.x) + half(i.st.w));
#elif defined(FUEL_WIDE)
	half shadow = saturate(fuel_wide(sShadowSoft, i.st) + half(i.st.w));
#else
	half shadow = saturate(half(step(((float4)tex2D(sShadowMap, i.st.xy)).x, i.st.z)) + half(i.st.w));
#endif
	half sun = saturate(nl) * (shadow * (1.0h - occ * 0.1h) + occ * 0.1h);
	gloss *= shadow * 0.5h + 0.5h;
#else
	half shadow = 1.0h;
	half sun = saturate(nl);
#endif
	half3 spec = half3(gMaterial.Specular.rgb) * gloss;
#ifdef bSpecular
	half4 sp = (half4)tex2D(sSpecular, i.uv);
	spec *= sp.rgb;
	half power = sp.a * half(gMaterial.Specular.w);
#else
	half power = half(gMaterial.Specular.w);
#endif
	// The normal is not normalized: above 1 the power runs away and leaves bright dots.
	half s = pow(clamp(2.0h * ne * nl - es, 0.01h, 1.0h), power) * shadow;
	half k = saturate(nk * 0.5h + 0.5h);
	half kr = k * (1.9h - 0.9h * k); // about sqrt(k)
	half3 light = lerp(half3(gDSkyAmbient), half3(gDSkyColor.rgb), occ) * (kr * 0.9h + 0.1h) + half3(gDSunColor.rgb) * sun;
#ifdef bCubemap
	half fr = 1.0h - saturate(ne);
	half fr2 = fr * fr;
	fr = lerp(half(gMaterial.FallOff.x), half(gMaterial.FallOff.y), fr2 * fr2 * fr);
	fr = saturate(fr * dot(spec, half3(2.0h, 2.0h, 2.0h))) * (shadow * 0.33h + 0.67h);
	half3 ref = 2.0h * ne * nw - i.eye.xyz;
#ifdef FUEL_CUBE_STRIP
	half3 cube = fuel_cubeStrip(sGlobalCube, float3(ref.xy, -ref.z)).rgb;
#else
	half3 cube = ((half4)texCUBE(sGlobalCube, half3(ref.xy, -ref.z))).rgb;
#endif
	half3 lit = lerp(dif.rgb * light, kr * (cube + s * spec * half3(gDSunColor.rgb)), fr);
#else
	half3 lit = dif.rgb * (half3(gMaterial.Emissive.rgb * gMaterial.Diffuse.a) + half3(gMaterial.Diffuse.rgb) * light) +
	            s * spec * half3(gDSunColor.rgb);
#endif
	half alpha = dif.a * half(gMaterial.Emissive.a);
	half3 ext = i.ext.xyz;
#ifdef FUEL_HEAD_PIXEL
	ext += i.lamp * saturate(half(i.beam.w * rsqrt(dot(i.beam.xyz, i.beam.xyz))) - 2.7321h);
#endif
	half3 c = lit * ext + i.ins.xyz;
#ifdef FUEL_PREMULTIPLIED
	// Toned first and blended afterwards, a colour above 1 is cut before the blend mixes it with what lies below: bright
	// paint on the ground lost its red first and turned white.
	c *= saturate(alpha);
#endif
	half3 t = saturate(c * half(gHDRSettings.z));
	half4 r = half4(t * (1.85h - 0.85h * t), alpha);
#ifndef FUEL_OPAQUE
	float fa = floor(saturate(float(r.w)) * 255.0f + 0.5f);
	if (gAlphaTest.z != 0.0f && !(fa > gAlphaTest.x)) discard;
#endif
	return r;
}
)cg"
