#version 330

// RGB flat with alpha cutout, lit by the terrain light map (one texel per tile).

in vec2 fragTexCoord;
in vec4 fragColor;
in vec2 fragWorldXZ;

uniform sampler2D texture0;   // flat art
uniform sampler2D texture2;   // terrain light map (MATERIAL_MAP_NORMAL slot)
uniform vec4 colDiffuse;      // tint without lighting (debug tint, fades)
uniform vec2 lightOrigin;     // world tile of light-map texel (0, 0)
uniform float lightSize;      // light map is lightSize x lightSize tiles
uniform vec4 lightAmbient;    // outside the map

out vec4 finalColor;

vec4 CellLight()
{
	vec2 cell = floor(fragWorldXZ) - lightOrigin;
	if (cell.x < 0.0 || cell.y < 0.0 || cell.x >= lightSize || cell.y >= lightSize)
		return lightAmbient;
	return vec4(texelFetch(texture2, ivec2(cell), 0).rgb, 1.0);
}

void main()
{
	vec4 texelColor = texture(texture0, fragTexCoord);
	if (texelColor.a < 0.5)
		discard;
	finalColor = texelColor * fragColor * colDiffuse * CellLight();
}
