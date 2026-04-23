# Module 10 — 体绘制加速：Empty Space Skipping + Early Ray Termination

## 学习目标

完成本模块后，你将能够：

1. **量化分析**体绘制的性能瓶颈，区分带宽限制与计算限制场景，并用 Roofline 模型定位瓶颈
2. **理解并实现** MinMax 3D 纹理的构建算法，包括边界处理与增量更新策略
3. **推导** Early Ray Termination 的数学依据，理解 α 阈值对视觉误差的定量影响
4. **对比** Empty Space Skipping 的三种主流方案（MinMax Mipmap、Brick 跳跃、Octree），并能根据场景特征选择合适方案
5. **实现**自适应步长优化：在空旷区域使用大步长，接近等值面时缩小步长
6. **使用** GPU 时间戳查询（glQueryCounter）精确测量 GPU 端渲染耗时，与 CPU 端计时对比
7. **分析**不同场景（密集体 vs 稀疏体）下加速比的差异，理解为什么加速效果因体数据而异
8. **调试**加速算法引入的视觉瑕疵（空洞、边缘缺失），并通过参数调整修复

---

## 概述

体绘制（Volume Rendering）的性能瓶颈来自两个方面：大量无效采样（透明区域）和不必要的深层采样（光线已不透明）。本模块实现两种经典加速技术：

1. **Empty Space Skipping (ESS)** — 跳过不含可见体素的空间区域
2. **Early Ray Termination (ERT)** — 当光线不透明度已足够高时提前终止

在理想条件下，两者结合可将光线步进次数减少 60–90%，使帧率提升 3–10 倍。

---

## 1. 体绘制性能瓶颈详细分析

### 1.1 带宽限制 vs 计算限制

体绘制本质上是一个**带宽密集型**（bandwidth-bound）操作，而非计算密集型。

```
性能瓶颈分析：
┌─────────────────────────────────────────────────────────────────────┐
│  体积大小：512³ × 2 bytes = 256 MB                                   │
│  步长：0.005（归一化），每条光线约 200 步                              │
│  屏幕分辨率：1920×1080 = 2,073,600 像素                              │
│  每帧纹理读取：200 × 2,073,600 = 414,720,000 次                      │
│  @ 16 bytes/texel（三线性插值，需要 8 个邻近体素）≈ 6.6 GB/帧         │
│  GPU 显存带宽（RTX 3080）：760 GB/s → 理论 115 FPS                   │
│  实际（驱动/调度开销）：~30-50 FPS                                    │
└─────────────────────────────────────────────────────────────────────┘
```

**每帧纹理采样量估算**（1920×1080，256 步/光线）：

```
像素数     = 1920 × 1080 = 2,073,600
步数/光线  = 256（步长 0.005，归一化距离约 1.28）
总采样次数 = 2,073,600 × 256 ≈ 5.3 亿次/帧

纹理采样分解：
  volume 采样：5.3 亿次
  TF 采样（1D 纹理）：5.3 亿次
  梯度体采样（若启用光照）：5.3 亿次
  总计约 10-16 亿次纹理访问/帧
```

**带宽限制的表现**：
- GPU SM 利用率低（< 50%）
- 显存带宽接近峰值
- 增加计算复杂度（如光照计算）不显著影响帧率
- 减少采样次数线性提升帧率
- GPU 大量时间处于"等待数据"状态（Memory Stall）

**计算限制的场景**（较少见）：
- 极复杂的传递函数（多个渐变、物理光照）
- 很小的体（完全在 L2 cache 中，约 < 4 MB）
- Compute Shader + Shared Memory 优化后（Module 12）

### 1.2 GPU 纹理缓存命中率分析

3D 纹理采样具有天然的空间局部性：

```
相邻像素的光线方向几乎相同（视野角约 60°，1920 像素宽）
相邻像素光线方向差 ≈ 60° / 1920 ≈ 0.03°

在步进距离 t 处，相邻像素光线间距 ≈ t × tan(0.03°) ≈ t × 0.0005

当 t = 1.0（穿过整个体）时，间距仅 0.05% 的体长度
对于 128³ 体 → 间距约 0.06 个体素
```

**结论**：相邻像素在同一步进层的采样位置非常接近，GPU L1 纹理缓存（32-64 KB）可以有效命中。这也是体绘制在 GPU 上比 CPU 快 100 倍以上的关键原因之一。

**缓存命中率估算**：
- L1 缓存行大小：通常 128 字节（32 个 float）
- 3D 纹理的 Morton 码排列使相邻体素在内存中也相邻
- 实测缓存命中率：L1 约 60-80%，L2 约 85-95%

### 1.3 Roofline 模型分析

