#version 450 core

in  vec3 vPos;
out vec4 fragColor;

uniform sampler3D uVolume;   // GL_R32F 体密度纹理
uniform sampler1D uTF;       // GL_RGBA8 1D 传递函数
uniform vec3      uCameraPos;
uniform vec3      uLightPos;
uniform int       uLighting; // 1=开启体光照, 0=关闭
uniform int       uSteps;

// ── 包围盒相交 ────────────────────────────────────────────────────────────────
bool inBounds(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0.0))) &&
           all(lessThanEqual(p, vec3(1.0)));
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

// ── 中心差分估计梯度（近似法线）──────────────────────────────────────────────
vec3 estimateGradient(vec3 pos)
{
    // 采样步长约为体素尺寸的两倍（假设 128³ 体，步长 ~1/64）
    float eps = 1.0 / 64.0;
    float dx = texture(uVolume, pos + vec3(eps, 0, 0)).r
             - texture(uVolume, pos - vec3(eps, 0, 0)).r;
    float dy = texture(uVolume, pos + vec3(0, eps, 0)).r
             - texture(uVolume, pos - vec3(0, eps, 0)).r;
    float dz = texture(uVolume, pos + vec3(0, 0, eps)).r
             - texture(uVolume, pos - vec3(0, 0, eps)).r;
    return vec3(dx, dy, dz);
}

// ── Blinn-Phong 光照 ──────────────────────────────────────────────────────────
vec3 blinnPhong(vec3 normal, vec3 viewDir, vec3 lightDir, vec3 baseColor)
{
    // 环境光
    vec3 ambient = 0.15 * baseColor;

    // 漫反射
    float diff   = max(dot(normal, lightDir), 0.0);
    vec3  diffuse = diff * baseColor;

    // 高光（Blinn-Phong 半程向量）
    vec3  halfVec  = normalize(lightDir + viewDir);
    float spec     = pow(max(dot(normal, halfVec), 0.0), 32.0);
    vec3  specular = spec * vec3(0.4);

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

    // Over 合成：从前到后
    vec4  accumulated = vec4(0.0);  // 预乘 alpha 格式 (rgb*a, a)
    vec3  pos         = uCameraPos + rayDir * (tEntry + stepSize * 0.5);

    vec3 viewDir  = -rayDir;
    vec3 lightDir = normalize(uLightPos - pos);  // 近似：每步独立计算方向

    for (int i = 0; i < uSteps; ++i)
    {
        if (!inBounds(pos)) { pos += rayDir * stepSize; continue; }

        float density = texture(uVolume, pos).r;

        // 传递函数查询：density → (r,g,b,a)
        vec4 tfColor = texture(uTF, density);

        // alpha 修正：将 TF 中的 alpha 调整为当前步长
        // 公式: alpha_corrected = 1 - (1 - alpha)^(stepSize / referenceStep)
        // referenceStep = 1/256（TF 设计时的参考步长）
        float refStep = 1.0 / 256.0;
        float alphaCorrected = 1.0 - pow(max(1.0 - tfColor.a, 0.0),
                                          stepSize / refStep);
        alphaCorrected = clamp(alphaCorrected, 0.0, 1.0);

        // 体光照
        vec3 color = tfColor.rgb;
        if (uLighting == 1 && alphaCorrected > 0.01)
        {
            vec3 grad = estimateGradient(pos);
            float gradLen = length(grad);
            if (gradLen > 0.001) {
                vec3 normal   = grad / gradLen;
                vec3 lDir     = normalize(uLightPos - pos);
                color = blinnPhong(normal, viewDir, lDir, tfColor.rgb);
            }
        }

        // Over 合成（前到后，预乘 alpha）
        // dst = dst + src * (1 - dst.a)
        float srcAlpha = alphaCorrected;
        accumulated.rgb += color * srcAlpha * (1.0 - accumulated.a);
        accumulated.a   += srcAlpha * (1.0 - accumulated.a);

        // Early exit：已接近完全不透明
        if (accumulated.a >= 0.99) break;

        pos += rayDir * stepSize;
    }

    // 背景色（深蓝）合成
    vec3 bgColor = vec3(0.05, 0.05, 0.1);
    vec3 finalRGB = accumulated.rgb + bgColor * (1.0 - accumulated.a);
    fragColor = vec4(finalRGB, 1.0);
}
