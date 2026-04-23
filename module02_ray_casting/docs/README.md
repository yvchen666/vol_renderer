# Module 02 — Ray Casting 光线投射核心算法

## 学习目标

完成本模块后，你将能够：

1. **区分三种光线算法**：清晰说明 Ray Casting、Ray Marching、Ray Tracing 的定义差异、适用场景和计算复杂度，不再混淆这三个概念。
2. **手推 AABB 相交计算**：从参数化光线方程出发，推导与六个平面的 tMin/tMax 计算步骤，并正确处理光线方向分量为零的边界情况。
3. **实现完整 GPU Ray Casting**：在 Fragment Shader 中写出包含 AABB 求交、步进循环、密度积累、Early Exit 的完整体渲染着色器。
4. **理解采样策略的权衡**：能分析固定步长、自适应步长、抖动采样三种方式的优缺点，并根据质量/性能需求选择合适策略。
5. **实现轨道相机（Orbit Camera）**：推导球坐标系到直角坐标系的转换，实现 yaw/pitch 控制，正确限制俯仰角范围。
6. **分析 GPU 并行执行模型**：理解 Fragment Shader 路径的 Warp Divergence 问题，知晓其对体渲染性能的具体影响。
7. **排查常见渲染错误**：能独立诊断全黑、全白、边缘锯齿等常见问题，理解每种错误的根本原因。
8. **掌握 lookAt 矩阵推导**：从相机位置、目标点、上方向三个参数手推视图矩阵（View Matrix）。

---

## 1. Ray Casting vs Ray Marching vs Ray Tracing 详细区别

### 1.1 三者定义和典型应用场景对比

这三个术语在图形学文献中常常被混用，但它们有本质区别：

| 维度 | Ray Tracing | Ray Marching | Ray Casting |
|------|------------|-------------|-------------|
| **核心操作** | 解析几何相交 + 递归 | 沿射线步进采样标量场 | 沿射线步进采样体素数据 |
| **目标场景** | 多边形/几何体场景 | 隐式曲面、SDF、体积雾 | 三维体积数据（CT/MRI/CFD）|
| **光照模型** | 全局光照（反射/折射） | 局部或无光照 | 发射-吸收模型（光学积分）|
| **光线行为** | 递归分叉（反射/折射光线）| 单条光线，无分叉 | 单条光线，无分叉 |
| **相交计算** | 精确解析（三角形/球体/etc.）| 近似步进（SDF 零面）| 步进采样（密度积累）|
| **典型输出** | 照片真实感图像 | 软阴影、体积光、云朵 | CT 体绘制、科学可视化 |
| **代表应用** | 电影级渲染（OptiX/Arnold）| Shadertoy 艺术效果 | 医学影像软件（3D Slicer）|

**Ray Tracing 示意**：
```
相机 → 光线 → 击中三角形 → 生成反射光线 → 击中镜子 → 继续追踪...
                           ↓ 生成折射光线 → 穿透玻璃 → 继续追踪...
                           ↓ 生成阴影光线 → 到达光源？→ 计算光照
```

**Ray Marching 示意（SDF）**：
```
相机 → 光线 → 步进：每步查询 SDF 值 → 步进距离 = SDF 值（最大安全步长）
             → SDF 接近 0 → 找到表面 → 计算法线 → 局部光照
```

**Ray Casting 示意（体渲染）**：
```
相机 → 光线 → 固定步长步进 → 每步采样 3D 纹理 → 获取密度
             → 查传递函数  → 获取颜色+不透明度 → Over 合成
             → 循环直到出界 → 输出积累颜色
```

### 1.2 计算复杂度对比

设场景分辨率 N×N，几何体数量 K，体数据分辨率 M³，步进步数 S：

| 算法 | 时间复杂度（每帧）| 空间复杂度 | 加速结构 |
|------|----------------|-----------|---------|
| Ray Tracing（朴素）| O(N² × K) | O(K) | BVH 可降到 O(N² × log K) |
| Ray Marching（SDF）| O(N² × S) S 自适应 | O(1) | 无（SDF 是解析的）|
| Ray Casting（体渲染）| O(N² × S) S 固定 | O(M³) | 空白跳过可减少 S |

体渲染的性能主要受 **S（步进步数）** 和 **M³（纹理采样开销）** 影响。GPU 的并行架构使得 N² 个像素可以同时处理，但 S 较大时每个像素的计算量仍然可观。

---

## 2. 包围盒（AABB）入射/出射点计算

### 2.1 参数化光线方程

空间中一条光线（半直线）的参数方程：

```
P(t) = origin + t × direction     (t ≥ 0)
```

- `origin`：光线起点（相机在世界空间/纹理空间的位置）
- `direction`：**单位**方向向量（必须归一化，否则 t 值没有物理距离意义）
- `t`：参数（当 direction 为单位向量时，t 等于沿光线的距离）
- t=0 在起点，t>0 在前方，t<0 在后方（相机背后）

