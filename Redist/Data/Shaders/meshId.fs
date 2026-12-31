#version 330

// Flat object-ID output for screen-space mesh outlines.
// Texture alpha only controls discard (silhouette holes).
// Output alpha comes from fragColor (object tint) so first-person
// distance fade can soft-hide outlines with the mesh. Do not inherit
// material/texture alpha — glTF glass baseColor ~0.3 would look like
// "flat cover" in the outline pass.

in vec2 fragTexCoord;
in vec4 fragColor;

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float alphaCutoff; // default 0.5; ~0.01 for TFA translucent meshes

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
	if (OffTable())
		discard;
	vec4 texel = texture(texture0, fragTexCoord);
	float cutoff = alphaCutoff > 0.0 ? alphaCutoff : 0.5;
	if (texel.a < cutoff)
		discard;
	// Inside the cutaway, mark the pixel as flat cover (rgb 0, a 0.5) rather
	// than discarding: the outline pass never inks against flat cover, so the
	// hole gets no ring and the dither doesn't speckle the outline.
	if (CutawayFade() > 0.0)
	{
		finalColor = vec4(0.0, 0.0, 0.0, 0.5);
		return;
	}
	// ID from tint × material RGB; fade lives in fragColor.a.
	vec3 id = fragColor.rgb * colDiffuse.rgb;
	float idAlpha = clamp(fragColor.a * colDiffuse.a, 0.0, 1.0);
	finalColor = vec4(id, idAlpha);
}
