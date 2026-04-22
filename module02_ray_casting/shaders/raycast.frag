#version 450 core

in  vec3 vPos;       // 插值后的纹理空间坐标（出射点）
out vec4 fragColor;

uniform sampler3D uVolume;     // 3D 体纹理 GL_R32F
uniform vec3      uCameraPos;  // 相机在纹理空间中的位置

// ── 判断坐标是否在体包围盒 [0,1]³ 内 ─────────────────────────────────────────
bool inBounds(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0.0))) &&
           all(lessThanEqual(p, vec3(1.0)));
}

// ── 计算光线与 AABB [0,1]³ 的入射 t 值 ───────────────────────────────────────
// 使用参数方程：t = (plane - origin) / dir
// 返回 (tEntry, tExit)，若 tEntry > tExit 表示未相交
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;

    vec3 t0 = min(tMin, tMax);  // 每个轴上的较小 t（入射）
    vec3 t1 = max(tMin, tMax);  // 每个轴上的较大 t（出射）

    float tEntry = max(max(t0.x, t0.y), t0.z);  // 三个轴上入射 t 的最大值
    float tExit  = min(min(t1.x, t1.y), t1.z);  // 三个轴上出射 t 的最小值

    return vec2(tEntry, tExit);
}

void main()
{
    const float STEP_SIZE  = 1.0 / 128.0;  // 步长（归一化体空间）
    const int   MAX_STEPS  = 512;           // 最大步数
    const float DENSITY_SCALE = 10.0;      // 密度缩放（控制整体不透明度）

    // 光线方向：从相机位置指向当前片段（出射点）
    vec3 rayDir = normalize(vPos - uCameraPos);

    // 计算光线与包围盒的入射/出射参数
    vec2 t = intersectAABB(uCameraPos, rayDir);

    float tEntry = max(t.x, 0.0);  // 入射点（不能是相机后方）
    float tExit  = t.y;

    // 光线与包围盒无交叉，丢弃片段
    if (tEntry >= tExit) {
        discard;
    }

    // 从入射点开始步进
    vec3  pos         = uCameraPos + rayDir * (tEntry + STEP_SIZE * 0.5);
    float accumulated = 0.0;  // 累积不透明度

    for (int i = 0; i < MAX_STEPS; ++i)
    {
        // 越界检查
        if (!inBounds(pos)) break;

        // 采样体纹理
        float density = texture(uVolume, pos).r;

        // 简单前向积累（无光照）
        accumulated += density * STEP_SIZE * DENSITY_SCALE;

        // Early exit：已经完全不透明
        if (accumulated >= 0.99) {
            accumulated = 0.99;
            break;
        }

        pos += rayDir * STEP_SIZE;
    }

    // 灰度输出
    fragColor = vec4(vec3(accumulated), 1.0);
}
