uniform int uFlipY;
uniform int uSwizzleBgra;

void main() {
	vec2 uv = vUv;
	if (uFlipY != 0) {
		uv.y = 1.0 - uv.y;
	}
	vec4 c = rigSample(uTex, uv);
	if (uSwizzleBgra != 0) {
		c = c.bgra;
	}
	RIG_OUT_COLOR = c;
}