### 2.2 与轴对齐包围盒（AABB）的相交推导

**目标**：已知 AABB = `[boxMin, boxMax]`（本模块为 `[0,1]³`），求光线与盒子的入射参数 tEntry 和出射参数 tExit。

**对单轴（以 X 轴为例）的推导**：

光线在 x = boxMin.x 处的参数 t：
```
P(t).x = origin.x + t × dir.x = boxMin.x
=> t_x_near = (boxMin.x - origin.x) / dir.x
```

光线在 x = boxMax.x 处的参数 t：
```
t_x_far = (boxMax.x - origin.x) / dir.x
```

**注意符号**：若 `dir.x > 0`，光线从左到右穿越，则 `t_x_near < t_x_far`。若 `dir.x < 0`，光线从右到左，则 `t_x_near > t_x_far`，需要 swap。

GLSL 中 `min/max` 自动处理 swap：
```glsl
float t_x_near = (0.0 - origin.x) / dir.x;
float t_x_far  = (1.0 - origin.x) / dir.x;
float t_x_min  = min(t_x_near, t_x_far);  // 较小的 t（光线较早到达）
float t_x_max  = max(t_x_near, t_x_far);  // 较大的 t（光线较晚到达）
```

**对所有三轴重复**，得到六个 t 值：

```
t_x_min, t_x_max   (X 方向两个平面)
t_y_min, t_y_max   (Y 方向两个平面)
t_z_min, t_z_max   (Z 方向两个平面)
```

**合并求交**：

光线进入盒子 = 同时进入所有三对平面 → 取三个 tMin 中的**最大值**（最晚进入）：
```
tEntry = max(t_x_min, t_y_min, t_z_min)
```

光线离开盒子 = 离开任意一对平面 → 取三个 tMax 中的**最小值**（最早离开）：
```
tExit = min(t_x_max, t_y_max, t_z_max)
```

**判断相交**：若 `tEntry > tExit`，光线错过了盒子；若 `tExit < 0`，盒子在相机背后。

```
图示（2D XY 平面，光线从左下方向右上方射入）：

y=1 ┌────────────────┐
    │     AABB       │  tEntry = t_y_min（光线先穿过 y=0 平面）
    │    入射点 ×    │
y=0 └──────────────×─┘  tExit = t_x_max（光线后穿出 x=1 平面）
   x=0  方向↗      x=1

tEntry = max(t_x_min, t_y_min) = t_y_min（决定进入点的是 Y 面）
tExit  = min(t_x_max, t_y_max) = t_x_max（决定离开点的是 X 面）
```

### 2.3 处理光线方向分量为 0 的边界情况

若 `dir.x = 0`，则除以零会产生 `±Inf`（IEEE 754 规范），而不是 NaN。此时：
- 若 `origin.x` 在 `[boxMin.x, boxMax.x]` 内：t_x_min = -Inf，t_x_max = +Inf（光线在该轴上永远在盒内）
- 若 `origin.x` 在范围外：t_x_min = +Inf，t_x_max = -Inf（光线在该轴上永远在盒外）

利用 IEEE 754 的 Inf 运算规则：`max(-Inf, ...) = ...`，`min(+Inf, ...) = ...`，不需要特殊处理！

```glsl
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    // boxMin = vec3(0.0)，boxMax = vec3(1.0)
    // 向量除法：逐分量执行
    // dir 分量为 0 时产生 ±Inf，IEEE 754 后续运算自动正确处理
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;

    // min/max 自动处理方向符号（等效于 swap）
    vec3 t0 = min(tMin, tMax);  // 各轴的近平面 t
    vec3 t1 = max(tMin, tMax);  // 各轴的远平面 t

    // tEntry：进入盒子（取三轴近平面中最晚的）
    float tEntry = max(max(t0.x, t0.y), t0.z);
    // tExit：离开盒子（取三轴远平面中最早的）
    float tExit  = min(min(t1.x, t1.y), t1.z);

    return vec2(tEntry, tExit);
}
```

### 2.4 完整 GLSL 实现（含边界情况注释）

```glsl
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    // 计算光线与 AABB 六个面的交点参数 t
    // AABB 为 [0,1]³，因此 boxMin=0，boxMax=1
    vec3 tNear = (vec3(0.0) - origin) / dir;  // 与近平面（x=0,y=0,z=0）的 t
    vec3 tFar  = (vec3(1.0) - origin) / dir;  // 与远平面（x=1,y=1,z=1）的 t

    // min/max 等效于：if (dir < 0) swap(tNear, tFar)
    vec3 tMin = min(tNear, tFar);   // 各轴上，光线先穿过的面的 t
    vec3 tMax = max(tNear, tFar);   // 各轴上，光线后穿过的面的 t

    // 光线进入 AABB：必须穿过所有三轴的近平面
    // 因此取三轴 tMin 中最大的（最后进入的那个面决定入射点）
    float tEntry = max(tMin.x, max(tMin.y, tMin.z));

    // 光线离开 AABB：只需离开任一轴的远平面
    // 因此取三轴 tMax 中最小的（最先离开的面决定出射点）
    float tExit  = min(tMax.x, min(tMax.y, tMax.z));

    // 返回 vec2(tEntry, tExit)
    // 调用方应检查 tEntry < tExit 且 tExit > 0 才相交
    return vec2(tEntry, tExit);
}
```