```
性能(FLOP/s)
     │
峰值 ├─────────────────────────────── 计算峰值 (20 TFLOP/s, RTX 3080)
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

体绘制的算术强度约为 0.1–0.5 FLOP/Byte（每读取一个字节只执行少量浮点运算），远低于计算峰值与带宽峰值的比值（约 26 FLOP/Byte），因此严格属于**带宽限制**。

**核心结论**：减少纹理访问次数（采样数）是提升性能的最有效手段，增加着色器复杂度几乎不影响帧率。

---

## 2. Empty Space Skipping 三种方案详细对比

Empty Space Skipping 的核心思想：**预先知道哪些区域是透明的，让光线直接跳过**。

### 2.1 方案一：MinMax Mipmap（最简单，最易实现）

利用 GPU 原生 Mipmap 机制，将体的每个层级存储该区域的最大密度：

```
Level 0（原始体）：每个 texel 是体素密度
Level 1：2³ 降采样，每个 texel = max(8 个子体素)
Level k：2^(3k) 降采样，每个 texel = max(2^(3k) 个子体素)
```

**光线步进中的使用**：
```glsl
// 根据步长选择 mipmap level
float mipLevel = log2(stepSize / minStepSize);
float maxDensity = textureLod(uVolumeMipmap, pos, mipLevel).r;

if (maxDensity < tfMinThreshold) {
    // 整个 mipmap 区域透明，大步跳过
    pos += rayDir * stepSize * pow(2.0, mipLevel);
    continue;
}
// 否则降级到 level 0 精细采样
float density = texture(uVolume, pos).r;
```

**优缺点**：
- 优点：零额外存储（利用现有 Mipmap），硬件加速降采样
- 缺点：仅有 max 没有 min（无法做双向判断），精度随层级降低，只适合密度单调的体

### 2.2 方案二：Brick/Block 空间跳跃（工业常用，本模块实现）

将体均匀分割为固定大小的 brick（如 8³ 体素），为每个 brick 预计算 min/max 密度：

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

空 brick（max < threshold）可直接跳过整个 8³ 区域
```

**预处理算法**：
```
for 每个 brick (bx, by, bz):
    min_val = +∞, max_val = -∞
    for 每个体素 (lx, ly, lz) in brick:
        v = rawData[bz*B+lz][by*B+ly][bx*B+lx]
        min_val = min(min_val, v)
        max_val = max(max_val, v)
    minMaxTex[bz][by][bx] = (min_val, max_val)
```

**优缺点**：
- 优点：精度高（有 min 和 max），跳过粒度精确，增量更新方便
- 缺点：需要额外存储（RG 双通道 3D 纹理），预处理耗时

### 2.3 方案三：Octree 加速（理论最优，实现复杂）

递归细分空间，在不同层级存储 min/max 信息：

```
八叉树结构（递归细分）：

         [root: min=0, max=1.0]
        /              \
   [min=0,max=0]   [min=0.3,max=1.0]      ← 第1层
   空节点，跳过      继续递归
              /              \
    [min=0.3,max=0.6]   [min=0.7,max=1.0]  ← 第2层
    继续递归              继续递归
```

**GPU 上的遍历**：
```glsl
// 光线与八叉树的相交测试（简化版）
int nodeIdx = 0;  // 从根节点开始
while (!isLeaf(nodeIdx)) {
    // 计算当前节点包围盒与光线的交点
    float tEnter, tExit;
    if (!intersectAABB(getNodeBounds(nodeIdx), ray, tEnter, tExit)) {
        // 光线不穿过此节点，跳到下一个兄弟节点
        nodeIdx = getSibling(nodeIdx);
        continue;
    }
    // 若节点为空（max < threshold），跳过
    if (getMax(nodeIdx) < threshold) {
        pos = ray.origin + ray.dir * tExit;
        nodeIdx = getParent(nodeIdx);  // 退回父节点
        continue;
    }
    // 进入子节点
    nodeIdx = getFirstChild(nodeIdx);
}
```

**优缺点**：
- 优点：对极稀疏体数据效率极高，空间利用率最佳
- 缺点：构建复杂，GPU 上遍历非连续内存（cache miss 严重），动态更新代价高

### 2.4 三种方案综合对比表

| 指标 | MinMax Mipmap | Brick/Block（本模块）| Octree |
|------|:---:|:---:|:---:|
| 预处理时间 | 极快（GPU 自动）| 快（O(W×H×D)）| 慢（O(W×H×D×logN)）|
| 运行时查询时间 | 快（硬件 mipmap）| 快（1 次纹理查询）| 慢（树遍历）|
| 内存开销 | 原体积的 1/7（等比级数）| 原体积的 1/(B³)（B=brick）| 变化大（通常 10-30%）|
| 跳过精度 | 低（mipmap 是正方形划分）| 中（brick 边界固定）| 高（自适应细分）|
| 增量更新 | 需重建所有 mipmap | 只更新受影响 brick | 需重建子树 |
| GPU 缓存友好性 | 极好 | 好 | 差（指针跳转）|
| 实现难度 | 简单 | 中等 | 复杂 |
| 适用场景 | 原型/简单体 | 通用，工业推荐 | 超大稀疏体（CT 全身）|

---

## 3. MinMax Volume 详细实现

### 3.1 数据结构设计

```cpp
// minmax_volume.h
#pragma once
#include <vector>
#include <glad/glad.h>

struct MinMaxVolume {
    GLuint texID    = 0;     // OpenGL 纹理对象（GL_RG32F）
    int brickSize   = 8;     // 每个 brick 的边长（体素数）
    int bW = 0, bH = 0, bD = 0; // brick 网格尺寸

    // 从原始体数据构建 MinMax 纹理
    // data: 归一化到 [0,1] 的密度值，线性存储（z-major）
    void build(const std::vector<float>& data, int W, int H, int D,
               int brickSz = 8);

    // 增量更新指定 brick
    void updateBrick(int bx, int by, int bz,
                     const std::vector<float>& data, int W, int H, int D);

    // 释放 GPU 资源
    void destroy();

    // 返回归一化的 brick 大小（在 [0,1]^3 空间中）
    float brickSizeNorm(int W) const { return float(brickSize) / float(W); }
};
```

