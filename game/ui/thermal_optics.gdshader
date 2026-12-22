shader_type canvas_item;
// Thermal (IR) optic of the Spectre gunner seat: monochrome, contrast curve, slight bloom on hot
// spots, sensor noise, scanline and vignette. White-hot by default, black_hot inverts the image.
// No green night-vision tint (brand guide): the picture is neutral with a hint of Bone.

uniform sampler2D screen : hint_screen_texture, filter_linear_mipmap, repeat_disable;
uniform float black_hot = 0.0;
uniform float gain = 1.15;    // contrast around the mid grey
uniform float lift = 0.035;   // brightness offset
uniform float noise_amount = 0.045;
uniform float motion = 1.0;   // 0 with "reduce motion": the noise stands still

float luma(vec3 c) {
	return dot(c, vec3(0.299, 0.587, 0.114));
}

float hash(vec2 p) {
	vec3 p3 = fract(vec3(p.xyx) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.x + p3.y) * p3.z);
}

void fragment() {
	vec2 uv = SCREEN_UV;
	float v = luma(textureLod(screen, uv, 0.0).rgb);

	// Bloom: only what is hot (well above the terrain) spills into its surroundings.
	float bloom = 0.0;
	for (int i = 1; i <= 3; i++) {
		float l = float(i);
		vec2 o = SCREEN_PIXEL_SIZE * exp2(l) * 0.9;
		float s = luma(textureLod(screen, uv + vec2(o.x, o.y), l).rgb)
				+ luma(textureLod(screen, uv + vec2(-o.x, o.y), l).rgb)
				+ luma(textureLod(screen, uv + vec2(o.x, -o.y), l).rgb)
				+ luma(textureLod(screen, uv + vec2(-o.x, -o.y), l).rgb);
		bloom += max(s * 0.25 - 0.55, 0.0);
	}

	// Terrain sits in the lower mid greys, bodies and fire clip to white.
	float g = (v - 0.45) * gain + 0.45 + lift;
	g = clamp(g + bloom * 0.35, 0.0, 1.0);
	// Black-hot is not a plain negative: the cold ground stays a mid-light grey, only hot goes black.
	g = mix(g, clamp(0.78 - g * 0.8, 0.0, 1.0), black_hot);

	float t = floor(TIME * 24.0) * motion;
	g += (hash(floor(FRAGCOORD.xy * 0.5) + vec2(t * 17.0, t * 31.0)) - 0.5) * noise_amount;
	g *= 1.0 - 0.07 * step(0.5, fract(FRAGCOORD.y / 3.0));

	vec2 d = (uv - 0.5) * vec2(1.25, 1.0);
	g *= 1.0 - 0.65 * smoothstep(0.38, 0.82, length(d));

	COLOR = vec4(vec3(g) * vec3(1.0, 0.995, 0.975), 1.0);
}