---

## 3. Ray Casting 算法流程

### 3.1 完整流程图

```mermaid
flowchart TD
    A["Fragment Shader 入口<br/>当前片段对应包围盒出射面上的一点 vPos"] --> B["计算光线方向<br/>rayDir = normalize(vPos - uCameraPos)"]
    B --> C["光线与 AABB 求交<br/>intersectAABB → (tEntry, tExit)"]
    C --> D{"tExit > 0 且<br/>tEntry < tExit?"}
    D -->|否：光线未穿过体| E["discard 丢弃该片段"]
    D -->|是| F["夹取 tEntry<br/>tEntry = max(tEntry, 0.0)<br/>（相机在体内时从相机位置开始）"]
    F --> G["计算步进起点<br/>pos = origin + rayDir × (tEntry + STEP×0.5)"]
    G --> H["初始化积累量<br/>accum = 0.0"]
    H --> I{"是否在体内<br/>inBounds(pos)?"}
    I -->|否：已出界| K["输出颜色<br/>fragColor = vec4(accum)"]
    I -->|是| J["采样体纹理<br/>density = texture(uVolume, pos).r"]
    J --> L["积累不透明度<br/>accum += density × STEP × SCALE"]
    L --> M{"Early Exit?<br/>accum ≥ 0.99?"}
    M -->|是：已不透明| K
    M -->|否| N["推进步进位置<br/>pos += rayDir × STEP"]
    N --> I
```

### 3.2 伪代码总览

```
输入：当前片段的包围盒坐标 vPos，相机位置 uCameraPos

1. 计算光线方向：dir = normalize(vPos - cameraPos)
2. AABB 求交：(tEntry, tExit) = intersectAABB(cameraPos, dir)
3. 如果不相交（tEntry ≥ tExit）或体在相机后（tExit ≤ 0）：discard
4. 如果相机在体内（tEntry < 0）：从相机位置开始，tEntry = 0
5. 步进起点：pos = cameraPos + dir × (tEntry + 半步偏移)
6. 循环（最多 MAX_STEPS 步）：
   a. 如果 pos 超出 [0,1]³：break
   b. density = texture3D(uVolume, pos)
   c. accum += density × STEP_SIZE × DENSITY_SCALE
   d. 如果 accum ≥ 0.99：break（Early Exit）
   e. pos += dir × STEP_SIZE
7. 输出：fragColor = vec4(vec3(accum), 1.0)
```

---

## 4. 光线步进采样策略

### 4.1 固定步长

```glsl
const float STEP_SIZE = 1.0 / 128.0;  // 每步走 1/128 体空间单位
```

**优点**：
- 实现简单，代码易理解
- 每步计算量固定，便于性能预估

**缺点**：
- 在空白区域（density=0）浪费了步数
- 在密集区域可能步长太大，丢失细节

**适用场景**：原型开发、小体积数据（≤ 64³）

### 4.2 自适应步长：基于密度梯度

```glsl
// 根据当前位置的密度决定下一步的步长
// 空白区域（低密度）→ 大步快速跳过
// 密集区域（高密度）→ 小步精细采样
float adaptiveStep = mix(
    STEP_SIZE * 4.0,   // 最大步长（空白区域）
    STEP_SIZE * 0.5,   // 最小步长（密集区域）
    density            // 密度作为插值因子
);
pos += rayDir * adaptiveStep;
```

**注意**：自适应步长改变了采样间距，必须相应调整不透明度积累公式（类似 opacity correction），否则会出现亮度不均匀。

### 4.3 抖动采样（Jittered Sampling）：消除木纹伪影

**木纹伪影（Wood Grain Artifact）**的成因：所有像素的步进起点完全对齐，导致采样网格与体素网格产生规律性干涉，在渲染结果中出现同心环形条纹。

```glsl
// 用片段坐标生成高频伪随机数（哈希函数）
// sin/fract 组合可以产生 [0,1] 之间的伪随机值
float jitter = fract(
    sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233)))
    * 43758.5453
);

// 将步进起点随机偏移 0~1 步的距离
// 不同像素有不同的起点偏移，打破规律性干涉
vec3 startPos = uCameraPos + rayDir * (tEntry + STEP_SIZE * jitter);
```

