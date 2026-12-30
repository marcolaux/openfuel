R"cg(
// scat_part.phl ph_base in one phase for drawing straight to the screen: the placed particle effects (camp smoke), light,
// haze and tone curve. Left out: the shadow of the sun.
// FUEL_PREMULTIPLIED: smoke brighter than white and glows, for BlendMode::Smoke. The CPU has put the curve into the colours.
uniform sampler2D sDiffuse : TEXUNIT0;
struct FuelV
{
	float2 uv : TEXCOORD0;
	half4 light : TEXCOORD1; // sun + sky + emissive, opacity
	half3 ins : TEXCOORD2;   // haze
	half2 curve : TEXCOORD3; // the picture gets t * (x - y * t); FUEL_PREMULTIPLIED: x, how much of the alpha covers
};
half4 main(FuelV i, uniform float4 gHDRSettings) : COLOR
{
	half4 c = (half4)tex2D(sDiffuse, i.uv);
#ifdef FUEL_PREMULTIPLIED
	half a = c.w * i.light.w;
	return half4(saturate((c.xyz * i.light.xyz + i.ins) * (half(gHDRSettings.z) * a)), a * i.curve.x);
#else
	half3 t = saturate((c.xyz * i.light.xyz + i.ins) * half(gHDRSettings.z));
	return half4(t * (i.curve.x - i.curve.y * t), c.w * i.light.w);
#endif
}
)cg"
