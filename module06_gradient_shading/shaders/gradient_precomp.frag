#version 450 core

in  vec3 vPos;
out vec4 fragColor;

uniform sampler3D uVolume;    // GL_R32F 密度
uniform sampler1D uTF;        // GL_RGBA8 传递函数
uniform sampler3D uGradient;  // GL_RGBA16F 预计算梯度 (gx,gy,gz,mag)
uniform vec3      uCameraPos;
uniform vec3      uLightPos;
uniform vec3      uSpacing;   // 各向异性体素间距（修正实时梯度用）
uniform int       uLighting;  // 1=开启光照
uniform int       uSteps;
uniform int       uUsePrecomp; // 1=使用预计算梯度纹理, 0=实时中心差分

// ── AABB 相交 ─────────────────────────────────────────────────────────────────
bool inBounds(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0.0))) && all(lessThanEqual(p, vec3(1.0)));
}

vec2 intersectAABB(vec3 origin, vec3 dir)
{
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;
    vec3 t0   = min(tMin, tMax);
    vec3 t1   = max(tMin, tMax);
    return vec2(max(max(t0.x, t0.y), t0.z),
                min(min(t1.x, t1.y), t1.z));
}

// ── 实时中心差分梯度（含各向异性修正）───────────────────────────────────────
vec3 computeGradientRT(vec3 pos)
{
    float eps = 1.0 / 64.0;
    float dx = texture(uVolume, pos + vec3(eps, 0, 0)).r
             - texture(uVolume, pos - vec3(eps, 0, 0)).r;
    float dy = texture(uVolume, pos + vec3(0, eps, 0)).r
             - texture(uVolume, pos - vec3(0, eps, 0)).r;
    float dz = texture(uVolume, pos + vec3(0, 0, eps)).r
             - texture(uVolume, pos - vec3(0, 0, eps)).r;
    // 各向异性修正：除以体素间距（归一化后间距已隐含在 UV 中，这里修正方向比例）
    return vec3(dx / uSpacing.x, dy / uSpacing.y, dz / uSpacing.z);
}

// ── 预计算梯度查表 ────────────────────────────────────────────────────────────
vec3 computeGradientPrecomp(vec3 pos)
{
    vec4 g = texture(uGradient, pos);
    return g.xyz;  // 已归一化（见 gradient_volume.h）
}

// ── Blinn-Phong 光照 ──────────────────────────────────────────────────────────
vec3 blinnPhong(vec3 normal, vec3 viewDir, vec3 lightDir, vec3 baseColor)
{
    vec3 ambient  = 0.15 * baseColor;
    float diff    = max(dot(normal, lightDir), 0.0);
    vec3 diffuse  = diff * baseColor;
    vec3 halfVec  = normalize(lightDir + viewDir);
    float spec    = pow(max(dot(normal, halfVec), 0.0), 32.0);
    vec3 specular = spec * vec3(0.4);
    return ambient + diffuse + specular;
}

void main()
{
    vec3 rayDir = normalize(vPos - uCameraPos);
    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);
    float tExit  = t.y;
    if (tEntry >= tExit) discard;

    float stepSize = (tExit - tEntry) / float(uSteps);
    vec3  pos      = uCameraPos + rayDir * (tEntry + stepSize * 0.5);
    vec3  viewDir  = -rayDir;

    vec4 accumulated = vec4(0.0);

    for (int i = 0; i < uSteps; ++i)
    {
        if (!inBounds(pos)) { pos += rayDir * stepSize; continue; }

        float density  = texture(uVolume, pos).r;
        vec4  tfColor  = texture(uTF, density);

        float refStep      = 1.0 / 256.0;
        float alphaCorrected = 1.0 - pow(max(1.0 - tfColor.a, 0.0),
                                          stepSize / refStep);
        alphaCorrected = clamp(alphaCorrected, 0.0, 1.0);

        vec3 color = tfColor.rgb;

        if (uLighting == 1 && alphaCorrected > 0.01)
        {
            // 选择梯度来源
            vec3 grad;
            if (uUsePrecomp == 1)
                grad = computeGradientPrecomp(pos);
            else
                grad = computeGradientRT(pos);

            float gradLen = length(grad);
            if (gradLen > 0.001) {
                vec3 normal   = grad / gradLen;
                // 双面法线：确保朝向视点
                if (dot(normal, viewDir) < 0.0) normal = -normal;
                vec3 lDir = normalize(uLightPos - pos);
                color = blinnPhong(normal, viewDir, lDir, tfColor.rgb);
            }
        }

        // Over 合成（前到后）
        accumulated.rgb += color * alphaCorrected * (1.0 - accumulated.a);
        accumulated.a   += alphaCorrected * (1.0 - accumulated.a);

        if (accumulated.a >= 0.99) break;
        pos += rayDir * stepSize;
    }

    vec3 bgColor  = vec3(0.05, 0.05, 0.1);
    vec3 finalRGB = accumulated.rgb + bgColor * (1.0 - accumulated.a);
    fragColor = vec4(finalRGB, 1.0);
}
