#version 330

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec4 tint;
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;
uniform float fogDensity;

in vec2 fragTexCoord;
in vec4 fragColor;
in float fragDepth;

out vec4 finalColor;

void main()
{
    vec4 tex = texture(texture0, fragTexCoord);
    vec3 c = tex.rgb * fragColor.rgb * colDiffuse.rgb * tint.rgb;
    float f = clamp((fragDepth - fogStart) / max(fogEnd - fogStart, 0.001), 0.0, 1.0);
    c = mix(c, fogColor * tint.rgb, f * fogDensity);
    finalColor = vec4(c, tex.a);
}
