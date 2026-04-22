# Module 10 — 体绘制加速：Empty Space Skipping + Early Ray Termination

## 概述

体绘制（Volume Rendering）的性能瓶颈来自两个方面：大量无效采样（透明区域）和不必要的深层采样（光线已不透明）。本模块实现两种经典加速技术：

1. **Empty Space Skipping (ESS)** — 跳过不含可见体素的空间区域
2. **Early Ray Termination (ERT)** — 当光线不透明度已足够高时提前终止

在理想条件下，两者结合可将光线步进次数减少 60–90%，使帧率提升 3–10 倍。

---

## 1. 体绘制性能瓶颈分析

### 1.1 带宽限制 vs 计算限制

体绘制本质上是一个**带宽密集型**（bandwidth-bound）操作，而非计算密集型。

```
性能瓶颈分析：
┌─────────────────────────────────────────────────────────┐
│  体积大小：512³ × 2 bytes = 256 MB                       │
│  步长：0.005（归一化），每条光线约 200 步                   │
│  屏幕分辨率：1920×1080 = 2,073,600 像素                   │
│  每帧纹理读取：200 × 2,073,600 = 414,720,000 次           │
│  @ 16 bytes/texel (trilinear) ≈ 6.6 GB/帧               │
│  GPU 显存带宽（RTX 3080）：760 GB/s → 理论 115 FPS        │
│  实际（驱动/调度开销）：~30-50 FPS                         │
└─────────────────────────────────────────────────────────┘
```

**带宽限制的表现**：
- GPU SM 利用率低（< 50%）
- 显存带宽接近峰值
- 增加计算复杂度不影响帧率
- 减少采样次数线性提升帧率

**计算限制的场景**（较少见）：
- 极复杂的传递函数（多个渐变、物理光照）
- 很小的体（完全在 L2 cache 中）
- Compute Shader + Shared Memory 优化后

### 1.2 Roofline 模型分析

```
性能(FLOP/s)
     │
峰值 ├─────────────────────────────── 计算峰值 (20 TFLOP/s)
计算 │                               /
能力 │                              /  计算限制区域
     │                             /
     │            ●───────────────/──── 体绘制（带宽限制）
     │           /
带宽 ├──────────/───────────────────── 带宽峰值 (760 GB/s)
限制 │
     └─────────────────────────────────────────── 算术强度
              0.1        1        10    (FLOP/Byte)
```

体绘制的算术强度约为 0.1–0.5 FLOP/Byte，远低于计算峰值与带宽峰值的比值（约 26），因此严格属于带宽限制。

**核心结论**：减少纹理访问次数（采样数）是提升性能的最有效手段。

---

## 2. Empty Space Skipping 原理

Empty Space Skipping 的核心思想：**预先知道哪些区域是透明的，让光线直接跳过**。

### 2.1 三种主要方案对比

#### 方案 A：Brick/Block 分级（本模块实现）

将体分成固定大小的 brick（如 8³ 体素），为每个 brick 预计算 min/max 密度。

```
原始体（32³）划分为 4³ 个 brick（每 brick 8³）：

    ┌────┬────┬────┬────┐
    │0.0 │0.0 │0.0 │0.0 │  ← max density per brick
    ├────┼────┼────┼────┤
    │0.0 │0.7 │0.8 │0.0 │
    ├────┼────┼────┼────┤
    │0.0 │0.9 │1.0 │0.1 │
    ├────┼────┼────┼────┤
    │0.0 │0.0 │0.0 │0.0 │
    └────┴────┴────┴────┘

空 brick（max < threshold）可直接跳过
```

**算法**：
```
1. 预处理：计算 brickMaxTex[bx][by][bz] = max(density in brick)
2. 光线步进：
   当前位置 → 查询 brickMaxTex
   if (brickMax < tfMinThreshold) {
       跳跃距离 = brickSize（归一化）
   } else {
       正常步进（stepSize）
   }
```

**复杂度**：
- 预处理：O(W × H × D)，只做一次
- 运行时：额外一次低分辨率纹理查询 → 代价极小

