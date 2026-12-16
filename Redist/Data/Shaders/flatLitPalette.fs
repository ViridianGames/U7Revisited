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

vec4 CellLight()
{
	vec2 cell = floor(fragWorldXZ) - lightOrigin;
	if (cell.x < 0.0 || cell.y < 0.0 || cell.x >= lightSize || cell.y >= lightSize)
		return lightAmbient;
	return vec4(texelFetch(texture2, ivec2(cell), 0).rgb, 1.0);
}

void main()
{
	vec4 indexSample = texture(texture0, fragTexCoord);
	if (indexSample.a < 0.5)
		discard;

	int idx = int(indexSample.r * 255.0 + 0.5);
	vec4 texelColor = texture(texture1, vec2((float(idx) + 0.5) / 256.0, 0.5));
	if (texelColor.a < 0.01)
		discard;

	finalColor = texelColor * colDiffuse * fragColor * CellLight();
}
