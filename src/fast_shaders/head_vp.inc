R"cg(
// The headlights in the fast pairs (night keys only, FUEL_HEAD): the two lamps as one, evaluated per vertex as in omni.phl
// (include/fuelgx/headlights.h). The vertex half multiplies the colour or extinction it hands on by 1 + the lamps' light
// over the night's own light at this vertex, so that the pixel half is the day's: no interpolator and no pixel arithmetic
// for the lamps. A cast shadow of the moon or the low sun dims the beam with everything else.
uniform float4 fuelHead[8]; // MakeHeadlightVertexConstants (headlights.h)
// xyz: the lamp's axis pointing back along the beam, world (omni.phl lights a surface ahead by it, not by the direction to
// the lamp, so it is one vector for the frame); w: falloff and cone at this vertex. `clip`: the position output.
float4 fuel_head(float4 clip, out float metres)
{
	float3 p = float3(clip.xy * fuelHead[0].xy + clip.ww * fuelHead[0].zw, clip.w); // view space
	float3 o = fuelHead[1].xyz - p;
	float d = dot(o, o);
	float r = saturate(1.0f - (d - fuelHead[1].w) * fuelHead[2].w);
	r *= r;
	r *= r;
	r *= r;
	float near = rsqrt(d);
	metres = d * near;
	float cone = saturate(1.0f - (dot(fuelHead[2].xyz, o) * near * fuelHead[3].w + fuelHead[4].x));
	// Gone over the last three tenths of the range, so that nothing pops when it comes into it.
	r *= saturate((fuelHead[4].z - metres) / (0.3f * fuelHead[4].z));
	return float4(fuelHead[3].xyz, r * cone * fuelHead[4].y);
}
// The same in two parts, for a pixel half that takes the cone itself: cone = saturate(beam.w / |beam.xyz| - 2.7321), with the
// angles of kHeadlightInnerAngle and kHeadlightOuterAngle (tests/headlights_test.cpp), and all the rest.
float4 fuel_beam(float4 clip)
{
	float3 o = fuelHead[1].xyz - float3(clip.xy * fuelHead[0].xy + clip.ww * fuelHead[0].zw, clip.w);
	return float4(o, -fuelHead[3].w * dot(fuelHead[2].xyz, o));
}
float fuel_reach(float metres)
{
	float r = saturate(1.0f - (metres * metres - fuelHead[1].w) * fuelHead[2].w);
	r *= r;
	r *= r;
	r *= r;
	return r * saturate((fuelHead[4].z - metres) / (0.3f * fuelHead[4].z)) * fuelHead[4].y;
}
// The lamps' light over the night's: sky and sun as the pixel halves sum them, for the cosines `sky` and `sun` of the
// vertex normal; `open`: what the occlusion leaves of the sky. The floor keeps the ratio finite where there is next to no
// light at all.
float3 fuel_ratio(float sky, float sun, float open)
{
	float3 light = fuelHead[6].xyz * ((sky * 0.225f + 0.775f) * open) + fuelHead[7].xyz * saturate(sun);
	return fuelHead[5].xyz / max(light, fuelHead[5].xyz * (1.0f / 60.0f));
}
)cg"
