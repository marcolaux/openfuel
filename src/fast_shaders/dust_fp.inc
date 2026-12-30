R"cg(
// sfx.phl ph_billboard_soft without shadows, for drawing straight to the screen: light, haze and tone curve in one phase.
// Left out: the soft edge. It needs the depth of the scene, which is still in the tiles there; the original program reads what
// an earlier frame left in memory and mostly makes the dust disappear.
uniform sampler2D sDiffuse : TEXUNIT0;
struct FuelV
{
	float2 uv : TEXCOORD0;
	half4 sun : TEXCOORD1; // light * colour, opacity
	half3 ins : TEXCOORD2;
};
half4 main(FuelV i, uniform float4 gHDRSettings) : COLOR
{
	half4 c = (half4)tex2D(sDiffuse, i.uv) * i.sun;
#ifdef FUEL_SCREEN
	// Sparks: far brighter than white, so the opacity counts before the curve; screened onto the picture (BlendMode::Screen)
	half3 t = saturate(c.xyz * c.w * half(gHDRSettings.z));
#else
	half3 t = saturate((c.xyz + i.ins) * half(gHDRSettings.z));
#endif
	return half4(t * (1.85h - 0.85h * t), c.w);
}
)cg"
