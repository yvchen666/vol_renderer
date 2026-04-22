#version 450 core

layout(location = 0) in vec2 aPos;  // clip-space quad [-1,1]

uniform mat4 uSliceMat;

out vec3 vTexCoord;

void main()
{
    // Map clip-space [-1,1]^2 to texture coordinates via the slice matrix.
    // uSliceMat encodes which plane and at which depth to sample.
    vec4 tc = uSliceMat * vec4(aPos, 0.0, 1.0);
    vTexCoord = tc.xyz;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
