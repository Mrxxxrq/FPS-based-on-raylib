#version 330

// World v2 fragment stage
//  * albedo texture0 × material/prop tint
//  * normal map texture2 (tangent space from per-vertex tangents)
//  * up to MAX_LIGHTS dynamic point lights: windowed attenuation, Lambert diffuse,
//    Blinn-Phong specular with roughness → shininess and metalness → F0
//  * hemisphere ambient (sky / ground), emissive term, exposure tone mapping
//  * linear depth fog

#define MAX_LIGHTS 64

uniform sampler2D texture0;
uniform sampler2D texture2;
uniform vec4 colDiffuse;
uniform vec4 tint;          // material tint (× optional extra tint)
uniform vec4 matParams;     // x roughness, y metalness, z normalStrength, w emissive

uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;
uniform float fogDensity;
uniform vec3 ambientSky;
uniform vec3 ambientGround;
uniform vec3 keyDir;        // direction towards the cool key/skylight
uniform vec3 keyColor;
uniform vec3 cameraPos;
uniform float exposure;
uniform int lightCount;
uniform vec4 lightPosRadius[MAX_LIGHTS];   // xyz position, w radius
uniform vec4 lightColor[MAX_LIGHTS];       // rgb = colour * intensity

in vec2 fragTexCoord;
in vec3 fragWorldPos;
in vec3 fragNormal;
in vec3 fragTangent;
in float fragTangentW;
in float fragDepth;

out vec4 finalColor;

void main()
{
    vec4 albedo = texture(texture0, fragTexCoord) * colDiffuse * tint;
    vec3 albedoRGB = albedo.rgb;

    vec3 N = normalize(fragNormal);
    float normalStrength = matParams.z;
    if (normalStrength > 0.001)
    {
        vec3 nm = texture(texture2, fragTexCoord).xyz * 2.0 - 1.0;
        nm.xy *= normalStrength;
        vec3 T = normalize(fragTangent - N * dot(N, fragTangent));
        vec3 B = cross(N, T) * fragTangentW;
        N = normalize(T * nm.x + B * nm.y + N * nm.z);
    }

    vec3 V = normalize(cameraPos - fragWorldPos);
    float roughness = clamp(matParams.x, 0.04, 1.0);
    float metalness = clamp(matParams.y, 0.0, 1.0);

    vec3 diffuseAlbedo = albedoRGB * (1.0 - metalness);
    vec3 F0 = mix(vec3(0.04), albedoRGB, metalness);
    float shininess = mix(220.0, 8.0, roughness);
    float specStrength = mix(1.6, 0.12, roughness);

    vec3 ambient = mix(ambientGround, ambientSky, 0.5 + 0.5 * N.y);
    vec3 color = diffuseAlbedo * ambient;

    // soft directional key light: gives form to faces that no torch reaches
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
        float r2 = radius * radius;
        if (dist2 >= r2) continue;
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

    // emissive surfaces (stained glass, etc.) do not depend on lights
    color += albedoRGB * matParams.w;

    // filmic-ish exposure roll-off, then fog
    color = 1.0 - exp(-color * exposure);
    float f = clamp((fragDepth - fogStart) / max(fogEnd - fogStart, 0.001), 0.0, 1.0);
    color = mix(color, fogColor, f * fogDensity);
    finalColor = vec4(color, albedo.a);
}
