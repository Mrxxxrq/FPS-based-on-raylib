#version 330

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float time;
uniform float damageFlash;
uniform float lowHealth;
uniform float muzzle;

in vec2 fragTexCoord;
in vec4 fragColor;

out vec4 finalColor;

float bayer4(vec2 p)
{
    int x = int(mod(p.x, 4.0));
    int y = int(mod(p.y, 4.0));
    int idx = x + y * 4;
    float m[16] = float[16](
        0.0, 8.0, 2.0, 10.0,
        12.0, 4.0, 14.0, 6.0,
        3.0, 11.0, 1.0, 9.0,
        15.0, 7.0, 13.0, 5.0);
    return m[idx] / 16.0;
}

float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    vec2 uv = fragTexCoord;
    vec3 c = texture(texture0, uv).rgb;

    // 15/16-bit console style ordered dithering (5 bits per channel)
    vec2 ip = floor(uv * vec2(640.0, 400.0));
    float threshold = bayer4(ip) - 0.5;
    float levels = 31.0;
    c = floor(clamp(c, 0.0, 1.0) * levels + threshold * 0.90 + 0.5) / levels;

    // early-3D colour grade: slightly cool shadows, warm highlights
    c = pow(max(c, 0.0), vec3(0.95, 0.97, 1.02));
    c = (c - 0.5) * 1.09 + 0.5;
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(lum), c, 1.08);

    // CRT-ish scanlines tied to the 2x upscaled output rows
    float sl = 0.935 + 0.065 * step(1.0, mod(gl_FragCoord.y, 2.0));
    c *= sl;

    // crt vignette
    vec2 q = uv - 0.5;
    float r = length(q * vec2(1.06, 0.98));
    float vig = smoothstep(0.82, 0.30, r);
    c *= mix(0.50, 1.0, vig);

    // subtle film grain
    float grain = hash12(ip + floor(time * 18.0) * 13.7) - 0.5;
    c += grain * 0.022;

    // muzzle flash lifts the whole frame for one or two frames
    c += vec3(1.0, 0.62, 0.28) * muzzle * (0.10 + 0.42 * smoothstep(0.75, 0.0, r));

    // damage flash from screen edges
    float edge = smoothstep(0.26, 0.72, length(q * vec2(0.96, 1.04)));
    c = mix(c, vec3(0.50, 0.03, 0.03), clamp(damageFlash * edge * 1.25, 0.0, 0.88));
    c = mix(c, vec3(0.34, 0.0, 0.0), clamp(lowHealth * edge * 0.62, 0.0, 0.82));

    finalColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
