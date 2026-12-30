R"cg(
// Follows a translated scat_mesh.vhl program (its main is fuel_base here) and turns its result into the inputs of mesh_fp.inc.
// FUEL_PARAMS / FUEL_ARGS: the parameters of that main, for the morphed meshes. c[64], c[67]: sun and sky direction, object space.
#ifdef FUEL_WIDE
uniform float4 fuelShadow[5]; // [4]: height above the ground in metres, for soft_fp.inc
#else
uniform float4 fuelShadow[4]; // see ground_vp.inc
#endif
// Paint on the ground near the lamps: its triangles are metres long, so the cone is worked out per pixel (head_vp.inc).
#if defined(FUEL_HEAD_NEAR) && !defined(bCubemap) && !defined(bBroken) && !defined(FUEL_SOFT)
#define FUEL_HEAD_PIXEL
#endif
struct FuelV
{
	float4 position : POSITION;
	float2 uv : TEXCOORD0;
	float4 ext : TEXCOORD1;
	float4 ins : TEXCOORD2;
#ifdef bCubemap
	float3 w0 : TEXCOORD3;
#if defined(bNormal) || defined(bNormalLocal)
	float3 w1 : TEXCOORD4;
	float3 w2 : TEXCOORD5;
#endif
	float4 eye : TEXCOORD9;
#elif defined(bNormal) || defined(bNormalLocal)
	float4 sun : TEXCOORD3;
	float3 sky : TEXCOORD4;
	float3 eye : TEXCOORD5;
#else
	float4 dots : TEXCOORD3;
#endif
#ifdef bShadowMap
	float4 st : TEXCOORD6;
#endif
#ifdef bOmni
	float3 omni : TEXCOORD7;
#endif
#ifdef bBroken
	float4 uvb : TEXCOORD8;
#endif
#ifdef FUEL_SOFT // not with bCubemap or bBroken
	float4 st2 : TEXCOORD8;
	float4 st3 : TEXCOORD9;
#endif
#ifdef FUEL_HEAD_PIXEL
	float4 beam : TEXCOORD8; // from the point to the lamp in metres; the same along the beam's axis, scaled for the cone
	float3 lamp : TEXCOORD9; // extinction times the lamps' light over the night's, without the cone
#endif
};
// c[29] - c[31]: object to world
float3 ToWorld(float3 d) { return float3(dot(c[29].xyz, d), dot(c[30].xyz, d), dot(c[31].xyz, d)); }
#ifdef FUEL_HEAD
// fuel_ratio (head_vp.inc) for a mesh: the lamps add to the light on the diffuse colour, but the factor this makes multiplies the
// emissive part and the gloss of the sun too. So both count as light here, or a lorry shining in the low sun turns yellow.
// All of the moon or the low sun, as the pixel half counts it: no cast shadows while the lamps shine, and the shade of hills is in `sun`.
// c[58] - c[60]: gMaterial.Diffuse, .Emissive and .Specular of the pixel half.
float3 fuel_ratio_mesh(float3 n, float3 eye, float3 sun, float3 sky)
{
	float nl = dot(n, sun);
	float3 ratio = fuel_ratio(dot(n, sky), nl, 1.0f);
#ifndef bCubemap // its pixel half has no emissive part, and its gloss goes by the reflection
	float s = pow(clamp(2.0f * dot(n, eye) * nl - dot(eye, sun), 0.01f, 1.0f), c[60].w);
	// 1.5: over the texture's colour, which a vertex does not know (paint, about 0.65)
	float3 light = c[58].xyz * fuelHead[5].xyz / ratio + c[59].xyz * c[58].w + 1.5f * s * c[60].xyz * fuelHead[7].xyz;
	ratio = c[58].xyz * fuelHead[5].xyz / max(light, 1.0e-6f);
#endif
	return ratio;
}
#endif
FuelV main(FUEL_PARAMS)
{
	VS_ScatOutput o = fuel_base(FUEL_ARGS);
	FuelV v;
	v.position = o.position;
	v.uv = float2(o.inscatter.w, o.extinction.w);
	v.ext = float4(o.extinction.xyz, o.omni.w);
	v.ins = float4(o.inscatter.xyz, o.eyevec.w);
	float3 sun = c[64].xyz, sky = c[67].xyz, eye = normalize(o.eyevec.xyz);
#ifndef bCubemap
	// Shorter in the shade: the sun's light and its reflection both go by it. A tenth is left in any shadow. The pixel half with
	// a cube map takes the direction from elsewhere: its colour of the sun is dimmed as a whole (gxm::PrepareSunShare).
	sun *= 0.1f + 0.9f * fuel_shade(o.position);
#endif
#ifdef bCubemap
	v.eye = float4(ToWorld(eye), dot(eye, sun));
#ifdef bNormal
	v.w0 = ToWorld(o.TexSpace.axe0.xyz);
	v.w1 = ToWorld(o.TexSpace.axe1.xyz);
	v.w2 = ToWorld(o.TexSpace.axe2.xyz);
#elif defined(bNormalLocal)
	v.w0 = float3(c[29].x, c[30].x, c[31].x);
	v.w1 = float3(c[29].y, c[30].y, c[31].y);
	v.w2 = float3(c[29].z, c[30].z, c[31].z);
#else
	v.w0 = ToWorld(o.TexSpace.normal);
#endif
#elif defined(bNormal)
	v.sun = float4(dot(o.TexSpace.axe0.xyz, sun), dot(o.TexSpace.axe1.xyz, sun), dot(o.TexSpace.axe2.xyz, sun), dot(eye, sun));
	v.sky = float3(dot(o.TexSpace.axe0.xyz, sky), dot(o.TexSpace.axe1.xyz, sky), dot(o.TexSpace.axe2.xyz, sky));
	v.eye = float3(dot(o.TexSpace.axe0.xyz, eye), dot(o.TexSpace.axe1.xyz, eye), dot(o.TexSpace.axe2.xyz, eye));
#elif defined(bNormalLocal)
	v.sun = float4(sun, dot(eye, sun));
	v.sky = sky;
	v.eye = eye;
#else
	float3 n = o.TexSpace.normal;
	v.dots = float4(dot(n, sun), dot(n, sky), dot(n, eye), dot(eye, sun));
#endif
#ifdef bShadowMap
	float4 p = float4(o.shadowtcproj.xyz, 1.0f);
	v.st = float4(dot(fuelShadow[0], p), dot(fuelShadow[1], p), dot(fuelShadow[2], p),
	              max(0.0f, o.shadowtcproj.w * fuelShadow[3].x + fuelShadow[3].y));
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
	v.omni = o.omni.xyz;
#endif
#ifdef bBroken
	v.uvb = v.uv.xyxy * float4(0.5f, 1.0f, 0.5f, 1.0f) + float4(0.0f, 0.0f, 0.5f, 0.0f);
#endif
#ifdef FUEL_HEAD
	float metres;
	float4 h = fuel_head(o.position, metres);
	float3 l = normalize(c[29].xyz * h.x + c[30].xyz * h.y + c[31].xyz * h.z); // object space
#if defined(bNormalLocal)
	// No vertex normal: the lamps are near the camera, so what faces it faces them.
	float3 nv = eye;
#elif defined(bNormal)
	float3 nv = o.TexSpace.axe2.xyz;
#else
	float3 nv = o.TexSpace.normal;
#endif
	float facing = dot(nv, l);
	float3 ratio = fuel_ratio_mesh(nv, eye, sun, sky);
#ifdef FUEL_HEAD_PIXEL
	v.beam = fuel_beam(o.position);
	v.lamp = v.ext.xyz * ratio * (saturate(facing) * fuel_reach(metres));
#else
	v.ext.xyz *= 1.0f + ratio * (saturate(facing) * h.w);
#endif
#endif
	return v;
}
)cg"