### 3.2 构建算法完整实现

```cpp
// minmax_volume.cpp
#include "minmax_volume.h"
#include <algorithm>
#include <cmath>

void MinMaxVolume::build(const std::vector<float>& data,
                         int W, int H, int D, int brickSz) {
    brickSize = brickSz;

    // 计算 brick 网格尺寸（向上取整处理边界）
    bW = (W + brickSize - 1) / brickSize;
    bH = (H + brickSize - 1) / brickSize;
    bD = (D + brickSize - 1) / brickSize;

    // 分配 CPU 端存储（RG32F：每个 brick 2 个 float）
    std::vector<float> mmData(bW * bH * bD * 2, 0.0f);

    // 遍历所有 brick
    for (int bz = 0; bz < bD; ++bz) {
        for (int by = 0; by < bH; ++by) {
            for (int bx = 0; bx < bW; ++bx) {
                float minVal = 1.0f, maxVal = 0.0f;

                // 遍历 brick 内的所有体素
                for (int lz = 0; lz < brickSize; ++lz) {
                    for (int ly = 0; ly < brickSize; ++ly) {
                        for (int lx = 0; lx < brickSize; ++lx) {
                            int x = bx * brickSize + lx;
                            int y = by * brickSize + ly;
                            int z = bz * brickSize + lz;

                            // 跳过越界体素（边界 brick）
                            if (x >= W || y >= H || z >= D) continue;

                            float v = data[z * W * H + y * W + x];
                            minVal = std::min(minVal, v);
                            maxVal = std::max(maxVal, v);
                        }
                    }
                }

                // 存储 min/max（RG 两个通道）
                int idx = (bz * bH * bW + by * bW + bx) * 2;
                mmData[idx + 0] = minVal;  // R 通道 = min
                mmData[idx + 1] = maxVal;  // G 通道 = max
            }
        }
    }

    // 上传到 GPU（若已有纹理则先删除）
    if (texID) glDeleteTextures(1, &texID);
    glGenTextures(1, &texID);
    glBindTexture(GL_TEXTURE_3D, texID);

    // 使用 NEAREST 采样（不希望插值 min/max 值）
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    // 上传数据（GL_RG32F：双通道 32 位浮点）
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RG32F,
                 bW, bH, bD, 0,
                 GL_RG, GL_FLOAT, mmData.data());

    glBindTexture(GL_TEXTURE_3D, 0);
}
```

### 3.3 Brick 大小选择：8³ vs 16³ 的权衡

```
brick_size  跳过效率  边界精度  MinMax纹理大小  误差类型
    4          中等      极高      32³ = 32KB    极小边界误差
    8           高        高       16³ = 4KB     小边界误差（推荐）
   16          极高       中        8³ = 512B    中等边界误差
   32          最高       低        4³ = 64B     明显边界误差

关于边界误差：
brick_size=8 时，光线在穿越 brick 边界时可能跳过长 = 8 个体素
若体数据的细节特征 < 8 个体素（如血管壁厚 4 体素），可能被跳过
→ 解决方案：减小 brick_size，或在 TF 中降低跳过阈值
```

**推荐**：`brick_size = 8` 是实践中的最佳平衡点。

### 3.4 增量更新策略

```cpp
void MinMaxVolume::updateBrick(int bx, int by, int bz,
                               const std::vector<float>& data,
                               int W, int H, int D) {
    float minVal = 1.0f, maxVal = 0.0f;

    // 重新计算该 brick 的 min/max
    for (int lz = 0; lz < brickSize; ++lz) {
        for (int ly = 0; ly < brickSize; ++ly) {
            for (int lx = 0; lx < brickSize; ++lx) {
                int x = bx * brickSize + lx;
                int y = by * brickSize + ly;
                int z = bz * brickSize + lz;
                if (x >= W || y >= H || z >= D) continue;
                float v = data[z * W * H + y * W + x];
                minVal = std::min(minVal, v);
                maxVal = std::max(maxVal, v);
            }
        }
    }

    // 只更新该 brick 对应的纹素（而非重传整个纹理）
    float updatedData[2] = {minVal, maxVal};
    glBindTexture(GL_TEXTURE_3D, texID);
    glTexSubImage3D(GL_TEXTURE_3D,
                    0,        // mipmap level
                    bx, by, bz,   // x, y, z 偏移
                    1, 1, 1,      // 宽度, 高度, 深度（只更新 1 个 texel）
                    GL_RG, GL_FLOAT, updatedData);
    glBindTexture(GL_TEXTURE_3D, 0);
}

// 使用示例：体数据某区域被分割工具修改后
void onVolumeRegionModified(int x0, int y0, int z0,
                            int x1, int y1, int z1) {
    // 计算影响的 brick 范围
    int bx0 = x0 / brickSize, bx1 = x1 / brickSize;
    int by0 = y0 / brickSize, by1 = y1 / brickSize;
    int bz0 = z0 / brickSize, bz1 = z1 / brickSize;

    for (int bz = bz0; bz <= bz1; ++bz)
        for (int by = by0; by <= by1; ++by)
            for (int bx = bx0; bx <= bx1; ++bx)
                minMaxVol.updateBrick(bx, by, bz, data, W, H, D);
}
```

