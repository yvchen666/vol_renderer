# Module04 MIP Renderer

## 概述

本模块实现三种经典的**密度投影（Intensity Projection）**算法：

| 算法 | 全称 | 核心操作 |
|------|------|----------|
| MIP  | Maximum Intensity Projection | `max(density)` |
| MinIP | Minimum Intensity Projection | `min(density)` |
| AverageIP | Average Intensity Projection | `mean(density)` |

这三种算法都是 Ray Casting 的特殊形式：沿光线步进采样，但不做 Alpha 合成，而是对所有采样值做某种聚合统计。

---

## 1. MIP 原理与医学应用

### 1.1 算法核心

MIP 的数学表达极为简洁：

```
MIP(ray) = max{ density(p) | p ∈ ray ∩ volume }
```

沿光线上每个采样点 p 读取密度值，保留最大值作为最终像素亮度。

**特点**：
- 对比度高的高密度结构（骨骼、造影剂充填血管）会"穿透"前景，直接显示
- 完全不考虑深度顺序，无法判断结构的前后关系
- 计算量低，没有 Alpha 合成的递推开销

### 1.2 医学应用：CTA 血管造影

CT 血管造影（CTA, CT Angiography）是 MIP 最重要的应用场景：

1. **造影剂注射**：碘造影剂经静脉注射，随血液循环进入血管
2. **CT 扫描**：采集体数据，血管内充填造影剂，密度远高于周围软组织
3. **MIP 重建**：从任意角度对体数据做 MIP，高密度血管清晰显示

**临床价值**：
- 冠状动脉 CTA：评估冠心病、动脉粥样硬化斑块
- 脑血管 CTA：蛛网膜下腔出血、动脉瘤、AVM（动静脉畸形）
- 主动脉 CTA：主动脉夹层、腹主动脉瘤
- 下肢动脉 CTA：周围血管病变、支架随访

**优势**：相比传统 DSA（数字减影血管造影），CTA+MIP 无创、快速，可同时评估血管壁

### 1.3 MIP 的局限性

| 问题 | 描述 |
|------|------|
| 深度模糊 | 前后重叠的高密度结构无法分辨层次 |
| 骨骼遮挡 | 骨骼密度高，常遮挡血管，需手动去除骨骼 |
| 低对比度病变 | 与背景密度相近的病变（如等密度血肿）可能被遮挡 |
| 流向信息缺失 | 无法显示血流方向 |

---

## 2. MinIP 原理与应用

### 2.1 算法

```
MinIP(ray) = min{ density(p) | p ∈ ray ∩ volume }
```

取光线上最小密度值，通常对结果取反以便显示（低密度区显示为亮）。

### 2.2 应用场景

- **气道树重建**：肺部气道（充满空气，密度极低）用 MinIP 可清晰显示支气管树
- **磁共振水成像**：T2 加权下液体信号高，MinIP 可显示含液体管道（如胆管、胰管）
- **肺气肿评估**：肺气肿区域密度低，MinIP 可量化气肿范围

### 2.3 与 MIP 的对比

| 属性 | MIP | MinIP |
|------|-----|-------|
| 敏感结构 | 高密度（骨、血管） | 低密度（气道、液体） |
| 典型应用 | CTA 血管 | 气道树、水成像 |
| 显示方式 | 亮=高密度 | 亮=低密度（通常取反） |

---

## 3. AverageIP 原理与应用

### 3.1 算法

```
AverageIP(ray) = (1/N) * Σ density(p_i)
```

对光线上所有采样点的密度值求均值。

### 3.2 特点

- 效果类似传统 X 光投影（线积分投影）
- 平滑，不会突出单一高密度点
- 对整体密度分布的积分近似
- 可用于模拟 DRR（数字重建放射影像），在放疗计划中与真实 X 光配准

---

## 4. 投影方向的影响

### 4.1 正交投影 vs 透视投影

本模块使用**透视投影**，光线从相机位置发出（辐射状）。医学软件中常用**正交投影**（平行光线）：

| 类型 | 光线方向 | 效果 |
|------|----------|------|
| 正交 | 所有光线平行 | 无透视形变，结构大小不随深度变化 |
| 透视 | 从焦点发出 | 有近大远小，更符合人眼视觉 |

正交 MIP 在医学诊断中更常用，因为结构尺寸需要准确测量（如血管直径）。

### 4.2 投影角度

绕不同轴旋转观察 MIP 图像，可以：
- 判断血管走行方向
- 发现不同角度下的血管重叠（某角度清晰，另一角度重叠）
- 通过旋转 MIP 动画（cinematic MIP）直观显示血管空间关系

---

## 5. Mermaid 算法流程图

