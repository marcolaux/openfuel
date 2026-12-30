R"cg(
// ground.phl ph_base in one phase without a dependent read: three layers, sun, sky, car occlusion, shadow, tone curve.
// Left out: the light buffer (always black in the port). FUEL_WET: the sky in wet ground, a dependent read. FUEL_GLOSS: the
// specular term.
uniform float4 gDSkyColor;
uniform float4 gDSunColor;
uniform float3 gDSkyAmbient;
uniform sampler2D sBumpMap0 : TEXUNIT0;
uniform sampler2D sBumpMap1 : TEXUNIT1;
uniform sampler2D sBumpMap2 : TEXUNIT2;
#ifdef bShadowMap
#ifdef FUEL_WIDE
uniform sampler2D sShadowSoft : TEXUNIT3;
#else
uniform sampler2D sShadowMap : TEXUNIT3;
#endif
#endif
#ifndef bNoDecal
uniform sampler2D sDiffuse : TEXUNIT4;
#endif
#ifdef FUEL_WET
#ifdef FUEL_CUBE_STRIP // the emulator's form of the cube map (hlsl2cg)
uniform sampler2D sGlobalCube : TEXUNIT6;
#else
uniform samplerCUBE sGlobalCube : TEXUNIT6;
#endif
uniform float gGlobalWetness;
#endif
struct FuelV
{
	half4 col : TEXCOORD0; // colour * extinction * 2, fade
#ifdef FUEL_HEAD_NEAR
	float4 uv : TEXCOORD1; // and the headlights' relief (ground_vp.inc)
#else
	float2 uv : TEXCOORD1;
#endif
	half4 sun : TEXCOORD2; // tangent space, weight of layer 1
	half4 sky : TEXCOORD3; // tangent space, weight of layer 2
	half4 ins : TEXCOORD4; // in-scattering, occlusion
#ifdef bShadowMap
	float4 st : TEXCOORD5; // place in the shadow map, depth, light that shadow leaves
#ifdef FUEL_SOFT
	float4 st2 : TEXCOORD6;
	float4 st3 : TEXCOORD7;
#endif
#endif
#ifdef bOmni
	half3 omni : TEXCOORD8;
#endif
#ifndef bNoDecal
	float3 uv2 : TEXCOORD9; // decal, its strength
	half4 ext : COLOR0;     // extinction
#endif
#ifdef FUEL_GLOSS // never with FUEL_SOFT
	half gloss : TEXCOORD6; // specular term * extinction
#endif
#ifdef FUEL_WET
	half4 wet : COLOR1; // direction to the eye, strength
#endif
};
half4 main(FuelV i, uniform float4 gHDRSettings, uniform float4 gAlphaTest) : COLOR
{
	half4 a = (half4)tex2D(sBumpMap0, i.uv.xy);
	half4 b = (half4)tex2D(sBumpMap1, i.uv.xy);
	half4 c = (half4)tex2D(sBumpMap2, i.uv.xy);
#ifdef bCompression
	half4 n = lerp(lerp(a, b, i.sun.w), c, i.sky.w).xywz;
#else
	half4 n = lerp(lerp(a, b, i.sun.w), c, i.sky.w);
#endif
#ifndef bNoDecal
	half4 d = (half4)tex2D(sDiffuse, i.uv2.xy);
#ifdef FUEL_HEAD
	half3 ext = i.ext.xyz * 16.0h; // the headlights are in it (ground_vp.inc)
#elif defined(FUEL_EXT)
	half3 ext = i.ext.xyz * 2.0h; // ground_vp.inc
#else
	half3 ext = i.ext.xyz;
#endif
	half3 tx = lerp(i.col.xyz * n.w, d.xyz * ext, d.w * half(i.uv2.z));
#else
	half3 tx = i.col.xyz * n.w;
#endif
	n.xyz = n.xyz * 2.0h - 1.0h;
#ifdef bShadowMap
#ifdef FUEL_SOFT
	float4 m = float4(((float4)tex2D(sShadowMap, i.st2.xy)).x, ((float4)tex2D(sShadowMap, i.st2.zw)).x,
	                  ((float4)tex2D(sShadowMap, i.st3.xy)).x, ((float4)tex2D(sShadowMap, i.st3.zw)).x);
	// One by one: the hardware (not the emulator) gets a comparison of all four at once wrong, everything is lit then.
	half4 lit = half4(step(m.x, i.st.z), step(m.y, i.st.z), step(m.z, i.st.z), step(m.w, i.st.z));
	half2 f = half2(frac(i.st.xy));
	lit.xy = lerp(lit.xy, lit.zw, f.y);
	half shadow = saturate(lerp(lit.x, lit.y, f.x) * 0.9h + half(i.st.w));
#elif defined(FUEL_WIDE)
	half shadow = saturate(fuel_wide(sShadowSoft, i.st) * 0.9h + half(i.st.w));
#else
	half shadow = saturate(half(step(((float4)tex2D(sShadowMap, i.st.xy)).x, i.st.z)) * 0.9h + half(i.st.w));
#endif
#else
	half shadow = 1.0h;
#endif
	half occ = i.ins.w;
#ifdef bOmni
	half3 o = i.omni * 2.0h - 1.0h;
	o = saturate(1.0h - o * o);
	occ *= 1.0h - o.x * o.y * o.z;
#endif
	half sun = saturate(dot(n.xyz, i.sun.xyz));
	sun *= shadow;
	half sky = dot(n.xyz, i.sky.xyz) * 0.225h + 0.775h; // tangent of sqrt(x / 2 + 1 / 2) * 0.9 + 0.1 at 1
	half3 light = lerp(half3(gDSkyAmbient), half3(gDSkyColor.xyz), occ) * sky + half3(gDSunColor.xyz) * sun;
#ifdef FUEL_HEAD_NEAR
	light *= max(1.0h + dot(half2(n.x, n.z), half2(i.uv.zw)), 0.0h);
#endif
	half3 rgb = tx * light;
#ifdef FUEL_GLOSS
	rgb += half3(gDSunColor.xyz) * (i.gloss * shadow - i.gloss * 0.1h);
#endif
#ifdef FUEL_WET
	half3 toEye = i.wet.xyz * 2.0h - 1.0h;
	half3 up = normalize(n.xyz);
	half3 ref = up * (2.0h * dot(up, toEye)) - toEye;
#ifdef FUEL_CUBE_STRIP
	half3 mirror = fuel_cubeStrip(sGlobalCube, float3(ref.xy, -ref.z)).rgb;
#else
	half3 mirror = ((half4)texCUBE(sGlobalCube, half3(ref.xy, -ref.z))).rgb;
#endif
	rgb += (mirror - rgb) * (i.wet.w * half(gGlobalWetness) * 0.25h * occ);
#endif
	half3 t = saturate((rgb + i.ins.xyz) * half(gHDRSettings.z));
	half4 r = half4(t * (1.85h - 0.85h * t), i.col.w);
#ifndef FUEL_OPAQUE
	float fa = floor(saturate(float(r.w)) * 255.0f + 0.5f);
	if (gAlphaTest.z != 0.0f && !(fa > gAlphaTest.x)) discard;
#endif
	return r;
}
)cg"