**抖动的效果**：将规律性条纹伪影变成随机噪声，视觉上更容易被人眼接受（噪声可以被时域 TAA 消除，而条纹很难消除）。

**代价**：引入随机噪声，单帧图像略显粗糙。配合时间抗锯齿（TAA）效果最佳。

### 4.4 采样数 N 与视觉质量的权衡分析

| 步长 | 步数（64³，对角线约 110 体素）| 相对质量 | 相对性能 |
|------|--------------------------|---------|---------|
| 1/32  | ~56 步 | 低（严重欠采样）| 极快 |
| 1/64  | ~110 步 | 中（体素可见）| 快 |
| 1/128 | ~220 步 | 高（Nyquist 满足）| 中 |
| 1/256 | ~440 步 | 极高（过采样）| 慢 |
| 1/512 | ~880 步 | 极高（几乎无改善）| 极慢 |

**Nyquist 采样定理在体渲染中的应用**：
要正确重建体数据中的最小细节（大小约等于体素大小 = 1/M），步长应满足：
```
STEP_SIZE ≤ 1 / (2 × M) = 0.5 / M
```
对于 64³ 体数据（M=64）：STEP_SIZE ≤ 0.5/64 ≈ 0.0078 = 1/128 ✓

本模块默认步长 `1/128` 恰好满足 Nyquist 条件。

---

## 5. 轨道相机（Orbit Camera）实现详解

### 5.1 球坐标系 → 直角坐标系转换推导

**球坐标定义**：
- `r`（radius）：到原点的距离
- `θ`（theta / pitch，俯仰角）：与 XZ 平面的夹角，向上为正，∈ [-π/2, π/2]
- `φ`（phi / yaw，偏航角）：在 XZ 平面内的方位角，绕 Y 轴旋转，∈ [0, 2π]

**转换公式**：
```
x = r × cos(pitch) × sin(yaw)
y = r × sin(pitch)
z = r × cos(pitch) × cos(yaw)
```

推导过程：
```
1. 先在 XZ 平面投影：水平距离 = r × cos(pitch)
2. 然后绕 Y 轴旋转：x = 水平距离 × sin(yaw)，z = 水平距离 × cos(yaw)
3. 垂直分量（Y）：y = r × sin(pitch)
```

### 5.2 Yaw / Pitch 含义和范围限制

```cpp
struct OrbitCamera
{
    float yaw;     // 偏航角（水平旋转），单位：度，范围 [0, 360)（循环）
    float pitch;   // 俯仰角（垂直旋转），单位：度，范围 (-89, +89)（限制）
    float radius;  // 轨道半径，必须 > 0
    glm::vec3 target;  // 轨道中心（相机始终看向此点）

    glm::vec3 position() const
    {
        // 将角度转换为弧度
        float yr = glm::radians(yaw);
        float pr = glm::radians(pitch);

        // 球坐标 → 直角坐标
        return target + glm::vec3(
            radius * std::cos(pr) * std::sin(yr),  // x
            radius * std::sin(pr),                  // y（垂直分量）
            radius * std::cos(pr) * std::cos(yr)   // z
        );
    }

    glm::mat4 view() const
    {
        return glm::lookAt(
            position(),       // 相机位置（从 target 偏移）
            target,           // 看向 target
            glm::vec3(0,1,0)  // 世界上方向（Y 轴向上）
        );
    }
};

// 鼠标移动处理
void onMouseMove(float dx, float dy)
{
    const float sensitivity = 0.3f;  // 鼠标灵敏度（度/像素）
    yaw   += dx * sensitivity;
    pitch -= dy * sensitivity;  // Y 轴翻转（屏幕 Y 向下，俯仰向上为正）

    // 限制俯仰角范围，防止万向锁（gimbal lock）
    // 当 pitch = ±90° 时，cos(pitch)=0，lookAt 的上方向会与视线方向平行，导致崩溃
    pitch = glm::clamp(pitch, -89.0f, 89.0f);
}

// 滚轮缩放
void onScroll(float delta)
{
    radius -= delta * 0.1f;
    radius = glm::clamp(radius, 0.5f, 5.0f);  // 限制最近/最远距离
}
```

### 5.3 lookAt 矩阵推导

`glm::lookAt(eye, target, up)` 构造的视图矩阵将相机坐标系变换到标准坐标系（相机看向 -Z 方向）。

推导过程：

```
1. 计算相机的三个基向量：
   forward = normalize(target - eye)      // 相机看向的方向（+Z 方向对应 -forward）
   right   = normalize(cross(forward, up)) // 相机右方向（+X 方向）
   up_new  = cross(right, forward)         // 重新正交化的上方向（+Y 方向）

2. 旋转矩阵 R（将世界轴变换到相机轴）：
   R = | right.x    right.y    right.z    0 |
       | up_new.x   up_new.y   up_new.z   0 |
       | -forward.x -forward.y -forward.z  0 |
       | 0          0          0           1 |

3. 平移矩阵 T（将相机位置移到原点）：
   T = | 1  0  0  -eye.x |
       | 0  1  0  -eye.y |
       | 0  0  1  -eye.z |
       | 0  0  0    1    |

4. 视图矩阵 View = R × T
   等价于将世界坐标先平移到相机为原点，再旋转到相机坐标系
```