#### 方案 B：Octree（八叉树）加速

```
八叉树结构（递归细分）：
         [root: max=1.0]
        /       \
   [0.0]      [1.0]          ← 第1层：空/非空
   跳过      /     \
         [0.7]   [1.0]       ← 第2层：进一步判断
                /     \
           [0.9]    [1.0]    ← 叶节点
```

**优点**：适应性更强，对稀疏体数据极为高效
**缺点**：构建复杂，GPU 上遍历非连续内存（cache miss 多），实现难度高

#### 方案 C：MinMax Mipmap

利用 GPU 原生 Mipmap 机制：
- Level 0：原始体
- Level 1：2³ 降采样，每个 texel 存 max 值
- Level k：2^k³ 降采样

```glsl
// 光线步进时，根据步长选择 mipmap level
float mipLevel = log2(stepSize / originalStepSize);
float maxDensity = textureLod(uVolumeMipmap, pos, mipLevel).r;
```

**优点**：利用硬件 mipmap，几乎零额外存储
**缺点**：只有 max 没有 min，精度低于专用 MinMax 纹理

### 2.2 本模块方案：MinMax 3D 纹理

使用双通道（RG）3D 纹理存储每个 brick 的 min 和 max：

```cpp
// RG32F 纹理
// R 通道 = min density in brick
// G 通道 = max density in brick

struct MinMaxVolume {
    GLuint texID   = 0;
    int    brickSize = 8;  // 8³ 体素/brick
    int    bW, bH, bD;    // brick 网格尺寸

    void build(const std::vector<float>& data, int W, int H, int D);
};
```

**查询语义**：
```glsl
// pos 是 [0,1]^3 的位置
vec2 mm = texture(uMinMaxTex, pos).rg;
// mm.r = min density
// mm.g = max density

if (mm.g < uTFMinThreshold) {
    // 整个 brick 贡献为 0，跳过
    pos += rayDir * uBrickSizeNorm;
    continue;
}
```

---

## 3. Early Ray Termination 数学推导

### 3.1 前向合成公式（Front-to-Back Compositing）

设光线从前往后采样，第 i 个采样点的颜色为 c_i，不透明度为 α_i：

```
累积颜色：C_n = Σ_{i=0}^{n} c_i * α_i * Π_{j=0}^{i-1} (1 - α_j)
累积透明度：T_n = Π_{j=0}^{n} (1 - α_j)
累积不透明度：A_n = 1 - T_n
```

### 3.2 终止条件推导

当 A_n → 1（完全不透明）时，后续采样贡献趋近于 0：

```
后续最大可能贡献 = T_n = 1 - A_n
若 A_n > 0.99，则 T_n < 0.01
即后续采样的最大颜色贡献 < 1% × max_color_value
```

在 8-bit 颜色空间（256 级），1% 对应 2.56 个灰度级，人眼难以分辨。

**终止判断**：
```glsl
if (alpha > 0.99) break;  // 视觉误差 < 1%
```

### 3.3 误差上界

设后续 N 步的最大贡献为 M（已知 M ≤ 1），则：
```
视觉误差 ≤ T_n × M ≤ (1 - 0.99) × 1 = 0.01
```

对于 16-bit HDR，误差 = 655.35，仍可接受。

### 3.4 与 ESS 的协同效应

```
理想情况（球体体积，外围 80% 为空）：
- 无优化：每光线 200 步
- 仅 ESS（brick size=8）：跳过 80% → ~40 步
- 仅 ERT（不透明度快速累积）：节省后 40% → ~120 步
- ESS + ERT：~20-40 步
- 理论加速比：200 / 30 ≈ 6.7×
```

---

## 4. MinMax Volume 构建算法

### 4.1 完整算法

