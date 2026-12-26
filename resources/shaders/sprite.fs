#version 330

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec4 tint;
uniform vec4 uvRect;
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;
uniform float fogDensity;
uniform float alphaCut;

in vec2 fragTexCoord;
in vec4 fragColor;
in float fragDepth;

out vec4 finalColor;

void main()
{
    vec2 uv = uvRect.xy + fragTexCoord * uvRect.zw;
    vec4 tex = texture(texture0, uv);
    if (tex.a < alphaCut) discard;
    vec3 c = tex.rgb * fragColor.rgb * colDiffuse.rgb * tint.rgb;
    float f = clamp((fragDepth - fogStart) / max(fogEnd - fogStart, 0.001), 0.0, 1.0);
    c = mix(c, fogColor, f * fogDensity);
    finalColor = vec4(c, 1.0);
}
