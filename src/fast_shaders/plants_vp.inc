R"cg(
// Follows the translated ground_rotshape.vhl vh_base (its main is fuel_base here) and turns its result into the inputs of
// plants_fp.inc: the light is multiplied into the colour here.
#ifdef FUEL_WIDE
uniform float4 fuelShadow[5]; // [4]: height above the ground in metres, for soft_fp.inc
#else
uniform float4 fuelShadow[4]; // see ground_vp.inc
#endif
struct FuelV
{
	float4 position : POSITION;
	float2 uv : TEXCOORD0;
	float4 sun : TEXCOORD1;
	float3 ins : TEXCOORD2;
#ifdef bShadowMap
	float3 sky : TEXCOORD3;
	float4 st : TEXCOORD4;
#endif
};
FuelV main(FUEL_PARAMS)
{
	VS_GroundRotShapeOutput o = fuel_base(FUEL_ARGS);
	FuelV v;
	v.position = o.position;
	v.uv = o.uv;
	// `sunlight` is sun and sky together
	float3 lit = lerp(o.skylight.xyz, o.sunlight.xyz, 0.05f + 0.95f * fuel_shade(o.position));
	v.sun = float4(o.vcolor.xyz * lit, o.vcolor.w);
#ifdef FUEL_HEAD
	// The headlights (head_vp.inc), added to the sun as ground_rotshape.phl adds its light buffer. fuelNormal: FastSource takes it out
	// of vh_base, bent towards the viewer. The shade of hills does not dim them.
	float metres;
	float4 h = fuel_head(o.position, metres);
	v.sun.xyz += o.vcolor.xyz * fuelHead[5].xyz * (saturate(dot(h.xyz, fuelNormal)) * h.w);
#endif
	v.ins = o.inscatter.xyz;
#ifdef bShadowMap
	v.sky = o.vcolor.xyz * o.skylight.xyz;
#ifdef FUEL_WIDE // without VERTEX_SHADOW_SLICES (FastSource) the original gives the place seen from the camera, as the ground's does
	float4 p = float4(o.shadowtcproj.xyz, 1.0f);
	v.st = float4(dot(fuelShadow[0], p), 2.0f * dot(fuelShadow[1], p), dot(fuelShadow[4], p) + 0.1f, // soft_fp.inc: the upper half of the atlas
	              0.05f + 0.95f * max(0.0f, o.shadowtcproj.w * fuelShadow[3].x + fuelShadow[3].y));
#else
	v.st = float4(o.shadowtcproj0.xyz, 0.05f + 0.95f * max(0.0f, o.shadowtcproj0.w * fuelShadow[3].x + fuelShadow[3].y));
#endif
#endif
	return v;
}
)cg"
