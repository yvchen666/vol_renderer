#version 450 core

// Front-to-back DVR with transfer function lookup table.
// Ray cast from a screen-space quad through a unit cube volume.

in vec2 vUV;

uniform sampler3D  uVolume;
uniform sampler1D  uTF;
uniform mat4       uInvRot;   // inverse rotation for view direction
uniform float      uAspect;   // width/height

out vec4 fragColor;

// Ray-AABB intersection (unit cube [0,1]^3)
bool rayAABB(vec3 ro, vec3 rd, out float tMin, out float tMax)
{
    vec3 invD = 1.0 / rd;
    vec3 t0   = (vec3(0.0) - ro) * invD;
    vec3 t1   = (vec3(1.0) - ro) * invD;
    vec3 tNear = min(t0, t1);
    vec3 tFar  = max(t0, t1);
    tMin = max(max(tNear.x, tNear.y), tNear.z);
    tMax = min(min(tFar.x,  tFar.y),  tFar.z);
    return tMax >= max(tMin, 0.0);
}

void main()
{
    // Ray origin: outside the unit cube looking at its centre
    vec3 eye = vec3(0.5, 0.5, -2.0);
    // Ray direction through this pixel
    vec2 ndc = vUV * 2.0 - 1.0;
    ndc.x *= uAspect;
    vec3 rdLocal = normalize(vec3(ndc * 0.4, 1.0));  // fov ~= 44 deg

    // Apply inverse rotation to transform ray into volume space
    vec3 ro = (uInvRot * vec4(eye,    1.0)).xyz + vec3(0.0,0.0,2.0); // re-offset
    vec3 rd = normalize((uInvRot * vec4(rdLocal, 0.0)).xyz);

    // Re-centre: orbit around volume centre [0.5, 0.5, 0.5]
    ro = vec3(0.5) + (uInvRot * vec4(eye - vec3(0.5), 0.0)).xyz;
    rd = normalize((uInvRot * vec4(rdLocal, 0.0)).xyz);

    float tMin, tMax;
    if (!rayAABB(ro, rd, tMin, tMax)) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    tMin = max(tMin, 0.0);

    // Front-to-back compositing
    vec4  accum = vec4(0.0);
    const int STEPS = 128;
    float dt = (tMax - tMin) / float(STEPS);

    for (int i = 0; i < STEPS; ++i)
    {
        float t = tMin + (float(i) + 0.5) * dt;
        vec3  p = ro + t * rd;

        // Sample volume
        float density = texture(uVolume, p).r;

        // Lookup TF
        vec4 tfSample = texture(uTF, density);

        // Opacity correction for step size
        float alpha = 1.0 - pow(1.0 - tfSample.a, dt * 200.0);
        alpha = clamp(alpha, 0.0, 1.0);

        // Pre-multiplied alpha front-to-back compositing
        vec3 col = tfSample.rgb * alpha;
        accum.rgb += (1.0 - accum.a) * col;
        accum.a   += (1.0 - accum.a) * alpha;

        if (accum.a > 0.98) break;
    }

    // Composite over dark background
    vec3 bg = vec3(0.06, 0.06, 0.08);
    vec3 final = accum.rgb + (1.0 - accum.a) * bg;
    fragColor = vec4(final, 1.0);
}
