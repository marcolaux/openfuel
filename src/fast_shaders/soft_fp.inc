R"cg(
// FUEL_WIDE: the soft shadow of vehicles and objects. sShadowSoft is the near slice of the shadow map blurred at half its size
// (postfx::SoftenShadow): x how much of the place something covers, y that share times the height of its top in metres above the
// ground, towards the light. One filtered read. `st`: place, height of the point (the vertex halves add 0.1 m: a painted slab is in
// the map too, and so is the foot of a rock below the ground), and the light that shadow leaves (not used here).
#ifdef bShadowMap
half fuel_wide(sampler2D map, float4 st)
{
	half2 s = ((half4)tex2D(map, st.xy)).xy;
	// The covered share, where what covers stands above the point. The second half counts on a deck away from the car, which is in the map
	// itself (all covered, height 0), and on what stands above the ground: 0.5 m of mean height above the point is full shadow.
	return 1.0h - min(s.x, saturate((s.y - half(st.z) * s.x) * 2.0h));
}
#endif
)cg"