---

## 6. GPU 并行 Ray Casting 性能分析

### 6.1 每像素一条光线的并行模型

Fragment Shader 的执行模型：每个像素对应一个 Fragment Shader 实例，这些实例在 GPU 上**大规模并行执行**。

```
1920×1080 = 2,073,600 像素

GPU 架构（以 NVIDIA Ampere 为例）：
- SM（流式多处理器）：若干个
- 每个 SM：1024 个并行线程（并非同时，而是以 Warp 为单位调度）
- Warp：32 个线程同时执行相同指令（SIMT 模型）

RTX 3060 Ti：38 个 SM → 38 × 1024 = 38,912 并行线程
理论上同时处理 38,912 个像素（Warp 调度下实际更多）
```

### 6.2 Warp Divergence 问题（不同光线步数不同）

**Warp Divergence 的成因**：在 SIMT 模型中，同一 Warp 的 32 个线程必须执行相同的指令。当 Fragment Shader 中出现 `if/else` 或 `break` 时，不同线程可能走不同的分支——这就是 Warp Divergence。

**体渲染中的 Divergence**：
```
Warp 内 32 个像素：
- 像素 A：光线穿过体中心，需要 400 步
- 像素 B：光线穿过体边角，需要 50 步
- 像素 C：光线完全错过体，0 步（discard）

问题：像素 B 在 50 步后 Early Exit，但 Warp 要等到
      像素 A 完成所有 400 步后才能继续
结果：像素 B 的计算时间 ≈ 像素 A 的计算时间（400 步）
      浪费了 350 步的计算资源
```

**Divergence 的量化影响**：

对于体中心的光线（步数 S_max）和体边缘的光线（步数 S_min），同一 Warp 的时间取决于最慢的线程：

```
Warp 执行时间 ≈ max(S_i for i in Warp)

理想情况（无 Divergence）：
  平均步数 S_avg ≈ (S_max + S_min) / 2

实际 Warp 执行时间：
  ≈ S_max（取决于最慢线程）

浪费比例 ≈ (S_max - S_avg) / S_max
```

**减少 Divergence 的方法**：

1. **光线重排序（Ray Reordering）**：将步数相近的光线分到同一 Warp（进阶优化）
2. **Compute Shader 路径**：用 Compute Shader 替代 Fragment Shader，可以更精细地控制线程分组
3. **空白跳过（Empty Space Skipping）**：减少空白区域的总步数，降低 S_max 和 S_min 之间的差距

### 6.3 Fragment Shader 路径 vs Compute Shader 路径

| 特性 | Fragment Shader 路径 | Compute Shader 路径 |
|------|---------------------|---------------------|
| **实现复杂度** | 低（与普通渲染管线集成）| 高（需要额外管理输出缓冲）|
| **光线组织** | 按屏幕像素隐式组织 | 可自定义线程分组 |
| **输出方式** | 直接写 framebuffer | 写 image buffer，再 blit |
| **Divergence 控制** | 几乎无法控制 | 可按步数分组，减少 Divergence |
| **早期退出** | discard（效率不均）| 更灵活的退出策略 |
| **适用场景** | 原型、教学、中等复杂度 | 生产级大型体数据渲染 |

本模块使用 Fragment Shader 路径，足够演示核心算法，且实现最简单。

---

## 7. 着色器代码完整注释讲解

### 7.1 顶点着色器（raycast.vert）

```glsl
#version 450 core

// 包围盒顶点的模型空间坐标
// 包围盒 = [0,1]³，因此模型坐标同时也是纹理坐标
layout(location = 0) in vec3 aPos;

// MVP 矩阵：Model（单位矩阵）× View（轨道相机）× Projection（透视）
uniform mat4 uMVP;

// 输出到片段着色器：模型空间坐标（插值后 = 出射点的纹理空间坐标）
out vec3 vPos;

void main()
{
    // 直接将模型坐标作为纹理坐标传递
    // 包围盒在 [0,1]³，等同于纹理空间
    // 光栅化会在顶点之间插值，片段中的 vPos 即出射点
    vPos = aPos;

    // 经 MVP 变换后投影到裁剪空间
    gl_Position = uMVP * vec4(aPos, 1.0);
}
```

**为什么只渲染背面（出射面）**：当渲染包围盒的正面时，`vPos` 是入射点；渲染背面时，`vPos` 是出射点。本模块渲染背面 + 解析计算入射点，只需一个 Pass。

