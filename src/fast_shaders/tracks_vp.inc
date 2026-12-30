R"cg(
// Follows the translated decal.vhl vh_decal (its main is fuel_base here) and turns its result into the inputs of tracks_fp.inc.
// c[64], c[67]: sun and sky direction in object space, which is the world for the tracks.
#ifdef FUEL_WIDE
uniform float4 fuelShadow[5]; // [4]: height above the ground in metres, for soft_fp.inc
#else
uniform float4 fuelShadow[4]; // see ground_vp.inc
#endif
struct FuelV
{
	float4 position : POSITION;
	float2 uv : TEXCOORD0;
	float4 col : TEXCOORD1;
	float4 sun : TEXCOORD2;
	float4 sky : TEXCOORD3;
	float3 eye : TEXCOORD4;
	float3 ins : TEXCOORD5;
#ifdef bShadowMap
	float4 st : TEXCOORD6;
#endif
};
FuelV main(FUEL_PARAMS)
{
	VS_SfxDecalOut o = fuel_base(FUEL_ARGS);
	FuelV v;
	float3 sun = c[64].xyz * (0.1f + 0.9f * fuel_shade(o.position)), sky = c[67].xyz, eye = normalize(o.eyevec.xyz);
	float tarmac = o.uvDeepTarmac.w;
	v.position = o.position;
	v.uv = o.uvDeepTarmac.xy;
	v.col = float4(o.diffuse.xyz * o.extinction.xyz * (1.0f - tarmac), o.diffuse.w);
	v.sun = float4(dot(o.TexSpace.axe0.xyz, sun), dot(o.TexSpace.axe1.xyz, sun), dot(o.TexSpace.axe2.xyz, sun), dot(eye, sun));
	v.sky = float4(dot(o.TexSpace.axe0.xyz, sky), dot(o.TexSpace.axe1.xyz, sky), dot(o.TexSpace.axe2.xyz, sky), tarmac);
	v.eye = float3(dot(o.TexSpace.axe0.xyz, eye), dot(o.TexSpace.axe1.xyz, eye), dot(o.TexSpace.axe2.xyz, eye));
	v.ins = o.inscatter.xyz;
#ifdef bShadowMap
	float4 p = float4(o.shadowtcproj.xyz, 1.0f);
	v.st = float4(dot(fuelShadow[0], p), dot(fuelShadow[1], p), dot(fuelShadow[2], p),
	              max(0.0f, o.shadowtcproj.w * fuelShadow[3].x + fuelShadow[3].y));
#ifdef FUEL_WIDE // soft_fp.inc: the upper half of the atlas
	v.st.y *= 2.0f;
	v.st.z = dot(fuelShadow[4], p) + 0.1f;
#endif
#endif
	return v;
}
)cg"
