R"cg(
// Follows the translated scat_part.vhl vh_base (its main is fuel_base here) and turns its result into the inputs of parts_fp.inc.
struct FuelV
{
	float4 position : POSITION;
	float2 uv : TEXCOORD0;
	float4 light : TEXCOORD1;
	float3 ins : TEXCOORD2;
	float2 curve : TEXCOORD3;
};
FuelV main(FUEL_PARAMS)
{
#ifdef FUEL_PREMULTIPLIED
	// How much of the alpha covers what lies behind: the fraction of the corner's register (kSmokeCoverUnit)
	float covers = 8 * frac(i.id);
	i.id = floor(i.id);
#endif
	VS_ScatOutput o = fuel_base(FUEL_ARGS);
	FuelV v;
	v.position = o.position;
	v.uv = o.uv;
	v.light = float4(o.sunlight.xyz + o.emissive.xyz, o.skylight.w);
	v.ins = o.inscatter.xyz;
	// MTL_DIFFUSE.w is 0 when the material adds to the picture (the red lamp of a signal smoke). The original adds in its HDR
	// buffer and applies the tone curve to the sum, which is about linear for dim light. Here each quad goes to the screen by
	// itself, and twenty of them through the curve of the other fast shaders would be white: a glow gets a linear share.
#ifdef FUEL_PREMULTIPLIED
	v.curve = float2(covers, 0); // the CPU has done the curve (smoke_tone.h)
#else
	v.curve = c[58].w > 0.5f ? float2(1.85f, 0.85f) : float2(0.55f, 0.0f);
#endif
	return v;
}
)cg"
