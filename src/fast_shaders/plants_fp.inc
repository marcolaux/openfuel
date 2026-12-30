R"cg(
// ground_rotshape.phl ph_base in one phase without a dependent read: trees, bushes and grass, light, haze and tone curve.
// Left out: the light buffer (always black in the port), eight of the nine shadow reads.
uniform sampler2D sDiffuse : TEXUNIT0;
#ifdef bShadowMap
#ifdef FUEL_WIDE
uniform sampler2D sShadowSoft : TEXUNIT1;
#else
uniform sampler2D sShadowMap : TEXUNIT1;
#endif
#endif
struct FuelV
{
	float2 uv : TEXCOORD0;
	half4 sun : TEXCOORD1; // colour * extinction * (sun + sky), fade
	half3 ins : TEXCOORD2;
#ifdef bShadowMap
	half3 sky : TEXCOORD3; // colour * extinction * sky
	float4 st : TEXCOORD4; // place in the shadow map, depth, light that shadow leaves
#endif
};
half4 main(FuelV i, uniform float4 gHDRSettings, uniform float4 gAlphaTest) : COLOR
{
	half4 c = (half4)tex2D(sDiffuse, i.uv);
	c.w *= i.sun.w;
#ifdef bShadowMap
#ifdef FUEL_WIDE
	half shadow = saturate(fuel_wide(sShadowSoft, i.st) * 0.95h + half(i.st.w));
#else
	half shadow = saturate(half(step(((float4)tex2D(sShadowMap, i.st.xy)).x, i.st.z)) * 0.95h + half(i.st.w));
#endif
	half3 light = lerp(i.sky, i.sun.xyz, shadow);
#else
	half3 light = i.sun.xyz;
#endif
	half3 t = saturate((c.xyz * light + i.ins) * half(gHDRSettings.z));
#ifndef FUEL_OPAQUE
	if (gAlphaTest.z != 0.0f && !(floor(saturate(float(c.w)) * 255.0f + 0.5f) > gAlphaTest.x)) discard;
#endif
	return half4(t * (1.85h - 0.85h * t), c.w);
}
)cg"