---

## 4. Early Ray Termination 数学推导

### 4.1 前向合成公式（Front-to-Back Compositing）

设光线从前往后采样，第 i 个采样点的颜色为 c_i，不透明度为 α_i：

```
累积颜色：
  C_n = Σ_{i=0}^{n} c_i × α_i × Π_{j=0}^{i-1} (1 - α_j)

累积透明度（透射率）：
  T_n = Π_{j=0}^{n} (1 - α_j)

累积不透明度：
  A_n = 1 - T_n

递推关系（高效实现）：
  C_{n+1} = C_n + T_n × c_{n+1} × α_{n+1}
  T_{n+1} = T_n × (1 - α_{n+1})
```

**GLSL 实现**：
```glsl
vec3 accColor = vec3(0.0);
float accAlpha = 0.0;
float transmittance = 1.0;  // T_n，从 1.0 开始

for (int i = 0; i < maxSteps; ++i) {
    vec3 pos = rayOrigin + float(i) * stepSize * rayDir;

    // 采样密度和传递函数
    float density = texture(uVolume, pos).r;
    vec4 tfColor = texture(uTransferFunc, density);  // rgba

    // 步长修正（避免步长影响不透明度）
    float alpha = 1.0 - pow(1.0 - tfColor.a, stepSize / referenceStepSize);

    // 前向合成
    accColor += transmittance * tfColor.rgb * alpha;
    transmittance *= (1.0 - alpha);

    // Early Ray Termination
    if (transmittance < 0.01) break;  // 等价于 accAlpha > 0.99
}
```

### 4.2 终止条件推导

当 `T_n → 0`（透射率接近零）时，后续采样贡献趋近于 0：

```
后续最大可能颜色贡献 ≤ T_n × max_color = T_n × 1.0

若 T_n < 0.01：
  后续所有采样的最大贡献 < 1% × 最大颜色值

在 8-bit 颜色空间（256 级）：
  误差 ≤ 0.01 × 255 = 2.56 个灰度级（人眼难以分辨）

在 16-bit HDR 颜色：
  误差 ≤ 0.01 × 65535 ≈ 655（可能可见，需根据场景调整阈值）
```

**不同阈值对比**：

| 终止阈值 (T_n <) | 最大误差 | 性能影响 | 适用场景 |
|:---:|:---:|:---:|:---:|
| 0.05 | 5% | 大（提前终止更多）| 实时预览 |
| 0.02 | 2% | 中 | 交互式查看 |
| 0.01 | 1% | 小（推荐）| 通用 |
| 0.001 | 0.1% | 极小 | 高质量渲染 |
| 0.0001 | 0.01% | 几乎无 | 离线渲染 |

### 4.3 后向合成 vs 前向合成的关系

**后向合成**（Back-to-Front）：从远到近合成，不支持 ERT。
**前向合成**（Front-to-Back）：从近到远合成，天然支持 ERT。

```
后向合成（无法 ERT）：
  最终颜色 = C_n × α_n + C_{n-1} × α_{n-1} × (1-α_n) + ...
  无法预测后续贡献，必须算完所有步

前向合成（可以 ERT）：
  维护透射率 T，当 T < 阈值时后续贡献已可忽略
  → 立即终止，节省大量采样
```

**现代体绘制几乎全部使用前向合成**，正是因为它支持 ERT。

### 4.4 与 ESS 的协同效应

```
理想情况（球体，外围 80% 为空）：

无优化：每光线平均 200 步
  → 100% 时间采样（大量无效采样）

仅 ESS（brick=8）：
  → 外部 80% 空区域被跳过，每光线约 40-60 步
  → 提升约 3-4×

仅 ERT（内部快速变不透明）：
  → 光线在穿入体后迅速达到饱和，节省后段
  → 提升约 1.5-2×

ESS + ERT 协同：
  → ESS 快速跳过外部空区
  → ERT 在光线穿透核心后立即终止
  → 每光线约 20-40 步
  → 综合提升约 5-10×
```

---

## 5. 自适应步长优化

### 5.1 基本思路

固定步长的缺陷：
- 在空旷区域（密度为 0），小步长浪费 GPU 时间
- 在等值面附近（密度快速变化），大步长导致走样（aliasing）

**自适应步长**根据当前位置的密度和梯度动态调整：

```
if 当前密度 < 低阈值（空旷区域）:
    使用大步长（跳过）
elif 当前密度在 TF 有效区间（有颜色/不透明度）:
    使用标准步长
elif 梯度幅值很大（等值面附近）:
    使用小步长（精细采样）
```

### 5.2 基于 TF 不透明度反推步长

