uniform float uWidth;

void main() {
	float x = vUv.x * uWidth;
	float macropixel = (floor(x * 0.5) + 0.5) / (uWidth * 0.5);
	vec4 yuyv = rigSample(uTex, vec2(macropixel, vUv.y));
	float Y = (mod(floor(x), 2.0) < 0.5 ? yuyv.r : yuyv.b) * 255.0;
	float U = yuyv.g * 255.0;
	float V = yuyv.a * 255.0;
	float c = Y - 16.0;
	float d = U - 128.0;
	float e = V - 128.0;
	vec3 rgb = vec3(1.164 * c + 1.596 * e, 1.164 * c - 0.392 * d - 0.813 * e, 1.164 * c + 2.017 * d);
	RIG_OUT_COLOR = vec4(clamp(rgb, 0.0, 255.0) / 255.0, 1.0);
}