```
输入：rawData[W×H×D]，brickSize B
输出：minMaxData[bW×bH×bD×2]（RG 通道）

for bz = 0 to bD-1:
  for by = 0 to bH-1:
    for bx = 0 to bW-1:
      min_val = 1.0, max_val = 0.0
      for lz = 0 to B-1:
        for ly = 0 to B-1:
          for lx = 0 to B-1:
            x = bx*B + lx; y = by*B + ly; z = bz*B + lz
            if (x < W && y < H && z < D):
              v = rawData[z*W*H + y*W + x]
              min_val = min(min_val, v)
              max_val = max(max_val, v)
      minMaxData[(bz*bH*bW + by*bW + bx)*2 + 0] = min_val
      minMaxData[(bz*bH*bW + by*bW + bx)*2 + 1] = max_val
```

### 4.2 边界处理

当体积尺寸不是 brickSize 的整数倍时，边界 brick 只包含部分体素：

```cpp
// 边界处理示例（brickSize=8, W=100）
// bW = ceil(100/8) = 13
// brick[12] 在 x 方向只有 100 - 12*8 = 4 个体素
for (int lx = 0; lx < brickSize; ++lx) {
    int x = bx * brickSize + lx;
    if (x >= W) continue;  // 跳过越界体素
    ...
}
```

### 4.3 动态更新

若体数据实时变化（如分割结果更新），可只重建受影响的 brick：

```cpp
void updateBrick(int bx, int by, int bz,
                 const std::vector<float>& rawData, int W, int H, int D) {
    float minVal = 1.0f, maxVal = 0.0f;
    // 重计算该 brick ...
    float data[2] = {minVal, maxVal};
    glTextureSubImage3D(texID, 0, bx, by, bz, 1, 1, 1,
                        GL_RG, GL_FLOAT, data);
}
```

---

## 5. 加速算法流程图

```mermaid
flowchart TD
    A[生成光线 Ray] --> B[计算射线入射点 Entry]
    B --> C{pos 在体内?}
    C -- 否 --> Z[输出颜色]
    C -- 是 --> D{启用 ESS?}
    D -- 是 --> E[查询 MinMaxTex\n获取 brick max]
    E --> F{brick max\n< TF阈值?}
    F -- 是 --> G[pos += brickSizeNorm\n跳过整个 brick]
    G --> C
    F -- 否 --> H[正常采样 volume]
    D -- 否 --> H
    H --> I[查询传递函数 TF]
    I --> J[前向合成\naccum color & alpha]
    J --> K{alpha > 0.99?\nERT}
    K -- 是 --> Z
    K -- 否 --> L[pos += stepSize]
    L --> C
```

---

## 6. 性能对比数据分析

### 6.1 理论加速比估算

以 128³ 球体为例（外径 0.45，内实心 0.18）：

```
体积分析：
- 总体素：2,097,152
- 球内体素：4/3 × π × 0.45³ × 128³ ≈ 893,100 (42.6%)
- 空体素（外部）：57.4%
- 传递函数有效区间：[0.1, 1.0]（密度>0.1 才有颜色）
- 实际有贡献体素：~30%

Brick（8³）级别分析：
- 总 brick 数：(128/8)³ = 2,197
- 空 brick（max < 0.1）：~50-60%
- ESS 可跳过 brick：~55%
```

| 配置 | 平均光线步数 | 帧率（估算）| 加速比 |
|------|------------|------------|--------|
| 无优化 | 200 | 30 FPS | 1× |
| 仅 ERT | 120 | 50 FPS | 1.67× |
| 仅 ESS（brick=8）| 90 | 67 FPS | 2.2× |
| ESS + ERT | 35 | 171 FPS | 5.7× |
| ESS + ERT（brick=4）| 50 | 120 FPS | 4× |
| ESS + ERT（brick=16）| 25 | 240 FPS | 8× |

**注**：brick 越大，跳过效率越高，但边界误差也越大（可能错过边界上的细节）。

### 6.2 带宽节省计算

```
步骤         纹理访问次数（每像素）
──────────────────────────────────────────
无优化        200 次 volume + 200 次 TF
仅 ESS       88 次 volume + 88 次 TF + 55 次 MinMax
仅 ERT       120 次 volume + 120 次 TF
ESS + ERT    35 次 volume + 35 次 TF + 20 次 MinMax

带宽节省：(200+200 - 35+35+20) / (200+200) = 77.5%
```

