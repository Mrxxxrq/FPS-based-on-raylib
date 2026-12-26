#version 330

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec4 tint;
uniform vec3 propSize;
uniform float localMap;
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;
uniform float fogDensity;

in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragLocalPos;
in vec3 fragLocalNormal;
in float fragDepth;

out vec4 finalColor;

void main()
{
    vec2 uv = fragTexCoord;
    if (localMap > 0.5) {
        /* Box props keep one shared unit cube mesh, so derive the UVs from
         * the local position: one texture tile per 1.1 m, projected along the
         * dominant face normal.  This stops tall pillars and wide altars from
         * smearing a single texture over the whole face. */
        vec3 p = (fragLocalPos + 0.5) * propSize;
        vec3 n = abs(fragLocalNormal);
        if (n.x >= n.y && n.x >= n.z) uv = vec2(p.z, -p.y);
        else if (n.y >= n.x && n.y >= n.z) uv = vec2(p.x, p.z);
        else uv = vec2(p.x, -p.y);
        uv /= 1.1;
    }
    vec4 tex = texture(texture0, uv);
    vec3 c = tex.rgb * fragColor.rgb * colDiffuse.rgb * tint.rgb;
    float f = clamp((fragDepth - fogStart) / max(fogEnd - fogStart, 0.001), 0.0, 1.0);
    c = mix(c, fogColor * tint.rgb, f * fogDensity);
    finalColor = vec4(c, tex.a);
}
