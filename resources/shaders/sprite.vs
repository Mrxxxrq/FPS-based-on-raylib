#version 330

in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;

uniform mat4 mvp;

out vec2 fragTexCoord;
out vec4 fragColor;
out float fragDepth;

void main()
{
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    vec4 clip = mvp * vec4(vertexPosition, 1.0);
    gl_Position = clip;
    fragDepth = clip.w;
}
