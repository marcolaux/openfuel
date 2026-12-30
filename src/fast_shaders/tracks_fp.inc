R"cg(
// decal.phl ph_decal in one phase without a dependent read: wheel tracks. The light vectors come from the vertex program, in the
// space of the normal map. Its highlight has the power 0.9, here 1; the normal is not normalized.
uniform float4 gDSkyColor;
uniform float4 gDSunColor;
uniform sampler2D sDiffuse : TEXUNIT0;
uniform sampler2D sNormal : TEXUNIT1;
#ifdef bShadowMap
#ifdef FUEL_WIDE
uniform sampler2D sShadowSoft : TEXUNIT2;
#else
uniform sampler2D sShadowMap : TEXUNIT2;
#endif
#endif
struct FuelV
{
	float2 uv : TEXCOORD0;
	half4 col : TEXCOORD1; // colour * extinction * (1 - share of the black mark on tarmac), opacity
	half4 sun : TEXCOORD2; // eye . sun
	half4 sky : TEXCOORD3; // share of the black mark
	half3 eye : TEXCOORD4;
	half3 ins : TEXCOORD5;
#ifdef bShadowMap
	float4 st : TEXCOORD6; // place in the shadow map, depth, fading out with the distance
#endif
};
half4 main(FuelV i, uniform float4 gHDRSettings) : COLOR
{
	half4 d = (half4)tex2D(sDiffuse, i.uv);
#ifdef FUEL_FLAT
	// The port's own, for the tracks of other vehicles off tarmac: flat ground, no highlight, the sky's share of a straight line
#ifdef bShadowMap
#ifdef FUEL_WIDE
	half shadow = saturate(fuel_wide(sShadowSoft, i.st) + half(i.st.w));
#else
	half shadow = saturate(half(step(((float4)tex2D(sShadowMap, i.st.xy)).x, i.st.z)) + half(i.st.w));
#endif
	half sun = saturate(i.sun.z) * (shadow * 0.9h + 0.1h);
#else
	half sun = saturate(i.sun.z);
#endif
	half3 light = half3(gDSkyColor.rgb) * (i.sky.z * 0.45h + 0.55h) + half3(gDSunColor.rgb) * sun;
	half3 t = saturate((i.col.xyz * light + i.ins) * half(gHDRSettings.z));
	return half4(t * (1.85h - 0.85h * t), d.w * i.col.w);
#else
	half4 m = (half4)tex2D(sNormal, i.uv);
#ifdef bCompression
	half2 xy = m.wy * 2.0h - 1.0h;
	half3 n = half3(xy, sqrt(saturate(1.0h - dot(xy, xy))));
#else
	half3 n = m.xyz * 2.0h - 1.0h;
#endif
	half nl = dot(n, i.sun.xyz);
	half gloss = saturate(2.0h * nl * dot(n, i.eye) - i.sun.w) * 0.3h;
#ifdef bShadowMap
#ifdef FUEL_WIDE
	half shadow = saturate(fuel_wide(sShadowSoft, i.st) + half(i.st.w));
#else
	half shadow = saturate(half(step(((float4)tex2D(sShadowMap, i.st.xy)).x, i.st.z)) + half(i.st.w));
#endif
	half sun = saturate(nl) * (shadow * 0.9h + 0.1h) + gloss * shadow;
#else
	half sun = saturate(nl) + gloss;
#endif
	half k = saturate(dot(n, i.sky.xyz) * 0.5h + 0.5h);
	half sky = k * (1.71h - 0.81h * k) + 0.1h; // about sqrt(k) * 0.9 + 0.1
	half3 light = half3(gDSkyColor.rgb) * sky + half3(gDSunColor.rgb) * sun;
	half3 t = saturate((i.col.xyz * light + i.ins) * half(gHDRSettings.z));
	return half4(t * (1.85h - 0.85h * t), lerp(d.w, m.z, i.sky.w) * i.col.w);
#endif
}
)cg"