```glsl
// 自适应步长着色器片段
float density = texture(uVolume, pos).r;
vec4 tfColor = texture(uTF, density);

// 根据不透明度决定步长
float adaptiveStep;
if (tfColor.a < 0.001) {
    // 完全透明区域：大步长跳跃
    adaptiveStep = uBigStepSize;   // 例如 0.02（默认的 4 倍）
} else if (tfColor.a > 0.5) {
    // 高不透明度区域（可能是等值面）：小步长
    adaptiveStep = uSmallStepSize; // 例如 0.002（默认的 0.4 倍）
} else {
    // 中等不透明度：标准步长
    adaptiveStep = uStepSize;      // 例如 0.005
}

pos += rayDir * adaptiveStep;
```

### 5.3 梯度幅值自适应

在梯度大的区域（等值面附近），步长应更小以避免漏掉细节：

```glsl
// 计算局部梯度幅值（中心差分）
vec3 grad = vec3(
    texture(uVolume, pos + vec3(h, 0, 0)).r - texture(uVolume, pos - vec3(h, 0, 0)).r,
    texture(uVolume, pos + vec3(0, h, 0)).r - texture(uVolume, pos - vec3(0, h, 0)).r,
    texture(uVolume, pos + vec3(0, 0, h)).r - texture(uVolume, pos - vec3(0, 0, h)).r
) / (2.0 * h);

float gradMag = length(grad);

// 梯度越大，步长越小（最小不低于 minStepSize）
float gradStep = uStepSize / max(1.0, gradMag * uGradSensitivity);
gradStep = max(gradStep, uMinStepSize);
```

---

## 6. 加速算法完整着色器代码（accel.frag）

```glsl
#version 450 core
// accel.frag — 带 ESS + ERT + 自适应步长的体绘制片段着色器

out vec4 FragColor;

// 体数据和 TF
uniform sampler3D uVolume;       // 原始体（R32F）
uniform sampler3D uMinMaxTex;    // MinMax brick 纹理（RG32F）
uniform sampler1D uTF;           // 传递函数（RGBA）

// 相机和光线
uniform vec3 uCamPos;            // 世界坐标摄像机位置
uniform mat4 uInvModel;          // 逆模型矩阵（世界→体坐标）

// 渲染参数
uniform float uStepSize;         // 标准步长（归一化，如 0.005）
uniform float uBrickSizeNorm;    // brick 大小（归一化，如 8/128=0.0625）
uniform float uTFMinThreshold;   // TF 可见密度下界（如 0.1）
uniform int   uMaxSteps;         // 最大步数（如 512）
uniform bool  uEnableESS;        // 是否启用 Empty Space Skipping
uniform bool  uEnableERT;        // 是否启用 Early Ray Termination

// 顶点着色器传入的光线入射点（体坐标，[0,1]^3）
in vec3 vRayEntry;

// ─── 光线-AABB 相交测试 ─────────────────────────────────────────
bool rayAABB(vec3 ro, vec3 rd,
             vec3 boxMin, vec3 boxMax,
             out float tNear, out float tFar) {
    vec3 invRd = 1.0 / rd;
    vec3 t0 = (boxMin - ro) * invRd;
    vec3 t1 = (boxMax - ro) * invRd;
    vec3 tMin = min(t0, t1);
    vec3 tMax = max(t0, t1);
    tNear = max(max(tMin.x, tMin.y), tMin.z);
    tFar  = min(min(tMax.x, tMax.y), tMax.z);
    return tNear <= tFar && tFar > 0.0;
}

void main() {
    // ─── 1. 重建光线方向（体坐标系）──────────────────────────────
    vec3 camPosObj = (uInvModel * vec4(uCamPos, 1.0)).xyz;
    vec3 rayDir = normalize(vRayEntry - camPosObj);

    // ─── 2. 计算光线在体内的行进范围 ─────────────────────────────
    float tNear, tFar;
    if (!rayAABB(camPosObj, rayDir, vec3(0.0), vec3(1.0), tNear, tFar)) {
        FragColor = vec4(0.0);  // 光线不穿过体
        return;
    }
    tNear = max(tNear, 0.0);  // 不能从摄像机后方开始

    // ─── 3. 初始化累积变量 ───────────────────────────────────────
    vec3 accColor = vec3(0.0);   // 累积颜色
    float transmit = 1.0;        // 当前透射率（从 1.0 开始递减）

    vec3 pos = camPosObj + rayDir * (tNear + uStepSize * 0.5);

    // ─── 4. 光线步进主循环 ───────────────────────────────────────
    for (int i = 0; i < uMaxSteps; ++i) {
        // 检查是否出界
        if (any(lessThan(pos, vec3(0.0))) ||
            any(greaterThan(pos, vec3(1.0)))) break;

        // ── ESS：查询 brick 的 max 密度 ──
        if (uEnableESS) {
            float brickMax = texture(uMinMaxTex, pos).g;  // G 通道 = max
            if (brickMax < uTFMinThreshold) {
                // 整个 brick 透明，跳过
                // 跳跃距离 = brick 大小（至少跳过当前 brick）
                pos += rayDir * uBrickSizeNorm;
                continue;
            }
        }

        // ── 正常采样 ──
        float density = texture(uVolume, pos).r;
        vec4 tfColor  = texture(uTF, density);

        if (tfColor.a > 0.001) {
            // 步长修正（保持不透明度与步长无关）
            float alpha = 1.0 - pow(1.0 - tfColor.a,
                                     uStepSize / 0.005);

            // 前向合成
            accColor  += transmit * tfColor.rgb * alpha;
            transmit  *= (1.0 - alpha);

            // ── ERT：透射率极低时终止 ──
            if (uEnableERT && transmit < 0.01) break;
        }

        pos += rayDir * uStepSize;
    }

    // ─── 5. 输出 ─────────────────────────────────────────────────
    FragColor = vec4(accColor, 1.0 - transmit);
}
```