```mermaid
flowchart TD
    A[输入: 光线方向 rayDir, 相机位置 camPos] --> B[与 AABB 求交<br>得到 tEntry, tExit]
    B --> C{tEntry < tExit?}
    C -- No --> D[discard 丢弃片段]
    C -- Yes --> E[初始化累积变量<br>mipVal=0, minVal=1, sum=0]
    E --> F[步进循环 i=0..steps]
    F --> G[采样 density = texture3D pos]
    G --> H[更新 mipVal = max mipVal density]
    G --> I[更新 minVal = min minVal density]
    G --> J[sum += density; count++]
    H & I & J --> K{越界或达步数上限?}
    K -- No --> F
    K -- Yes --> L{uMode?}
    L -- MIP --> M[result = mipVal]
    L -- MinIP --> N[result = 1 - minVal]
    L -- AverageIP --> O[result = sum / count]
    M & N & O --> P[输出 fragColor = vec4 result]
```

---

## 6. 代码关键部分讲解

### 6.1 程序化体数据生成

```cpp
// 多个球体叠加，每个球体代表一个血管节点
for (auto& sp : spheres) {
    float dist = glm::length(pos - sp.center);
    float val  = sp.density * glm::clamp(1.0f - dist / sp.radius, 0.0f, 1.0f);
    maxVal = std::max(maxVal, val);
}
```

采用**线性衰减球体**叠加：距球心越远密度越低，在球表面降为 0。多个球体取最大值，模拟连续血管网络。

### 6.2 AABB 光线相交（Slab Method）

```glsl
vec3 tMin = (vec3(0.0) - origin) / dir;
vec3 tMax = (vec3(1.0) - origin) / dir;
vec3 t0   = min(tMin, tMax);
vec3 t1   = max(tMin, tMax);
float tEntry = max(max(t0.x, t0.y), t0.z);
float tExit  = min(min(t1.x, t1.y), t1.z);
```

这是经典的 **Slab Method**：对每个轴独立求光线与两个平面的交点 t，取各轴入射 t 的最大值和出射 t 的最小值。若 tEntry > tExit 则无交叉。

**注意**：当 `dir` 某分量为 0 时，GLSL 的 `1.0/0.0 = +inf`，`-1.0/0.0 = -inf`，`min/max` 对 inf 依然正确，所以不需要特判。

### 6.3 步长自适应

```glsl
float stepSize = (tExit - tEntry) / float(uSteps);
```

步长根据光线在体内的实际长度和步数动态计算，保证无论从哪个方向观察，采样密度大致一致（避免斜视角时采样过稀）。

### 6.4 MinIP 反转显示

```glsl
} else if (uMode == 1) {
    result = 1.0 - minipVal;
}
```

MinIP 通常取反：低密度（接近 0）显示为亮（接近 1），使气道树等低密度结构以白色显示，更符合医学习惯。

---

## 7. 性能分析

| 步数 | 帧时间（参考） | 质量 |
|------|--------------|------|
| 64   | ~1ms  | 锯齿明显，仅供预览 |
| 128  | ~2ms  | 较好，实时交互 |
| 256  | ~4ms  | 高质量，诊断级 |
| 512  | ~8ms  | 最高质量，可能卡顿 |

MIP 相比 DVR 性能更好，因为：
1. 不需要 Over 合成（无 Alpha 累积，无 early exit 逻辑）
2. 可以并行计算（各步骤独立，适合 SIMD）

---

## 8. 练习题

### 练习 1：局部 MIP（slab MIP）

医学实践中常用"slab MIP"：只对体数据中某个深度范围做 MIP，避免前后结构重叠。

**任务**：在 ImGui 面板中添加两个滑条 `slabMin`、`slabMax`（范围 0.0~1.0），在 fragment shader 中只对 `t ∈ [slabMin * tExit, slabMax * tExit]` 范围内的采样点计算 MIP。

**提示**：修改步进起始点和终止条件。

---

### 练习 2：彩色 MIP（color MIP）

标准 MIP 输出灰度图，但可以将密度值映射到颜色 LUT，实现彩色 MIP。

**任务**：添加一个 1D 颜色查找表纹理（`sampler1D uColorLUT`），在 fragment shader 中用最终的 `mipVal` 查询颜色。实现至少两个预设：伪彩色（热图）和骨窗（黑白）。

---

### 练习 3：正交投影 MIP

当前实现使用透视投影（光线从相机位置发出）。

**任务**：在 ImGui 中添加"正交/透视"切换。正交模式下，所有光线方向相同（垂直于视平面），光线起点从近裁剪面均匀分布。修改 vertex/fragment shader 或 CPU 端参数传递实现。

**提示**：正交模式下，`uCameraPos` 的概念改变了——每个片段的光线起点不同，可以通过传递逆 VP 矩阵在 shader 中重建世界坐标。

---

### 练习 4：MIP 与 DVR 混合模式

某些医学可视化软件支持"MIP+DVR"叠加：先做 DVR Over 合成，再将 MIP 结果与 DVR 结果按权重混合。

**任务**：在 fragment shader 中同时实现 DVR（Over 合成，参考 module03）和 MIP，添加 `uBlend`（0.0~1.0）控制混合权重：
```
finalColor = mix(dvrColor, vec4(mipVal), uBlend)
```
在 ImGui 中添加混合滑条。
