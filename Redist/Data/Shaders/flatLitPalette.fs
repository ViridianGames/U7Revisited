#version 330

// Palette-index flat (water glisten etc.), lit by the terrain light map.
// texture0: index map (R = palette index, A = opacity). texture1: 256x1 palette LUT.

in vec2 fragTexCoord;
in vec4 fragColor;
in vec2 fragWorldXZ;

uniform sampler2D texture0;
uniform sampler2D texture1;
uniform sampler2D texture2;   // terrain light map (MATERIAL_MAP_NORMAL slot)
uniform vec4 colDiffuse;
uniform vec2 lightOrigin;
uniform float lightSize;
uniform vec4 lightAmbient;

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

vec4 CellLight()
{
	vec2 cell = floor(fragWorldXZ) - lightOrigin;
	if (cell.x < 0.0 || cell.y < 0.0 || cell.x >= lightSize || cell.y >= lightSize)
		return lightAmbient;
	return vec4(texelFetch(texture2, ivec2(cell), 0).rgb, 1.0);
}

void main()
{
	if (CutawayDiscard())
		discard;
	vec4 indexSample = texture(texture0, fragTexCoord);
	if (indexSample.a < 0.5)
		discard;

	int idx = int(indexSample.r * 255.0 + 0.5);
	vec4 texelColor = texture(texture1, vec2((float(idx) + 0.5) / 256.0, 0.5));
	if (texelColor.a < 0.01)
		discard;

	finalColor = texelColor * colDiffuse * fragColor * CellLight();
}
