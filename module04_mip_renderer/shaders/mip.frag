#version 450 core

in  vec3 vPos;
out vec4 fragColor;

uniform sampler3D uVolume;
uniform vec3      uCameraPos;
uniform int       uMode;   // 0=MIP, 1=MinIP, 2=AverageIP
uniform int       uSteps;

// 判断是否在 [0,1]³ 内
bool inBounds(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0.0))) &&
           all(lessThanEqual(p, vec3(1.0)));
}

// 光线与 AABB [0,1]³ 的参数交点
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;
    vec3 t0   = min(tMin, tMax);
    vec3 t1   = max(tMin, tMax);
    float tEntry = max(max(t0.x, t0.y), t0.z);
    float tExit  = min(min(t1.x, t1.y), t1.z);
    return vec2(tEntry, tExit);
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

    // 投影累积变量
    float mipVal     = 0.0;   // MIP: 最大值
    float minipVal   = 1.0;   // MinIP: 最小值
    float sumVal     = 0.0;   // AverageIP: 累积和
    int   validCount = 0;

    for (int i = 0; i < uSteps; ++i)
    {
        if (!inBounds(pos)) { pos += rayDir * stepSize; continue; }

        float density = texture(uVolume, pos).r;

        // MIP
        mipVal = max(mipVal, density);
        // MinIP
        minipVal = min(minipVal, density);
        // AverageIP
        sumVal += density;
        ++validCount;

        pos += rayDir * stepSize;
    }

    float result = 0.0;
    if (uMode == 0) {
        // MIP
        result = mipVal;
    } else if (uMode == 1) {
        // MinIP：将最小值映射为亮度（0=白，1=黑，反转以便观察低密度结构）
        result = 1.0 - minipVal;
    } else {
        // AverageIP
        result = (validCount > 0) ? (sumVal / float(validCount)) : 0.0;
    }

    // MIP 通常以灰度显示，略微增强对比度
    result = pow(result, 0.8);
    fragColor = vec4(vec3(result), 1.0);
}