### 6.3 Brick Size 权衡

```
brick_size   跳过效率   边界精度   MinMax纹理大小
    4         中等         高       32³ = 32KB
    8         高           中       16³ = 4KB
   16         极高         低        8³ = 512B
   32         最高       很低        4³ = 64B
```

**推荐**：brick_size = 8 是实践中的最佳平衡点。

---

## 7. 实现细节与注意事项

### 7.1 MinMax 纹理采样对齐

查询 MinMax 纹理时，必须用 brick 中心的位置，而非当前精确位置：

```glsl
// 正确：用 brick 网格坐标
vec3 brickPos = floor(pos / uBrickSizeNorm) * uBrickSizeNorm + uBrickSizeNorm * 0.5;
vec2 mm = texture(uMinMaxTex, brickPos).rg;

// 简化版（NEAREST 采样时等价）
vec2 mm = texture(uMinMaxTex, pos).rg;
```

### 7.2 步长与 Brick Size 的关系

若步长 > brick size，ESS 跳跃逻辑需要修正：

```glsl
float jumpDist = max(uBrickSizeNorm, uStepSize);
pos += rayDir * jumpDist;
```

### 7.3 GPU Timer Query 使用

```cpp
GLuint queries[2];
glGenQueries(2, queries);

// 帧开始
glQueryCounter(queries[0], GL_TIMESTAMP);

// ... 渲染 ...

// 帧结束
glQueryCounter(queries[1], GL_TIMESTAMP);

// 下一帧读取（避免 GPU 流水线停顿）
GLint available;
glGetQueryObjectiv(queries[1], GL_QUERY_RESULT_AVAILABLE, &available);
if (available) {
    GLuint64 t0, t1;
    glGetQueryObjectui64v(queries[0], GL_QUERY_RESULT, &t0);
    glGetQueryObjectui64v(queries[1], GL_QUERY_RESULT, &t1);
    double ms = double(t1 - t0) / 1e6;
}
```

---

## 8. 常见问题与调试

### Q1：ESS 开启后出现"洞"或缺失细节

**原因**：TF 阈值设置过高，brick size 太大导致边界细节丢失。
**解法**：降低 `tfMinThreshold`，减小 `brickSize`。

### Q2：开启加速后性能反而下降

**原因**：MinMax 纹理查询的额外开销超过了节省的步数。通常发生在：
- 体非常密集（空区域很少）
- MinMax 纹理太大（频繁 cache miss）

**解法**：增大 brickSize；检查体的稀疏程度。

### Q3：帧率波动大

**原因**：ERT 的提前终止时机随视角变化——某些角度透射率快速累积，某些角度慢。
**解法**：属于正常现象；可用时间平滑（moving average）平滑显示。

---

## 9. 练习题

**练习 1**：修改 `MinMaxVolume::build()`，使其支持增量更新（只重建被修改区域的 brick）。

**练习 2**：在着色器中实现**梯度幅值跳过**——若某 brick 的梯度幅值极低（均匀区域），也可跳过（即使密度不为零）。

**练习 3**：实现**分层 ESS**：先用 brick_size=32 快速跳过大区域，在命中时再用 brick_size=8 细化。描述该方案的优劣。

**练习 4**：在 ImGui 中添加一个可视化模式：用不同颜色标记"被 ESS 跳过的像素"和"被 ERT 终止的像素"（提示：使用两个独立的 fragment shader output 或者颜色编码）。

---

## 参考资料

- Engel et al., "Real-Time Volume Graphics", AK Peters, 2006
- Krüger & Westermann, "Acceleration Techniques for GPU-based Volume Rendering", IEEE Visualization 2003
- NVIDIA GPU Gems 3, Chapter 39 "Volume Rendering Techniques"
- OpenGL 4.5 Specification, Section 8.14 (Texture Queries)
