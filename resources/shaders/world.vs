#version 330

// World v2 vertex stage: forwards world-space position / normal / tangent so the
// fragment stage can do normal-mapped, per-pixel lighting for static meshes and
// animated door leaves (the model matrix rotates them around their hinges).

in vec3 vertexPosition;
in vec3 vertexNormal;
in vec4 vertexTangent;
in vec2 vertexTexCoord;

uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;

out vec2 fragTexCoord;
out vec3 fragWorldPos;
out vec3 fragNormal;
out vec3 fragTangent;
out float fragTangentW;
out float fragDepth;

void main()
{
    vec4 wp = matModel * vec4(vertexPosition, 1.0);
    fragWorldPos = wp.xyz;
    fragNormal = normalize(mat3(matNormal) * vertexNormal);
    fragTangent = normalize(mat3(matModel) * vertexTangent.xyz);
    fragTangentW = vertexTangent.w;
    fragTexCoord = vertexTexCoord;

    vec4 clip = mvp * vec4(vertexPosition, 1.0);
    gl_Position = clip;
    fragDepth = clip.w;
}
