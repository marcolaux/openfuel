R"cg(
// The shade of hills and large buildings (include/fuelgx/far_shade.h) in the vertex halves of the fast pairs. The texture has the
// height above which the sun is seen, past hills and buildings (x) and past trees (y). Every ground vertex runs this: all that can be is in the constants and the texture.
uniform float4 fuelShade[4]; // FarShade::VertexConstants: what x, y, w of the position and 1 add to `at`
uniform sampler2D fuelShadeMap : TEXUNIT0;
// The part of the sun's light that arrives. `clip`: the position output.
float fuel_shade(float4 clip)
{
	// xy: place in the texture, z: height as the texture counts it, w: fading out in the distance
	float4 at = fuelShade[0] * clip.x + (fuelShade[1] * clip.y + (fuelShade[2] * clip.w + fuelShade[3]));
	// The original's nearest slice has no plants: a tree's shade begins behind it, from kTreesBegin to kTreesEnd of far_shade.cpp.
	float2 over = at.zz - tex2Dlod(fuelShadeMap, float4(at.xy, 0.0f, 0.0f)).xy;
	over.y = max(over.y, 2.75f - 0.1f * clip.w);
	return saturate(max(min(over.x, over.y), at.w));
}
)cg"
