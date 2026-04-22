# Module 02 — Ray Casting 光线投射核心算法

## 学习目标

完成本模块后，你将能够：

1. 理解 Ray Casting、Ray Marching、Ray Tracing 三者的区别与联系
2. 用 GPU Fragment Shader 实现完整的光线投射算法
3. 推导并实现光线与 AABB 包围盒的参数化相交计算
4. 实现轨道相机（Orbit Camera）支持鼠标交互旋转
5. 理解 Early Exit 和步长选择对质量/性能的影响

---

## 1. 三种"光线"算法的区别

这三个名词经常被混淆，但它们有本质区别：

### Ray Tracing（光线追踪）

光线追踪是一种**全局光照**算法，模拟光在场景中的完整传播路径：
- 从相机发射光线，追踪与几何体的精确相交
- 计算反射、折射、阴影、全局光照
- 每条光线可以递归生成二次光线
- 适用于渲染不透明几何体，注重光照物理精确性

### Ray Marching（光线步进）

光线步进是一种**通用步进方法**：
- 沿光线方向以固定或可变步长推进
- 常用于渲染隐式曲面（SDF Sphere Tracing）、体积雾等
- 不需要解析相交方程，只需采样标量场
- 体渲染中的"Ray Marching"特指对体积数据的步进采样

### Ray Casting（光线投射）

光线投射是**体渲染**中的标准方法：
- 与 Ray Marching 相似，但特指对体积数据（3D 纹理）的采样
- 每条光线穿越 3D 体数据，在路径上积累密度/颜色/不透明度
- 目标是生成体积的投影视图（如 CT 体绘制）
- 本模块实现的就是这个算法

```
Ray Tracing:  光线 → 几何相交 → 光照计算 → 递归反射
Ray Marching: 光线 → 步进 → SDF 采样 → 最近表面
Ray Casting:  光线 → 步进 → 体素采样 → 密度积累
```

---

## 2. 包围盒入射/出射点计算

### 2.1 参数化光线方程

空间中一条光线可以用参数方程表示：
```
P(t) = origin + t * direction    (t ≥ 0)
```
- `origin`：光线起点（相机位置）
- `direction`：单位方向向量
- `t`：参数（距离），t=0 在起点，t>0 在前方

### 2.2 与轴对齐包围盒（AABB）的相交

对于 AABB = `[xMin, xMax] × [yMin, yMax] × [zMin, zMax]`（本模块为 `[0,1]³`）

对 X 轴：光线在 x=0 平面处的参数 t：
```
P(t).x = origin.x + t * dir.x = 0
=> t_x_min = (0 - origin.x) / dir.x
```

同理 x=1：
```
t_x_max = (1 - origin.x) / dir.x
```

注意：若 `dir.x < 0`，则 `t_x_min > t_x_max`，需要 swap。

三个轴全部计算后：
```
tEntry = max(t_x_min, t_y_min, t_z_min)   // 进入包围盒的 t
tExit  = min(t_x_max, t_y_max, t_z_max)   // 离开包围盒的 t
```

如果 `tEntry > tExit`，光线未相交包围盒。

```
图示（2D XY 平面）：

y=1 ┌────────────────┐
    │     AABB       │
    │                │
y=0 └────────────────┘
   x=0              x=1

    ×──────────────────────────→ 光线
    origin                     direction →

    │←── tEntry 在 x=0 处 ──→│← tExit 在 x=1 处
```

GLSL 实现（着色器中）：
```glsl
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;

    vec3 t0 = min(tMin, tMax);  // 自动处理方向符号
    vec3 t1 = max(tMin, tMax);

    float tEntry = max(max(t0.x, t0.y), t0.z);
    float tExit  = min(min(t1.x, t1.y), t1.z);

    return vec2(tEntry, tExit);
}
```

### 2.3 为什么不用入射/出射两个 Pass？

经典方案是：
1. Pass 1：渲染背面，写出射点坐标到 FBO
2. Pass 2：渲染正面，从 FBO 读入射点，执行光线步进

本模块采用**单 Pass + 解析相交**方案：
- 只渲染包围盒正面（出射点）
- Fragment Shader 内用 `intersectAABB` 解析计算入射点
- 优点：代码简单，少一个 Pass，少一个 FBO

---

## 3. Ray Casting 算法流程

