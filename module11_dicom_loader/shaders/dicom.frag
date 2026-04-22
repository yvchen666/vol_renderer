#version 450 core
out vec4 FragColor;

uniform sampler3D uVolume;
uniform sampler2D uTF;
uniform vec3  uCamPos;
uniform float uStepSize;
uniform vec3  uVoxelScale; // spacing correction (spacingX, spacingY, spacingZ)

in vec3 vRayEntry;

void main() {
    vec3 rayDir = normalize(vRayEntry - uCamPos);
    vec3 pos    = vRayEntry;

    vec4  accum = vec4(0.0);
    float alpha = 0.0;

    for (int i = 0; i < 800; ++i) {
        if (any(lessThan(pos, vec3(0.0))) || any(greaterThan(pos, vec3(1.0)))) break;

        float density = texture(uVolume, pos * uVoxelScale).r;
        vec4  tfColor = texture(uTF, vec2(density, 0.5));

        float a = tfColor.a * uStepSize * 150.0;
        accum.rgb += (1.0 - alpha) * a * tfColor.rgb;
        alpha     += (1.0 - alpha) * a;

        if (alpha > 0.99) break;
        pos += rayDir * uStepSize;
    }

    FragColor = vec4(accum.rgb, alpha);
}
