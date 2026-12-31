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

// --- Avatar cutaway: dithered see-through hole where scenery hides the Avatar.
// Uniforms are set once per frame by SetAvatarCutawayUniforms(); radius 0 = off.
uniform vec4 cutawayScreen;   // xy = Avatar center (framebuffer px), z = radius px, w = fade band px
uniform vec4 cutawayAvatar;   // xyz = Avatar center (world), w = Avatar feet Y
uniform vec4 cutawayView;     // xyz = camera forward (world, unit), w = min depth in front of the Avatar
uniform vec4 cutawayViewport; // xy = framebuffer size px, z = dither cell px, w = height/width of the hole
uniform mat4 cutawayInvViewProj;
uniform float cutawayExempt;     // 1 while drawing NPCs/monsters: never cut

float CutawayBayer4(vec2 cell)
{
	const float m[16] = float[16](
		0.0, 8.0, 2.0, 10.0,
		12.0, 4.0, 14.0, 6.0,
		3.0, 11.0, 1.0, 9.0,
		15.0, 7.0, 13.0, 5.0);
	ivec2 i = ivec2(mod(cell, 4.0));
	return (m[i.x + i.y * 4] + 0.5) / 16.0;
}

// 0 = untouched, 1 = fully cut. Only pixels in the screen circle that are
// above the Avatar's feet are cut. Whether an object is in front of the
// Avatar is decided per object on the CPU (cutawayExempt), so a wall beside
// the Avatar is never sliced along a depth plane.
float CutawayFade()
{
	float r = cutawayScreen.z;
	if (r <= 0.0 || cutawayExempt > 0.5)
		return 0.0;
	// Elliptical hole: taller than wide, to fit a standing figure.
	vec2 delta = gl_FragCoord.xy - cutawayScreen.xy;
	delta.y /= max(cutawayViewport.w, 0.01);
	float d = length(delta);
	if (d >= r)
		return 0.0;
	vec4 ndc = vec4(gl_FragCoord.xy / cutawayViewport.xy * 2.0 - 1.0, gl_FragCoord.z * 2.0 - 1.0, 1.0);
	vec4 w = cutawayInvViewProj * ndc;
	vec3 world = w.xyz / w.w;
	if (world.y < cutawayAvatar.w + 0.25)
		return 0.0;
	return clamp((r - d) / max(cutawayScreen.w, 1.0), 0.0, 1.0);
}

// VR tabletop: only the part of the world that is on the round table is drawn.
uniform float tableRadius;    // tiles; 0 = off
uniform vec2 tableViewport;   // framebuffer size px
uniform mat4 tableInvViewProj; // to tiles from the middle of the table

bool OffTable()
{
	if (tableRadius <= 0.0)
		return false;
	vec4 ndc = vec4(gl_FragCoord.xy / tableViewport * 2.0 - 1.0, gl_FragCoord.z * 2.0 - 1.0, 1.0);
	vec4 p = tableInvViewProj * ndc;
	return length(p.xz / p.w) > tableRadius;
}

bool CutawayDiscard()
{
	if (OffTable())
		return true;
	float fade = CutawayFade();
	if (fade <= 0.0)
		return false;
	vec2 cell = floor(gl_FragCoord.xy / max(cutawayViewport.z, 1.0));
	return fade > CutawayBayer4(cell);
}

void main()
{
	if (CutawayDiscard())
		discard;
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
