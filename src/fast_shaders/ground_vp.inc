R"cg(
// Follows the translated ground.vhl vh_base (its main is fuel_base here) and turns its result into the inputs of ground_fp.inc.
#ifdef FUEL_WIDE
uniform float4 fuelShadow[5]; // [4]: height above the ground in metres, for soft_fp.inc
#else
uniform float4 fuelShadow[4]; // rows u, v, depth of the only slice, times (camera space position, 1); fade scale and offset, texel
#endif
#ifdef FUEL_GLOSS
uniform float fuelGloss; // ground_gloss.h
#endif
struct FuelV
{
	float4 position : POSITION;
	float4 col : TEXCOORD0;
#ifdef FUEL_HEAD_NEAR
	float4 uv : TEXCOORD1; // and the lamps' direction in the normal map's plane times how much its relief counts
#else
	float2 uv : TEXCOORD1;
#endif
	float4 sun : TEXCOORD2;
	float4 sky : TEXCOORD3;
	float4 ins : TEXCOORD4;
#ifdef bShadowMap
	float4 st : TEXCOORD5;
#ifdef FUEL_SOFT
	float4 st2 : TEXCOORD6;
	float4 st3 : TEXCOORD7;
#endif
#endif
#ifdef bOmni
	float3 omni : TEXCOORD8;
#endif
#ifndef bNoDecal
	float3 uv2 : TEXCOORD9;
	float4 ext : COLOR0;
#endif
#ifdef FUEL_GLOSS
	float gloss : TEXCOORD6;
#endif
#ifdef FUEL_WET
	float4 wet : COLOR1; // direction to the eye in the normal map's space, how much the wet ground mirrors
#endif
};
FuelV main(VS_GroundInput i)
{
	VS_GroundOutput o = fuel_base(i);
	FuelV v;
	v.position = o.position;
	v.col = float4(o.color.xyz * o.extinction.xyz * 2.0f, o.color.w);
	v.uv.xy = float2(o.sundir.w, o.skydir.w);
	v.sun = float4(o.sundir.xyz, o.variables.x);
	float shade = fuel_shade(o.position);
	v.sun.xyz *= 0.1f + 0.9f * shade; // a tenth is left in any shadow
	v.sky = float4(o.skydir.xyz, o.variables.y);
	v.ins = float4(o.inscatter.xyz, o.variables.w);
#ifdef bShadowMap
	float4 p = float4(o.shadowtcproj.xyz, 1.0f);
	v.st = float4(dot(fuelShadow[0], p), dot(fuelShadow[1], p), dot(fuelShadow[2], p),
	              0.1f + 0.9f * max(0.0f, o.shadowtcproj.w * fuelShadow[3].x + fuelShadow[3].y));
#ifdef FUEL_SOFT
	// The four texels around the point; st.xy: the point in texels, counted from the centre of the first.
	float2 e = fuelShadow[3].zw;
	v.st2 = v.st.xyxy + float4(-0.5f, -0.5f, 0.5f, -0.5f) * e.xyxy;
	v.st3 = v.st.xyxy + float4(-0.5f, 0.5f, 0.5f, 0.5f) * e.xyxy;
	v.st.xy = v.st.xy / e - 0.5f;
#endif
#ifdef FUEL_WIDE // soft_fp.inc: the upper half of the atlas
	v.st.y *= 2.0f;
	v.st.z = dot(fuelShadow[4], p) + 0.1f;
#endif
#endif
#ifdef bOmni
	v.omni = o.omni;
#endif
#ifndef bNoDecal
	v.uv2 = float3(o.inscatter.w, o.extinction.w, o.eyevec.w);
	v.ext = float4(o.extinction.xyz, 1.0f);
#ifdef FUEL_EXT
	// A colour interpolator ends at 1, scatteringfinish() at sqrt(sqrt(3)) = 1.32: half here, times 2 in the pixel half.
	v.ext.xyz *= 0.5f;
#endif
#endif
#ifdef FUEL_GLOSS
	// The specular term of lighting() on the ground without its relief; the strength is the map's own. Nothing of it is left in a
	// shadow, and the pixel half counts from the tenth that its shadow leaves: hence 1 / 0.9.
	float3 toEye = normalize(o.eyevec.xyz);
	float mirrored = dot(float3(-toEye.x, toEye.y, -toEye.z), normalize(o.sundir.xyz));
	v.gloss = pow(max(mirrored, 0.0001f), 15.0f) * o.variables.z * dot(o.extinction.xyz, float3(0.33f, 0.34f, 0.33f)) * shade * fuelGloss / 0.9f;
#endif
#ifdef FUEL_WET
	// The haze lies over the reflection too: its share is taken from the strength, the shader has no extinction of its own.
	v.wet = float4(normalize(o.eyevec.xyz) * 0.5f + 0.5f, o.variables.z * dot(o.extinction.xyz, float3(0.33f, 0.34f, 0.33f)));
#endif
#ifdef FUEL_HEAD
	// The terrain normal of vh_base. Not normalized: the terrain's normals are nearly unit vectors near the up axis, and
	// these are vertex instructions of every ground vertex.
	float3 n = lerp(i.normal1.xyz, i.normal0.xyz, o.color.w) * 2.0f - 1.0f;
	float metres;
	float4 h = fuel_head(o.position, metres);
	float facing = dot(h.xyz, n);
	// The terrain normal is y of the tangent space, in which vh_base gives the light's directions.
	float3 ratio = fuel_ratio(o.skydir.y, o.sundir.y, o.variables.w);
	float3 boost = 1.0f + ratio * (saturate(facing) * h.w);
#ifdef FUEL_HEAD_NEAR
	// The lamps' direction along x and z of the tangent space of the normal map (vh_base: x = tx, y = n, z = tz). The
	// pixel half multiplies its light by 1 + dot(normal.xz, uv.zw); towards 25 m this goes to nothing, the form beyond.
	float3 tx = float3(n.y, -n.x, 0.0f);
	float3 tz = float3(-n.x * n.z, -n.y * n.z, n.x * n.x + n.y * n.y);
	float beam = dot(ratio, float3(0.33f, 0.34f, 0.33f)) * h.w;
	float relief = beam / (1.0f + beam * saturate(facing)) * saturate((25.0f - metres) * 0.125f);
	v.uv.zw = float2(dot(h.xyz, tx), dot(h.xyz, tz)) * relief;
#endif
	v.col.xyz *= boost;
#ifndef bNoDecal
	// A colour interpolator ends at 1: a sixteenth here, times 16 in the pixel half.
	v.ext.xyz *= min(boost, 16.0f) * (1.0f / 16.0f);
#endif
#endif
	return v;
}
)cg"
