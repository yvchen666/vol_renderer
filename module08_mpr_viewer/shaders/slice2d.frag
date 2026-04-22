#version 450 core

in vec3 vTexCoord;

uniform sampler3D uVolume;
uniform float uWCenter;
uniform float uWWidth;

out vec4 fragColor;

// Apply window / level mapping
float applyWindowLevel(float raw)
{
    float lo = uWCenter - uWWidth * 0.5;
    float hi = uWCenter + uWWidth * 0.5;
    return clamp((raw - lo) / (hi - lo), 0.0, 1.0);
}

void main()
{
    // Clamp texture coords to [0,1] — border samples are black
    if (any(lessThan(vTexCoord, vec3(0.0))) ||
        any(greaterThan(vTexCoord, vec3(1.0))))
    {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float raw = texture(uVolume, vTexCoord).r;
    float mapped = applyWindowLevel(raw);

    // Greyscale output
    fragColor = vec4(vec3(mapped), 1.0);
}
