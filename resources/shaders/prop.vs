#version 330

// Props (crates, barrels, pillars, benches, plinths): world-space lighting inputs.
// The fragment stage derives triplanar UVs from local position, exactly like v1,
// but now normals are rotated into world space and the prop receives the same
// normal-mapped dynamic lights as the static world.

in vec3 vertexPosition;
in vec3 vertexNormal;
in vec2 vertexTexCoord;

uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;

out vec2 fragTexCoord;
out vec3 fragLocalPos;
out vec3 fragLocalNormal;
out vec3 fragWorldPos;
out vec3 fragWorldNormal;
out float fragDepth;

void main()
{
    vec4 wp = matModel * vec4(vertexPosition, 1.0);
    fragWorldPos = wp.xyz;
    fragWorldNormal = normalize(mat3(matNormal) * vertexNormal);
    fragLocalPos = vertexPosition;
    fragLocalNormal = vertexNormal;
    fragTexCoord = vertexTexCoord;

    vec4 clip = mvp * vec4(vertexPosition, 1.0);
    gl_Position = clip;
    fragDepth = clip.w;
}