（如果渲染正面 + 解析计算出射点也可以，本质相同。）

### 7.2 intersectAABB 函数解析

```glsl
// 计算光线 (origin, dir) 与单位 AABB [0,1]³ 的入射/出射参数
// 返回 vec2(tEntry, tExit)
// 调用方需检查 tEntry < tExit && tExit > 0
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    // 计算光线与 6 个平面（x=0,x=1,y=0,y=1,z=0,z=1）的交点参数 t
    // 向量运算：逐分量执行除法
    // dir 分量为 0 时，IEEE 754 产生 ±Inf，后续 min/max 自动处理
    vec3 tNear = (vec3(0.0) - origin) / dir;  // 与 box 下边界三个面的交点 t
    vec3 tFar  = (vec3(1.0) - origin) / dir;  // 与 box 上边界三个面的交点 t

    // 对每个轴，确保 tMin < tMax
    // min/max 等效于：if (dir[i] < 0) swap(tNear[i], tFar[i])
    vec3 tMin = min(tNear, tFar);  // 各轴光线先穿过的面
    vec3 tMax = max(tNear, tFar);  // 各轴光线后穿过的面

    // 入射参数：三轴 tMin 中最大值（最后进入体的那个面决定入射点）
    float tEntry = max(tMin.x, max(tMin.y, tMin.z));

    // 出射参数：三轴 tMax 中最小值（最先离开体的那个面决定出射点）
    float tExit  = min(tMax.x, min(tMax.y, tMax.z));

    return vec2(tEntry, tExit);
}
```

### 7.3 主循环逻辑

```glsl
void main()
{
    // ---- 1. 计算光线 ----
    // vPos 是出射点（包围盒背面插值坐标）
    // uCameraPos 是相机在纹理空间的位置
    vec3 rayDir = normalize(vPos - uCameraPos);

    // ---- 2. AABB 求交 ----
    vec2 tHit = intersectAABB(uCameraPos, rayDir);
    float tEntry = tHit.x;
    float tExit  = tHit.y;

    // 相机可能在体内（tEntry < 0），此时从相机位置开始步进
    tEntry = max(tEntry, 0.0);

    // 如果光线没有穿过体，丢弃该片段（不输出颜色）
    if (tEntry >= tExit) discard;

    // ---- 3. 步进初始化 ----
    // 半步偏移：避免从包围盒表面恰好开始采样（浮点误差可能导致面外采样）
    vec3 pos  = uCameraPos + rayDir * (tEntry + STEP_SIZE * 0.5);
    float accum = 0.0;  // 积累的不透明度/密度

    // ---- 4. 步进循环 ----
    for (int i = 0; i < MAX_STEPS; ++i)
    {
        // 越界检查：pos 超出 [0,1]³ 时停止
        // 使用 all/lessThanEqual/greaterThanEqual 进行向量比较
        if (any(lessThan(pos, vec3(0.0))) ||
            any(greaterThan(pos, vec3(1.0))))
            break;

        // 采样体纹理：三线性插值由 GPU 硬件自动完成
        float density = texture(uVolume, pos).r;

        // 密度积累（简化 Beer-Lambert：不考虑颜色，只积累不透明度）
        // DENSITY_SCALE 调整全局亮度（类似传递函数的 alpha 倍数）
        accum += density * STEP_SIZE * DENSITY_SCALE;

        // ---- Early Exit ----
        // 当积累不透明度超过 0.99（约等于完全不透明），停止步进
        // 后续体素的贡献会被已有体积遮挡，可以安全跳过
        if (accum >= 0.99) {
            accum = 0.99;  // 夹取，避免输出颜色 > 1
            break;
        }

        // 推进位置（等步长）
        pos += rayDir * STEP_SIZE;
    }

    // ---- 5. 输出颜色 ----
    // 这里用灰度表示，module03 会引入传递函数
    fragColor = vec4(vec3(accum), 1.0);
}
```

### 7.4 Early Exit 条件详解

Early Exit 的逻辑依据是 **光线累积不透明度** 的物理含义：当 `accum ≥ 0.99` 时，后方的体素对最终颜色的贡献不超过 1%，可以安全跳过。

对于密度均匀的球体，Early Exit 通常在穿越球心附近的光线上触发，避免了大量不必要的采样。

性能影响：
- 对于 MIP（最大强度投影）等不使用 Early Exit 的算法，步进总是走到出界
- 对于 DVR（直接体渲染）+ Early Exit，中心光线可能节省 50% 的步数

---

## 8. 常见问题排查

### 8.1 渲染结果全黑

**可能原因 1：相机未对准体**
```cpp
// 检查相机 target 是否指向体中心（[0,1]³ 的中心是 (0.5,0.5,0.5)）
g_camera.target = glm::vec3(0.5f, 0.5f, 0.5f);  // 必须设置
g_camera.radius = 2.0f;   // 距离约为体对角线长度（1.73）的 1.15 倍，确保相机在体外
```

