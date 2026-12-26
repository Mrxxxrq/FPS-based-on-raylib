#version 330

// Prop fragment stage: triplanar UV for boxes (shared unit cube) / mesh UV for
// cylinders (barrel), normal map, dynamic point lights, soft directional key
// light, hemisphere ambient, fog. Mirrors world.fs.

#define MAX_LIGHTS 64

uniform sampler2D texture0;
uniform sampler2D texture2;
uniform vec4 colDiffuse;
uniform vec4 tint;
uniform vec4 matParams;      // roughness, metalness, normalStrength, emissive
uniform vec3 propSize;
uniform float localMap;      // 0 = round mesh (use mesh UV), 1 = box (triplanar)

uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;
uniform float fogDensity;
uniform vec3 ambientSky;
uniform vec3 ambientGround;
uniform vec3 keyDir;
uniform vec3 keyColor;
uniform vec3 cameraPos;
uniform float exposure;
uniform int lightCount;
uniform vec4 lightPosRadius[MAX_LIGHTS];
uniform vec4 lightColor[MAX_LIGHTS];

in vec2 fragTexCoord;
in vec3 fragLocalPos;
in vec3 fragLocalNormal;
in vec3 fragWorldPos;
in vec3 fragWorldNormal;
in float fragDepth;

out vec4 finalColor;

void main()
{
    vec2 uv = fragTexCoord;
    bool box = localMap > 0.5;
    if (box)
    {
        vec3 p = (fragLocalPos + 0.5) * propSize;
        vec3 n = abs(fragLocalNormal);
        if (n.x >= n.y && n.x >= n.z) uv = vec2(p.z, -p.y);
        else if (n.y >= n.x && n.y >= n.z) uv = vec2(p.x, p.z);
        else uv = vec2(p.x, -p.y);
        uv /= 1.1;
    }

    vec4 albedo = texture(texture0, uv) * colDiffuse * tint;
    vec3 Nbase = normalize(fragWorldNormal);
    vec3 N = Nbase;

    float normalStrength = matParams.z;
    if (box && normalStrength > 0.001)
    {
        // Axis-aligned tangent frame matching the triplanar projection above:
        // ±Z faces: U=+X, V=-Y   ±X faces: U=+Z, V=-Y   ±Y faces: U=+X, V=+Z
        vec3 an = abs(Nbase);
        vec3 T, B;
        if (an.x >= an.y && an.x >= an.z) { T = vec3(0.0, 0.0, 1.0); B = vec3(0.0, -1.0, 0.0); }
        else if (an.y >= an.x && an.y >= an.z) { T = vec3(1.0, 0.0, 0.0); B = vec3(0.0, 0.0, 1.0); }
        else { T = vec3(1.0, 0.0, 0.0); B = vec3(0.0, -1.0, 0.0); }
        vec3 nm = texture(texture2, uv).xyz * 2.0 - 1.0;
        nm.xy *= normalStrength;
        N = normalize(T * nm.x + B * nm.y + Nbase * nm.z);
    }

    vec3 albedoRGB = albedo.rgb;
    vec3 V = normalize(cameraPos - fragWorldPos);
    float roughness = clamp(matParams.x, 0.04, 1.0);
    float metalness = clamp(matParams.y, 0.0, 1.0);
    vec3 diffuseAlbedo = albedoRGB * (1.0 - metalness);
    vec3 F0 = mix(vec3(0.04), albedoRGB, metalness);
    float shininess = mix(220.0, 8.0, roughness);
    float specStrength = mix(1.6, 0.12, roughness);

    vec3 ambient = mix(ambientGround, ambientSky, 0.5 + 0.5 * N.y);
    vec3 color = diffuseAlbedo * ambient;

    // soft directional key light ("moon through a skylight") for form on back faces
    {
        vec3 K = normalize(keyDir);
        float kndl = max(dot(N, K), 0.0);
        color += diffuseAlbedo * keyColor * kndl;
        vec3 Kh = normalize(K + V);
        color += F0 * keyColor * pow(max(dot(N, Kh), 0.0), shininess) * specStrength * kndl * 0.8;
    }

    for (int i = 0; i < lightCount; i++)
    {
        vec3 Lvec = lightPosRadius[i].xyz - fragWorldPos;
        float radius = lightPosRadius[i].w;
        float dist2 = dot(Lvec, Lvec);
        if (dist2 >= radius * radius) continue;
        float dist = sqrt(dist2);
        vec3 L = Lvec / max(dist, 1e-4);
        float win = clamp(1.0 - dist / radius, 0.0, 1.0);
        float att = win * win;
        float ndl = max(dot(N, L), 0.0);
        vec3 radiance = lightColor[i].rgb * (att * 3.6);
        color += diffuseAlbedo * radiance * ndl;

        vec3 H = normalize(L + V);
        float ndh = max(dot(N, H), 0.0);
        float spec = pow(ndh, shininess) * specStrength * ndl;
        color += F0 * radiance * spec * 2.4;
    }

    color += albedoRGB * matParams.w;
    color = 1.0 - exp(-color * exposure);
    float f = clamp((fragDepth - fogStart) / max(fogEnd - fogStart, 0.001), 0.0, 1.0);
    color = mix(color, fogColor, f * fogDensity);
    finalColor = vec4(color, albedo.a);
}