```mermaid
flowchart TD
    A[Fragment Shader 入口\n当前片段 = 出射点 vPos] --> B[计算光线方向\nrayDir = normalize\(vPos - cameraPos\)]
    B --> C[光线与 AABB 相交\nintersectAABB → tEntry, tExit]
    C --> D{tEntry < tExit?}
    D -->|否| E[discard 丢弃片段]
    D -->|是| F[初始位置\npos = origin + rayDir * tEntry]
    F --> G[步进循环]
    G --> H[采样体纹理\ndensity = texture\(uVolume, pos\).r]
    H --> I[积累不透明度\naccum += density * step * scale]
    I --> J{越界\n或 accum > 0.99?}
    J -->|是| K[输出颜色\nfragColor = vec4\(accum\)]
    J -->|否| L[推进位置\npos += rayDir * step]
    L --> G
```

---

## 4. 步进策略

### 4.1 固定步长

```glsl
const float STEP_SIZE = 1.0 / 128.0;  // 每步 1/128 体空间单位
```

优点：简单，实现容易
缺点：在空白区域浪费步数，在密集区域可能步长太大丢失细节

### 4.2 自适应步长（进阶）

```glsl
// 空白区域大步，密集区域小步
float adaptiveStep = mix(STEP_SIZE * 4.0, STEP_SIZE * 0.25, density);
```

### 4.3 步长与采样质量的关系

- 步长过大：欠采样，出现"阶梯"伪影
- 步长过小：过采样，性能下降，但质量提升
- Nyquist 采样定理：步长应小于最小细节尺寸的 1/2

对于 64³ 体数据：
- 体素大小 = 1/64 ≈ 0.0156
- 理论最小步长 ≈ 0.0078（约 1/128）
- 本模块步长 = 1/128，恰好满足 Nyquist

---

## 5. 完整着色器代码讲解

### 5.1 顶点着色器（raycast.vert）

```glsl
#version 450 core
layout(location = 0) in vec3 aPos;  // 包围盒顶点 [0,1]³
uniform mat4 uMVP;
out vec3 vPos;  // 纹理空间坐标，插值后即出射点

void main()
{
    vPos = aPos;                         // 直接传递纹理空间坐标
    gl_Position = uMVP * vec4(aPos, 1.0);
}
```

关键点：包围盒顶点坐标就是体纹理坐标（都在 `[0,1]³`），无需额外转换。
插值后的 `vPos` 就是光线与包围盒正面的出射点。

### 5.2 片段着色器（raycast.frag）

完整逻辑：

```glsl
void main()
{
    // 1. 光线方向
    vec3 rayDir = normalize(vPos - uCameraPos);

    // 2. 入射/出射参数
    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);  // 相机在体内时，入射点就是相机位置
    float tExit  = t.y;
    if (tEntry >= tExit) discard;   // 未相交

    // 3. 步进
    vec3  pos  = uCameraPos + rayDir * (tEntry + STEP_SIZE * 0.5);
    float accum = 0.0;

    for (int i = 0; i < MAX_STEPS; ++i) {
        if (!inBounds(pos)) break;

        float density = texture(uVolume, pos).r;
        accum += density * STEP_SIZE * DENSITY_SCALE;

        if (accum >= 0.99) { accum = 0.99; break; }

        pos += rayDir * STEP_SIZE;
    }

    fragColor = vec4(vec3(accum), 1.0);
}
```

`tEntry + STEP_SIZE * 0.5`：半步偏移，避免从入射面本身开始采样（可能有浮点误差）。

---

## 6. 轨道相机实现

```cpp
struct OrbitCamera {
    float yaw, pitch, radius;
    glm::vec3 target;

    glm::vec3 position() const {
        float yr = glm::radians(yaw);
        float pr = glm::radians(pitch);
        // 球坐标 -> 直角坐标
        return target + glm::vec3(
            radius * cos(pr) * sin(yr),
            radius * sin(pr),
            radius * cos(pr) * cos(yr)
        );
    }

    glm::mat4 view() const {
        return glm::lookAt(position(), target, {0,1,0});
    }
};
```

球坐标系：
- `yaw`（偏航角）：水平旋转，绕 Y 轴
- `pitch`（俯仰角）：垂直旋转，限制在 ±89° 防止万向锁
- `radius`：到目标点距离

