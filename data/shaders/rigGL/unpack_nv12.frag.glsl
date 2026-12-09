uniform sampler2D uY;
uniform sampler2D uUv;

void main() {
	float Y = rigSample(uY, vUv).r * 255.0;
	vec4 uvSample = rigSample(uUv, vUv);
	float d = uvSample.r * 255.0 - 128.0;
#if RIG_GLES
	float e = uvSample.a * 255.0 - 128.0;
#else
	float e = uvSample.g * 255.0 - 128.0;
#endif
	float c = Y - 16.0;
	vec3 rgb = vec3(1.164 * c + 1.596 * e, 1.164 * c - 0.392 * d - 0.813 * e, 1.164 * c + 2.017 * d);
	RIG_OUT_COLOR = vec4(clamp(rgb, 0.0, 255.0) / 255.0, 1.0);
}
