uniform float uNear;
uniform float uFar;

void main() {
	vec4 s = rigSample(uTex, vUv);
#if RIG_GLES
	float mm = s.r * 255.0 + s.a * 255.0 * 256.0;
#else
	float mm = s.r * 255.0 + s.g * 255.0 * 256.0;
#endif
	if (mm < 0.5) {
		RIG_OUT_COLOR = vec4(0.0, 0.0, 0.0, 1.0);
		return;
	}
	float t = clamp((mm - uNear) / max(uFar - uNear, 1.0), 0.0, 1.0);
	RIG_OUT_COLOR = vec4(t, t, t, 1.0);
}