---

## 7. 性能分析：为什么 GPU 做 Ray Casting 更快

### CPU 方案

- 单线程：每个像素串行计算
- 1920×1080 = ~200 万像素
- 每像素 512 步 × 1 次纹理采样 ≈ 10 亿次操作
- CPU 单核约 1 GFLOPS → **需要 1 秒以上**

### GPU 方案

- 高度并行：每个像素由一个 Fragment Shader 线程处理
- GPU 有数千个并行计算单元
- RTX 3060 Ti 约 5120 CUDA 核心，可同时处理 5120 个像素
- 纹理采样有专用硬件加速（TMU）
- **实际渲染时间：<10ms**

并行度比较：
```
CPU (8核, 16线程):
[像素0][像素1]...[像素15]  ← 同时处理 16 像素
Total: 2M / 16 = 125,000 批次

GPU (5120核):
[像素0][像素1]...[像素5119]  ← 同时处理 5120 像素
Total: 2M / 5120 = 391 批次
加速比 ≈ 320×
```

---

## 8. 常见问题

### 8.1 渲染结果全黑

可能原因：
1. 相机在体外且方向未对准 → 检查 `g_camera.target = {0.5, 0.5, 0.5}`
2. `DENSITY_SCALE` 太小 → 调大到 20.0 试试
3. 着色器编译失败 → 检查控制台错误日志

### 8.2 体渲染出现"切削"平面

**原因**：near plane 裁剪了包围盒。

**解决**：把 near plane 设小，如 `glm::perspective(..., 0.001f, ...)`

### 8.3 旋转时体数据"抖动"

**原因**：相机位置没有精确传递给着色器，或 `uCameraPos` 是模型空间而非纹理空间。

本模块包围盒在 `[0,1]³`，模型矩阵为单位矩阵，相机世界坐标 = 纹理空间坐标，直接传入。
若引入模型变换，需要用 `inverse(model) * vec4(cameraWorld, 1.0)` 转换。

### 8.4 步进步数不够，球体被截断

**原因**：`MAX_STEPS * STEP_SIZE < sqrt(3)`（包围盒对角线长度）。

保证：`MAX_STEPS * STEP_SIZE >= 1.73`（`[0,1]³` 对角线）
当前：`512 * (1/128) = 4.0 > 1.73` ✓

---

## 9. 练习题

### 练习 1：最大密度投影（MIP）

将不透明度积累改为取最大密度：
```glsl
float maxDensity = 0.0;
// 在步进循环中：
maxDensity = max(maxDensity, density);
fragColor = vec4(vec3(maxDensity), 1.0);
```
MIP（Maximum Intensity Projection）是医学影像中常用的观察方式，骨骼等高密度结构特别清晰。

### 练习 2：添加颜色映射

将灰度改为颜色渐变，根据密度映射到蓝→黄色：
```glsl
vec3 col = mix(vec3(0.1, 0.1, 0.8), vec3(1.0, 0.9, 0.0), accumulated);
fragColor = vec4(col, 1.0);
```

### 练习 3：Jittering 抗锯齿

在步进起始位置添加随机偏移，消除"同心环"伪影：
```glsl
// 用片段坐标生成伪随机数
float jitter = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
vec3 pos = origin + rayDir * (tEntry + STEP_SIZE * jitter);
```

### 练习 4：早期跳过（Empty Space Skipping）

检测到密度为0时跳过多步：
```glsl
if (density < 0.001) {
    pos += rayDir * STEP_SIZE * 4.0;  // 空白区域大步前进
    continue;
}
// 有内容时正常步进
pos += rayDir * STEP_SIZE;
```

---

## 10. 参考资料

- [Engel, K. et al. "Real-Time Volume Graphics" (2006)](http://www.real-time-volume-graphics.org/)
- [GPU Gems: Volume Rendering Techniques](https://developer.nvidia.com/gpugems/gpugems/part-vi-beyond-triangles/chapter-39-volume-rendering-techniques)
- [AABB Intersection - Ingo Wald's method](https://www.iquilezles.org/www/articles/boxfunctions/boxfunctions.htm)
- [Scratchapixel: Volume Rendering](https://www.scratchapixel.com/lessons/3d-basic-rendering/volume-rendering-for-developers)
