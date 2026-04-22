#version 450 core

out vec4 FragColor;

uniform sampler3D uVolume;      // unit 0: raw volume [0,1]
uniform sampler2D uTF;          // unit 1: transfer function (rgba)
uniform sampler3D uMinMaxTex;   // unit 3: minmax brick texture (RG = min,max)

uniform vec3  uCamPos;          // camera position in object space
uniform mat4  uInvModel;        // inverse model matrix
uniform float uStepSize;        // ray march step size (normalized)
uniform float uTFMinThreshold;  // density below this = transparent, skip brick
uniform bool  uUseAccel;        // toggle acceleration
uniform float uBrickSizeNorm;   // brick size in normalized [0,1] space

in vec3 vRayEntry;  // ray entry point (object space, from back-face geometry)

// ---------------------------------------------------------------------------
// Compute ray direction from camera to entry point (both in object space)
// ---------------------------------------------------------------------------
void main() {
    vec3 rayDir = normalize(vRayEntry - uCamPos);
    vec3 pos    = vRayEntry;

    vec4  accum  = vec4(0.0);
    float alpha  = 0.0;
    int   steps  = 0;
    int   skipped = 0;

    for (int i = 0; i < 1024; ++i) {
        // Bounds check: stay within [0,1]^3
        if (any(lessThan(pos, vec3(0.0))) || any(greaterThan(pos, vec3(1.0))))
            break;

        // ---- Empty Space Skipping ----
        if (uUseAccel) {
            vec2 mm = texture(uMinMaxTex, pos).rg;  // .r = min, .g = max
            if (mm.g < uTFMinThreshold) {
                // Skip the entire brick: advance by brickSizeNorm
                pos += rayDir * uBrickSizeNorm;
                skipped++;
                continue;
            }
        }

        float density = texture(uVolume, pos).r;
        vec4  tfColor = texture(uTF, vec2(density, 0.5));

        // Front-to-back compositing
        float a = tfColor.a * uStepSize * 200.0;
        accum.rgb += (1.0 - alpha) * a * tfColor.rgb;
        alpha     += (1.0 - alpha) * a;
        steps++;

        // ---- Early Ray Termination ----
        if (alpha > 0.99) break;

        pos += rayDir * uStepSize;
    }

    // Write step stats to alpha channel of a secondary output is non-trivial;
    // instead we store them via a custom out variable trick — here we just
    // output the composited color.
    FragColor = vec4(accum.rgb, alpha);
}
