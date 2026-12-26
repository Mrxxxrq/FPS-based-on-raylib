#version 330

// Radial soft shadow blob rendered with alpha blending. The quad's UV runs 0..1
// in both directions; the squared smoothstep gives a soft penumbra.

uniform float strength;

in vec2 fragUV;
out vec4 finalColor;

void main()
{
    vec2 d = fragUV * 2.0 - 1.0;
    float a = clamp(1.0 - length(d), 0.0, 1.0);
    a = a * a * (3.0 - 2.0 * a);
    finalColor = vec4(0.0, 0.0, 0.0, a * strength);
}