**可能原因 2：DENSITY_SCALE 太小**
```glsl
// 如果密度值很小（如球体生成函数的中心密度约 1），
// 乘以小步长 1/128 = 0.0078 再乘以 SCALE，结果可能仍然很小
// 尝试增大 SCALE：
const float DENSITY_SCALE = 20.0;  // 从 1.0 调大到 20.0
```

**可能原因 3：包围盒顶点坐标错误**
```cpp
// 确认包围盒 8 个顶点在 [0,1]³ 内
// 正确的顶点数组（用于 GL_TRIANGLES，12 个三角形，36 个顶点）
float vertices[] = {
    // 后面（z=0）
    0,0,0, 1,0,0, 1,1,0,   0,0,0, 1,1,0, 0,1,0,
    // 前面（z=1）
    0,0,1, 1,1,1, 1,0,1,   0,0,1, 0,1,1, 1,1,1,
    // 左面（x=0）
    0,0,0, 0,1,1, 0,0,1,   0,0,0, 0,1,0, 0,1,1,
    // 右面（x=1）
    1,0,0, 1,0,1, 1,1,1,   1,0,0, 1,1,1, 1,1,0,
    // 下面（y=0）
    0,0,0, 0,0,1, 1,0,1,   0,0,0, 1,0,1, 1,0,0,
    // 上面（y=1）
    0,1,0, 1,1,1, 0,1,1,   0,1,0, 1,1,0, 1,1,1,
};
```

**可能原因 4：着色器编译失败，程序使用默认黑色**
```cpp
// 检查着色器编译状态
GLint status;
glGetShaderiv(vert, GL_COMPILE_STATUS, &status);
if (!status) {
    char log[1024];
    glGetShaderInfoLog(vert, 1024, nullptr, log);
    printf("[VERT SHADER ERROR]\n%s\n", log);
}
```

### 8.2 渲染结果全白（步长太大）

**原因**：步长过大，每步积累的密度值过高，几乎立刻达到 Early Exit 阈值 0.99，整个体显示为白色。

**诊断**：
```glsl
// 临时移除 Early Exit，观察是否有层次感
// if (accum >= 0.99) break;  // 注释掉这行

// 或者用 min 夹取，限制最大输出
accum = min(accum, 1.0);
```

**解决**：减小步长或减小 `DENSITY_SCALE`：
```glsl
const float STEP_SIZE = 1.0 / 256.0;  // 从 1/128 减半
const float DENSITY_SCALE = 5.0;       // 从 20.0 减小
```

### 8.3 边缘锯齿（采样不足）

**原因**：步长太大，球体边缘的密度梯度被欠采样，出现明显的楼梯状边缘。

**解决方案 1：减小步长**（质量最好但性能最差）
```glsl
const float STEP_SIZE = 1.0 / 256.0;
```

**解决方案 2：抖动采样**（质量接近，性能好）
```glsl
// 用片段坐标生成每像素独立的随机偏移
float jitter = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
vec3 pos = uCameraPos + rayDir * (tEntry + STEP_SIZE * jitter);
```

**解决方案 3：三线性纹理过滤**（已默认启用）：确保 `GL_LINEAR` 设置正确，让 GPU 在体素之间平滑插值，减少阶梯感。

---

## 9. 数学附录：向量运算参考

### 9.1 向量归一化

```
normalize(v) = v / |v|   其中 |v| = sqrt(v.x² + v.y² + v.z²)
```

重要性：光线方向**必须**归一化，否则步长的物理距离意义丢失，AABB 计算结果错误。

### 9.2 点积（Dot Product）

```
dot(a, b) = a.x*b.x + a.y*b.y + a.z*b.z = |a|*|b|*cos(θ)
```

用途：
- 相机背面剔除：`dot(normal, viewDir) < 0` → 背面
- 光照计算：`dot(normal, lightDir)` → Lambert 漫反射因子
- 光线方向有效性：若 `dot(dir, dir) ≠ 1.0`，方向未归一化

### 9.3 叉积（Cross Product）

```
cross(a, b) = (a.y*b.z - a.z*b.y,
               a.z*b.x - a.x*b.z,
               a.x*b.y - a.y*b.x)
```

用途：
- `lookAt` 矩阵中计算相机 right/up 向量
- 三角形法线计算

### 9.4 min / max 函数在 AABB 计算中的核心作用

GLSL 的向量化 min/max 等效于逐分量操作：
```glsl
vec3 a = vec3(1.0, -2.0, 3.0);
vec3 b = vec3(-1.0, 2.0, -3.0);
vec3 c = min(a, b);  // c = vec3(-1.0, -2.0, -3.0)
vec3 d = max(a, b);  // d = vec3(1.0, 2.0, 3.0)
```