---

## 7. GPU 时间戳查询

### 7.1 glQueryCounter 使用方法

```cpp
// 性能测试框架
class GPUTimer {
    GLuint queries[2] = {0, 0};  // [0] = 开始，[1] = 结束
    bool   pending = false;       // 是否有等待中的查询
    double lastMs  = 0.0;        // 上一帧的测量结果

public:
    void init() {
        glGenQueries(2, queries);
    }

    void begin() {
        // 记录 GPU 当前时间戳（纳秒）
        glQueryCounter(queries[0], GL_TIMESTAMP);
    }

    void end() {
        glQueryCounter(queries[1], GL_TIMESTAMP);
        pending = true;
    }

    // 尝试读取上一帧的结果（避免 GPU 流水线停顿）
    bool tryRead(double& ms) {
        if (!pending) return false;

        // 检查结果是否可用（非阻塞）
        GLint available = 0;
        glGetQueryObjectiv(queries[1],
                           GL_QUERY_RESULT_AVAILABLE, &available);
        if (!available) return false;

        // 读取时间戳（纳秒）
        GLuint64 t0, t1;
        glGetQueryObjectui64v(queries[0], GL_QUERY_RESULT, &t0);
        glGetQueryObjectui64v(queries[1], GL_QUERY_RESULT, &t1);

        ms = double(t1 - t0) / 1e6;  // 纳秒 → 毫秒
        lastMs = ms;
        pending = false;
        return true;
    }

    double getLastMs() const { return lastMs; }

    void destroy() {
        glDeleteQueries(2, queries);
    }
};

// 主循环使用示例
GPUTimer gpuTimer;
gpuTimer.init();

while (!glfwWindowShouldClose(window)) {
    gpuTimer.begin();
    // ... 渲染调用 ...
    gpuTimer.end();

    double gpuMs;
    if (gpuTimer.tryRead(gpuMs)) {
        // 显示在 ImGui 上
        ImGui::Text("GPU: %.2f ms (%.0f FPS)", gpuMs, 1000.0 / gpuMs);
    }
    glfwSwapBuffers(window);
}
```

### 7.2 CPU 端计时 vs GPU 端计时的区别

```
CPU 端计时（glfwGetTime）：
  测量的是：CPU 提交命令 + 等待 GPU 完成 + 帧缓冲交换 的总时间
  包含：驱动开销、同步等待、VSync 等待
  缺点：会被 VSync 夸大，不反映真实 GPU 工作量

GPU 端计时（GL_TIMESTAMP）：
  测量的是：GPU 实际执行渲染命令的时间
  不受 VSync 影响
  结果是异步的（延迟一帧读取）
  精度通常为 1 纳秒

glfwGetTime 示例（有缺陷的做法）：
  double t0 = glfwGetTime();
  renderFrame();
  glFinish();  // 强制等待 GPU 完成（影响流水线！）
  double t1 = glfwGetTime();
  // t1-t0 包含 CPU 等待时间，不是纯 GPU 时间

推荐做法：
  使用 GL_TIMESTAMP 精确测量 GPU 时间
  使用 ImGui 帧率显示 CPU 总帧时间（包含所有开销）
```

### 7.3 细粒度多阶段计时

```cpp
// 测量各渲染阶段的 GPU 耗时
enum { Q_FRAME_START, Q_ESS_DONE, Q_RAYCASTING_DONE, Q_UI_DONE, Q_COUNT };
GLuint queries[Q_COUNT];
glGenQueries(Q_COUNT, queries);

glQueryCounter(queries[Q_FRAME_START], GL_TIMESTAMP);

// 构建 MinMax 纹理（初始化时，通常只做一次）
buildMinMaxVolume();
glQueryCounter(queries[Q_ESS_DONE], GL_TIMESTAMP);

// Ray casting 渲染
drawVolume();
glQueryCounter(queries[Q_RAYCASTING_DONE], GL_TIMESTAMP);

// ImGui UI
drawUI();
glQueryCounter(queries[Q_UI_DONE], GL_TIMESTAMP);

// 下一帧读取（异步，不阻塞）
// ...
```

---

## 8. 性能测试结果分析

### 8.1 理论加速比推导

设体占总体积的比例为 `f`（0 到 1），传递函数有效密度范围覆盖体积比例为 `v`，则：

```
无优化每光线步数：S₀

ESS 加速（brick=8）：
  跳过比例 ≈ 1 - f × (1 + border_ratio)
  其中 border_ratio ≈ 6/(B) ≈ 0.75（brick 边界体素）
  实际跳过率约 = max(0, 1 - f × 1.75)

ERT 加速（假设光线进入不透明体后平均走 p 步终止）：
  节省比例 ≈ (S₀ - p) / S₀

综合加速比 ≈ S₀ / (S₀ × f × 1.75 + p)
```

### 8.2 不同场景加速差异

