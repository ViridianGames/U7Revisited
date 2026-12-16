#version 330

// Stained-glass pass for non-solid texels (α < opaqueCutoff).
// Opaque body (leading, frame) is drawn separately with alphaDiscard.
//
// Emulates the original's palette-xform translucency: each pane is a plain
// alpha blend of its authored color over what is behind it, using the
// authored alpha (xform bake table, ~0.5 for most panes). Saturation and
// brightness are gentle trims on top of that, not compensation.

in vec2 fragTexCoord;
in vec4 fragColor;

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float glassSaturation; // 1 = authored chroma, >1 pushes away from gray
uniform float glassCoverage;   // scales authored alpha (1 = as authored)
uniform float glassBrightness; // multiplies pane RGB (>1 = brighter)

out vec4 finalColor;

void main()
{
	vec4 t = texture(texture0, fragTexCoord) * fragColor * colDiffuse;
	const float opaqueCutoff = 0.98;
	if (t.a < 0.02 || t.a >= opaqueCutoff)
		discard;

	vec3 glass = t.rgb;
	float lum = dot(glass, vec3(0.299, 0.587, 0.114));
	glass = mix(vec3(lum), glass, max(glassSaturation, 0.0));
	glass = clamp(glass * max(glassBrightness, 0.01), 0.0, 1.0);

	float a = clamp(t.a * max(glassCoverage, 0.0), 0.04, 0.9);
	finalColor = vec4(glass, a);
}