在 AABB 计算中，`min(tNear, tFar)` 自动处理了光线反向的情况，省去了显式的 `if/swap` 逻辑。

---

## 10. 练习题

### 练习 1：最大密度投影（MIP）

**题目**：将不透明度积累改为取最大密度值（Maximum Intensity Projection）。MIP 在医学影像中用于显示高密度结构（如骨骼、血管造影）。

预期效果：整个球体从任何角度看都是一个完整的圆，中心最亮（密度=1），边缘渐暗。

**思路提示**：
1. 去掉密度积累逻辑，改为 `maxDensity = max(maxDensity, density)`
2. MIP 不使用 Early Exit（需要采样全程最大值），步进必须走到出界
3. 对比原始积累模式：原始模式中相机视角影响明暗，MIP 模式中视角不影响（始终取最大值）
4. 思考为什么 MIP 不适合软组织显示（答案：高密度骨骼会遮住低密度软组织）

---

### 练习 2：添加颜色映射（热力图）

**题目**：将灰度输出改为热力图颜色映射。密度低时显示蓝色，密度高时显示红色，中间经过绿色。

**思路提示**：
1. 定义几个关键颜色节点：`(0, blue)`, `(0.5, green)`, `(1, red)`
2. 用 `mix` 在节点之间线性插值：`vec3 col = mix(blue, green, accum * 2.0)` 处理 [0, 0.5]，类似处理 [0.5, 1.0]
3. 或者使用 `smoothstep` 平滑过渡
4. 思考：颜色映射是在体空间的每个采样点处还是在最终积累值处应用？两种方式效果有何不同？

---

### 练习 3：Jittering 抗锯齿实现与对比

**题目**：实现抖动采样，用截图对比有无抖动的视觉差异。

**思路提示**：
1. 步进起点加随机偏移：使用 `fract(sin(dot(...)) * large_number)` 哈希函数
2. 在 ImGui 中添加 Checkbox 控制是否启用抖动，方便对比
3. 缩小步长到 1/64（故意欠采样），抖动效果会更明显
4. 观察：抖动将规律性木纹条纹变成什么？为什么人眼更容易接受随机噪声而不是规律条纹？

---

### 练习 4：早期跳过（Empty Space Skipping）

**题目**：实现基于密度的自适应步长，在空白区域快速跳过多步，减少不必要的采样。

**思路提示**：
1. 最简单的实现：`if (density < threshold) pos += dir * STEP_SIZE * 4.0; else pos += dir * STEP_SIZE;`
2. 但要注意：自适应步长改变了积累量，需要调整对应的 `accum += density * adaptiveStep * SCALE`
3. 更精确的实现：为每种步长单独计算不透明度修正（类似 module03 的 opacity correction）
4. 性能对比：用帧时间或步数统计对比固定步长与自适应步长的差异

---

### 练习 5：透视正确性验证

**题目**：验证 Ray Casting 的透视投影是否正确。

在 ImGui 中添加 `uFOV` 参数控制相机视角（30°、60°、90°），观察包围盒的透视变形是否符合预期。同时添加一个正交投影（Orthographic）模式，对比透视与正交的差异。

**思路提示**：
1. 当前 MVP 使用透视投影 `glm::perspective(fov, aspect, near, far)`，修改 fov 参数即可改变视角
2. 正交投影使用 `glm::ortho(-aspect, aspect, -1, 1, near, far)`，视线方向均平行（无透视收缩）
3. 在正交投影下，`rayDir` 对所有像素相同（相机的 forward 向量），而在透视投影下每个像素的 `rayDir` 不同
4. 思考：医学影像软件（如 CT 断层显示）通常用透视还是正交？为什么？

---

## 参考资料

- [Engel, K. et al. "Real-Time Volume Graphics" (2006)](http://www.real-time-volume-graphics.org/) — 体渲染权威教材，第 1-3 章
- [GPU Gems: Volume Rendering Techniques](https://developer.nvidia.com/gpugems/gpugems/part-vi-beyond-triangles/chapter-39-volume-rendering-techniques) — NVIDIA GPU Gems 体渲染章节
- [AABB Intersection - Ingo Wald's Method](https://www.iquilezles.org/www/articles/boxfunctions/boxfunctions.htm) — AABB 相交算法优化讨论
- [Scratchapixel: Volume Rendering](https://www.scratchapixel.com/lessons/3d-basic-rendering/volume-rendering-for-developers) — 体渲染从零推导
- [SIMT Warp Divergence - NVIDIA](https://developer.nvidia.com/blog/using-cuda-warp-level-primitives/) — GPU Warp 执行模型详解
- [Orbit Camera Implementation](https://learnopengl.com/Getting-started/Camera) — LearnOpenGL 相机章节
- [Morton Encoding for 3D Textures](https://en.wikipedia.org/wiki/Z-order_curve) — 3D 数据布局优化
