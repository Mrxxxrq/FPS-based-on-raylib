#version 330

// Ground contact shadows: a flat unit quad in the XZ plane, transformed into
// place by matModel (scale -> rotate -> translate) and projected by mvp.

in vec3 vertexPosition;
in vec2 vertexTexCoord;

uniform mat4 mvp;

out vec2 fragUV;

void main()
{
    fragUV = vertexTexCoord;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
