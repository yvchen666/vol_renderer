#version 450 core

// Simple DVR fragment shader: samples along a fixed Z ray for the 3-D viewport.
// This is a maximum-intensity projection (MIP) variant used as a quick 3-D overview.

in vec3 vTexCoord;  // Not used for DVR; ray is cast per fragment from clip coords

uniform sampler3D uVolume;
uniform float uWCenter;
uniform float uWWidth;

out vec4 fragColor;

float applyWL(float v) {
    float lo = uWCenter - uWWidth * 0.5;
    float hi = uWCenter + uWWidth * 0.5;
    return clamp((v - lo) / (hi - lo), 0.0, 1.0);
}

// Simple MIP along Z axis for the 3-D overview viewport
void main()
{
    // vTexCoord.xy comes from slice matrix (identity for DVR).
    // We reconstruct tex-XY from gl_FragCoord or just reuse vTexCoord
    // The slice matrix is identity so vTexCoord = (aPos*0.5+0.5, 0.5) roughly
    // We use a different approach: cast a ray along Z
    vec2 uv = vTexCoord.xy;  // [0,1] range after identity mat

    // If out of bounds, black
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // MIP ray along Z
    float maxVal = 0.0;
    const int STEPS = 64;
    for (int i = 0; i < STEPS; ++i) {
        float z = (float(i) + 0.5) / float(STEPS);
        float v = texture(uVolume, vec3(uv, z)).r;
        maxVal = max(maxVal, v);
    }

    float mapped = applyWL(maxVal);

    // Tint MIP in blue-white for visual distinction from 2D views
    vec3 col = mix(vec3(0.1, 0.2, 0.5), vec3(1.0), mapped);
    fragColor = vec4(col, 1.0);
}
