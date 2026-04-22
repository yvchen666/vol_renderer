#version 450 core

// gradient_debug.frag
// 调试视图：将梯度方向映射为 RGB 颜色，梯度幅值映射为亮度

in  vec3 vPos;
out vec4 fragColor;

uniform sampler3D uVolume;    // GL_R32F 密度
uniform sampler3D uGradient;  // GL_RGBA16F 预计算梯度 (gx,gy,gz,mag)
uniform vec3      uCameraPos;
uniform vec3      uSpacing;   // 各向异性修正（实时梯度模式）
uniform int       uUsePrecomp; // 1=预计算, 0=实时
uniform int       uSteps;

// （其他 uniform 声明，避免链接时 location 缺失，虽然此 shader 不使用）
uniform vec3      uLightPos;
uniform int       uLighting;
uniform sampler1D uTF;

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

// 梯度方向 [-1,1]³ → RGB [0,1]³
vec3 gradientToColor(vec3 g)
{
    return g * 0.5 + 0.5;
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

    // 调试视图：找到第一个"有效"梯度（高幅值）表面，显示其方向颜色
    // 同时用梯度幅值做 Over 合成，展示体内梯度分布
    vec4 accumulated = vec4(0.0);

    for (int i = 0; i < uSteps; ++i)
    {
        if (!inBounds(pos)) { pos += rayDir * stepSize; continue; }

        vec4 gradSample;
        if (uUsePrecomp == 1) {
            gradSample = texture(uGradient, pos);
        } else {
            float eps = 1.0 / 64.0;
            float dx = texture(uVolume, pos + vec3(eps,0,0)).r
                     - texture(uVolume, pos - vec3(eps,0,0)).r;
            float dy = texture(uVolume, pos + vec3(0,eps,0)).r
                     - texture(uVolume, pos - vec3(0,eps,0)).r;
            float dz = texture(uVolume, pos + vec3(0,0,eps)).r
                     - texture(uVolume, pos - vec3(0,0,eps)).r;
            vec3 g = vec3(dx / uSpacing.x, dy / uSpacing.y, dz / uSpacing.z);
            float mag = length(g);
            gradSample = vec4((mag > 0.001 ? g / mag : vec3(0.0)), mag);
        }

        // 梯度幅值作为不透明度权重
        float mag   = gradSample.w;           // 归一化幅值 [0,1]
        float alpha = clamp(mag * 3.0, 0.0, 1.0);  // 放大以便可见

        if (alpha > 0.01) {
            // 梯度方向 → 颜色
            vec3 dirColor = gradientToColor(normalize(gradSample.xyz));
            // 用幅值调制亮度
            vec3 color = dirColor * mag;

            accumulated.rgb += color * alpha * (1.0 - accumulated.a);
            accumulated.a   += alpha * (1.0 - accumulated.a);
        }

        if (accumulated.a >= 0.99) break;
        pos += rayDir * stepSize;
    }

    vec3 bgColor  = vec3(0.05, 0.05, 0.1);
    vec3 finalRGB = accumulated.rgb + bgColor * (1.0 - accumulated.a);
    fragColor = vec4(finalRGB, 1.0);
}