| 场景 | 体稀疏度 | ESS 效果 | ERT 效果 | 综合加速 |
|------|:---:|:---:|:---:|:---:|
| 头颅 CT（颅外空气多）| 高（75%）| 极好 | 好 | 6-10× |
| 心脏 CT（血管密集）| 中（50%）| 好 | 中等 | 3-5× |
| 全身 CT | 高（85%）| 极好 | 好 | 8-15× |
| 实心球体（测试）| 低（30%）| 一般 | 好（核心密实）| 2-4× |
| 均匀噪声体（最坏）| 低（0%）| 无效果 | 无效果 | <1×（负优化）|

**关键洞察**：对于均匀充满的体，ESS 无效，且额外的 MinMax 查询会略微降低性能。真实医学数据通常有大量空气/低密度区域，加速效果显著。

### 8.3 Brick Size 对性能的影响（实测框架）

```cpp
// 测试不同 brick size 的性能
void benchmarkBrickSizes(const VolumeData& vol) {
    std::vector<int> brickSizes = {4, 8, 16, 32};
    GPUTimer timer;
    timer.init();

    for (int bs : brickSizes) {
        // 构建对应 brick size 的 MinMax 体
        MinMaxVolume mmVol;
        mmVol.build(vol.data, vol.W, vol.H, vol.D, bs);

        // 渲染 100 帧取平均
        double totalMs = 0.0;
        for (int frame = 0; frame < 100; ++frame) {
            timer.begin();
            renderWithMinMax(mmVol, bs);
            timer.end();
            double ms;
            timer.tryRead(ms);  // 实际延迟一帧
            totalMs += ms;
        }

        printf("BrickSize=%2d: avg GPU = %.2f ms (%.0f FPS)\n",
               bs, totalMs / 100.0, 100000.0 / totalMs);
    }
}
```

---

## 9. 加速算法决策流程图

```mermaid
flowchart TD
    START([开始新帧]) --> INIT[初始化光线\n计算 tNear / tFar]
    INIT --> LOOP{pos 在体内?}

    LOOP -- 否 --> OUTPUT[输出累积颜色]
    OUTPUT --> END([帧结束])

    LOOP -- 是 --> ESS_CHECK{启用 ESS?}

    ESS_CHECK -- 是 --> QUERY_MM[查询 MinMaxTex\n获取当前 brick 的 max 密度]
    QUERY_MM --> EMPTY{brickMax\n< TFMinThreshold?}

    EMPTY -- 是 --> SKIP[大步跳过\npos += brickSizeNorm × rayDir\n计数: skippedBricks++]
    SKIP --> LOOP

    EMPTY -- 否 --> SAMPLE_VOL
    ESS_CHECK -- 否 --> SAMPLE_VOL[采样 Volume\ndensity = texture3D]

    SAMPLE_VOL --> SAMPLE_TF[查询传递函数\ncolor + alpha = TF\ndensity]

    SAMPLE_TF --> ALPHA_CHECK{alpha > 0.001?}
    ALPHA_CHECK -- 否 --> ADVANCE[pos += stepSize]
    ADVANCE --> LOOP

    ALPHA_CHECK -- 是 --> COMPOSITE[前向合成\naccColor += transmit × color × alpha\ntransmit × = 1 - alpha]

    COMPOSITE --> ERT_CHECK{启用 ERT\n且 transmit < 0.01?}
    ERT_CHECK -- 是 --> TERM[提前终止\n计数: ertTerminated++]
    TERM --> OUTPUT

    ERT_CHECK -- 否 --> ADVANCE

    style SKIP fill:#e8f4f8,stroke:#2980b9
    style TERM fill:#ffeeba,stroke:#f39c12
    style COMPOSITE fill:#d4edda,stroke:#27ae60
    style QUERY_MM fill:#f8d7da,stroke:#c0392b
```

---

## 10. 工业级加速技术展望

### 10.1 VDB（OpenVDB）稀疏体素格式

OpenVDB 是梦工厂开发、现已开源的工业级稀疏体格式，被 Houdini、Blender、VTK 等广泛使用：

```
VDB 三层树结构：
  Root Node（根节点）：哈希表，映射宏网格坐标到子节点
  Internal Nodes（内部节点）：固定大小的位掩码，标记活跃子节点
  Leaf Nodes（叶节点）：固定大小（8³）体素存储

优点：
  - 极高稀疏性（空区域零内存占用）
  - O(1) 随机访问
  - 完美支持大规模体数据（人体 CT 全身，2048³+）

GPU 上使用 VDB：
  - NanoVDB（NVIDIA）：VDB 的 GPU 优化版本
  - 可直接在 GLSL/CUDA 中查询
```

### 10.2 稀疏体素八叉树（SVO）与光线追踪

```
现代实时 GI 渲染引擎中的体绘制加速：
  - SVO (Sparse Voxel Octree)：GigaVoxels 论文（2009）
  - 基于 CUDA/OptiX 的硬件光线追踪加速
  - BVH（包围体层次）加速体数据的射线相交

工业工具链：
  - NVIDIA IndeX：实时大规模医学体可视化
  - ParaView + OSPRay：CPU/GPU 混合渲染
  - 3D Slicer GPU Ray Casting 模块
```

### 10.3 深度学习加速（前沿）

