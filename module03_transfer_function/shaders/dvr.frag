#version 450 core

in  vec3 vPos;
out vec4 fragColor;

uniform sampler3D uVolume;    // 单元 0：体数据 GL_R32F
uniform sampler2D uTF;        // 单元 1：传递函数纹理 256×1 GL_RGBA8
uniform vec3      uCameraPos; // 相机在纹理空间中的位置

// ── 光线与 [0,1]³ AABB 相交 ───────────────────────────────────────────────────
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;
    vec3 t0 = min(tMin, tMax);
    vec3 t1 = max(tMin, tMax);
    float tEntry = max(max(t0.x, t0.y), t0.z);
    float tExit  = min(min(t1.x, t1.y), t1.z);
    return vec2(tEntry, tExit);
}

bool inBounds(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0.0))) &&
           all(lessThanEqual(p, vec3(1.0)));
}

void main()
{
    const float STEP_SIZE = 1.0 / 128.0;
    const int   MAX_STEPS = 512;

    vec3 rayDir = normalize(vPos - uCameraPos);

    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);
    float tExit  = t.y;
    if (tEntry >= tExit) discard;

    vec3  pos       = uCameraPos + rayDir * (tEntry + STEP_SIZE * 0.5);
    vec4  accColor  = vec4(0.0);  // 前向合成累积颜色（预乘 alpha）
    float accAlpha  = 0.0;        // 累积不透明度

    for (int i = 0; i < MAX_STEPS; ++i)
    {
        if (!inBounds(pos)) break;

        // 采样体密度
        float density = texture(uVolume, pos).r;

        if (density > 0.001) {
            // 用密度查找传递函数（1D 查找表）
            // uTF 是 256×1 纹理，用 (density, 0.5) 采样
            vec4 tf = texture(uTF, vec2(density, 0.5));

            // 根据步长调整不透明度（步长缩放，避免步长影响整体外观）
            float stepAlpha = 1.0 - pow(1.0 - tf.a, STEP_SIZE * 200.0);

            // Over 合成（前向，从前到后）：
            //   color  += tf.rgb * tf.a * (1 - accAlpha)
            //   alpha  += tf.a * (1 - accAlpha)
            accColor += vec4(tf.rgb * stepAlpha * (1.0 - accAlpha), 0.0);
            accAlpha += stepAlpha * (1.0 - accAlpha);

            // Early exit
            if (accAlpha >= 0.99) {
                accAlpha = 0.99;
                break;
            }
        }

        pos += rayDir * STEP_SIZE;
    }

    // 输出预乘 alpha 的颜色
    fragColor = vec4(accColor.rgb, accAlpha);
}