```
近年研究方向：
  1. NeRF（Neural Radiance Field）：用神经网络代替体数据存储
     - 极高压缩比（原体积 1/100 的模型）
     - 渲染慢（推断昂贵）

  2. 学习型 Empty Space Skipping：
     - 训练网络预测哪些区域有贡献
     - 在相机路径变化时动态更新预测

  3. 超分辨率：用低分辨率体 + AI 上采样代替高分辨率采样
```

---

## 11. 常见问题与调试

### Q1：ESS 开启后出现"洞"或缺失细节

**原因**：TF 阈值设置过高，或 brick size 太大导致边界细节丢失。
**诊断**：
```glsl
// 调试模式：用颜色标注 ESS 跳过的像素
if (isSkippedByESS) FragColor = vec4(1.0, 0.0, 0.0, 1.0);  // 红色标注
```
**解法**：降低 `tfMinThreshold`（如从 0.1 降至 0.05），减小 `brickSize`。

### Q2：开启加速后性能反而下降

**原因**：MinMax 纹理查询开销超过节省的步数。通常发生在：
- 体非常密集（空区域很少，ESS 几乎从不触发）
- MinMax 纹理太大（频繁 cache miss，尤其是 brick_size=4）
- 每次跳过只跳过 1 个 brick（跳过距离 < stepSize）

**解法**：
- 增大 brickSize（减少 MinMax 纹理大小）
- 检查体的稀疏程度（用直方图工具）
- 确保 brickSizeNorm > stepSize（否则 ESS 无法跳过任何步骤）

### Q3：帧率波动大

**原因**：ERT 的提前终止时机随视角变化——某些角度光线穿过大量物质快速达到饱和，某些角度穿过稀疏区域慢。
**解法**：属于正常现象，用滑动平均（moving average）平滑显示帧率。

### Q4：不同 GPU 上加速效果差异大

**原因**：GPU L1/L2 cache 大小不同，小 cache 的 GPU 对频繁切换纹理（volume + MinMax）的惩罚更大。
**解法**：在目标 GPU 上实测最优 brickSize，不要假设固定最优值。

---

## 12. 练习题

**练习 1**（难度：中）：修改 `MinMaxVolume::build()`，使其支持增量更新。当体数据的某个矩形区域 `[x0,x1]×[y0,y1]×[z0,z1]` 被修改后，只重建受影响的 brick，而非重建整个 MinMax 纹理。

> **提示**：计算受影响的 brick 范围 `bx0 = x0/brickSize`，`bx1 = x1/brickSize`，只对这些 brick 调用 `updateBrick()`。

**练习 2**（难度：中）：在着色器中实现**梯度幅值跳过**——若某 brick 的最大密度在 TF 有效范围内，但该位置的梯度幅值极低（均匀区域，对光照贡献极小），也可跳过（适用于 MPR + Phong 光照模式）。

> **提示**：需要额外构建一个 MaxGradient MinMax 纹理，在 ESS 判断中同时检查 `brickMaxGrad < gradThreshold`。

**练习 3**（难度：高）：实现**分层 ESS**：先用 brick_size=32 快速跳过大区域，在命中时再用 brick_size=8 细化。需要构建两个 MinMax 纹理，光线步进时先查大层，再查小层。描述该方案与单层 ESS 相比的优劣及性能测试结果。

> **提示**：大层 brick 命中后，不直接采样 volume，而是在该 32³ 区域内以 8³ 为单位再做一次循环。

**练习 4**（难度：中）：在 ImGui 中添加一个可视化模式，用不同颜色标记"被 ESS 跳过的像素"（蓝色）和"被 ERT 终止的像素"（黄色）。这需要在着色器中增加一个附加输出（gl_FragData[1]），或使用颜色编码。

> **提示**：使用 `GL_COLOR_ATTACHMENT1` 输出调试颜色，或在 accColor 中编码调试信息（如将 R 通道设为 1 表示 ESS，G 通道设为 1 表示 ERT），在单独的全屏 pass 中可视化。

**练习 5**（难度：高）：实现**自适应步长优化**的完整版本：根据 TF 不透明度动态在 `[minStep, maxStep]` 之间调整步长（`minStep = 0.001`, `maxStep = 0.02`），并与固定步长对比帧率和视觉质量。用 ImGui 滑块暴露 `minStep` 和 `maxStep` 参数，允许实时调整。

> **提示**：`adaptiveStep = mix(minStep, maxStep, 1.0 - tfColor.a)`。注意累积合成时需要根据实际步长做步长修正（`alpha_corrected = 1 - pow(1 - alpha_base, actualStep / referenceStep)`）。

---

## 参考资料

- Engel et al., "Real-Time Volume Graphics", AK Peters, 2006
- Krüger & Westermann, "Acceleration Techniques for GPU-based Volume Rendering", IEEE Visualization 2003
- NVIDIA GPU Gems 3, Chapter 39 "Volume Rendering Techniques"
- OpenGL 4.5 Specification, Section 8.14 (Texture Queries)
- Roofline Model: Williams et al., "Roofline: An Insightful Visual Performance Model", CACM 2009
- GigaVoxels: Crassin et al., "GigaVoxels: Ray-Guided Streaming for Efficient and Detailed Voxel Rendering", I3D 2009
- OpenVDB: Museth, "VDB: High-Resolution Sparse Volumes with Dynamic Topology", ACM TOG 2013
