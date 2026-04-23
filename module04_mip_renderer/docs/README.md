# Module04 MIP Renderer — 密度投影算法完全指南

## 学习目标

完成本模块后，你将能够：

1. **理解三种密度投影算法的数学原理**：MIP、MinIP、AverageIP 的公式推导与直觉理解
2. **掌握 Ray Casting 步进框架**：光线与 AABB 求交（Slab Method）、步进循环结构
3. **理解 MIP 的医学应用场景**：CTA 血管造影、MRA、肺结节筛查、骨骼成像
4. **理解 MinIP 的气道重建原理**：为什么低密度结构需要 MinIP 而非 MIP
5. **掌握 AverageIP 与 DRR 的等价关系**：线积分投影的物理意义
6. **分析步数 N 对结果质量的影响**：奈奎斯特采样定理在体绘制中的应用
7. **理解投影方向对 MIP 结果的影响**：正交 vs 透视、厚板 MIP、旋转角度策略
8. **掌握 MIP 的性能特点**：为什么 MIP 比 DVR 快，以及 early exit 的适用限制

---

## 1. 密度投影算法概述

密度投影（Intensity Projection）是体绘制中最简单也最实用的一类算法。其共同特征是：

- 对每条光线，沿光线步进采样体数据
- **不做 Alpha 合成**，而是对所有采样值做某种聚合统计
- 最终将聚合结果作为该像素的亮度输出

这与直接体绘制（DVR）形成鲜明对比：DVR 需要对每个采样点做 Over 合成，而密度投影只需要一个简单的聚合操作。

### 1.1 MIP（最大密度投影）原理

MIP 的数学表达极为简洁：

```
MIP(ray) = max{ f(p) | p ∈ ray ∩ Volume }
```

沿光线上每个采样点 p 读取密度值 f(p)，保留**最大值**作为最终像素亮度。

**物理直觉**：想象把三维体数据"压扁"成一张图，每个像素代表该列中最亮（最高密度）的体素。高密度结构无论处于光线的哪个深度位置，都能"透过"低密度组织直接显示。

**数值特性**：
- 初始值：`mipVal = 0.0`（假设密度归一化到 [0,1]）
- 更新规则：`mipVal = max(mipVal, density)`
- 输出范围：`[0, 1]`，与体数据密度范围一致

### 1.2 MinIP（最小密度投影）原理

```
MinIP(ray) = min{ f(p) | p ∈ ray ∩ Volume }
```

取光线上所有采样点的**最小值**，突出低密度结构。

**关键细节**：初始值必须设为 `1.0`（而非 0.0），否则最小值永远是 0：

```glsl
float minipVal = 1.0;   // 初始值为最大可能值，确保第一次 min 操作有效
// ...
minipVal = min(minipVal, density);
```

**显示惯例**：MinIP 结果通常取反显示（`result = 1.0 - minipVal`），使低密度（空气）显示为亮色，符合医学习惯。

### 1.3 AverageIP（平均密度投影）原理

```
AverageIP(ray) = (1/N) * Σᵢ f(pᵢ)
```

对光线上所有**有效**采样点（在体内的采样点）的密度值求算术平均。

**注意**：必须只统计 `inBounds(pos)` 为真的采样点，避免将体外的零值计入平均：

```glsl
// 正确：只累加有效采样
sumVal += density;
++validCount;
// 最终：
result = (validCount > 0) ? (sumVal / float(validCount)) : 0.0;
```

### 1.4 三种算法对比表

| 算法 | 数学操作 | 初始值 | 医学用途 | 优点 | 缺点 |
|------|----------|--------|----------|------|------|
| MIP | max(density) | 0.0 | CTA 血管、骨骼 | 高密度结构清晰、对比度高 | 丢失深度信息、骨骼遮挡血管 |
| MinIP | min(density) | 1.0 | 气道树、肺气肿 | 低密度管道清晰显示 | 只能显示最低密度，信息单一 |
| AverageIP | mean(density) | N/A | DRR、放疗计划 | 类似 X 光、整体结构清晰 | 对比度低、细节模糊 |

---

## 2. MIP 医学应用详解

### 2.1 CT 血管造影（CTA）

CT 血管造影是 MIP 最核心的临床应用，其流程如下：

1. **造影剂注射**：碘造影剂（350~400 mgI/mL）经外周静脉注射，随血液循环进入目标血管
2. **CT 扫描时机**：在造影剂浓度达峰时（团注追踪法触发）进行螺旋 CT 扫描
3. **重建体数据**：将轴位切层数据重建为各向同性体素的三维体数据
4. **MIP 投影**：从任意角度做 MIP，充填造影剂的血管（CT 值 200~400 HU）远高于周围软组织（0~80 HU），清晰显示

**为什么 MIP 适合 CTA？**

造影剂的 CT 值远高于周围组织，形成天然的"高对比度屏障"。MIP 的 max 操作使这些高密度血管"穿透"任何低密度组织，无论血管深度如何，都能显示在投影图中。这等价于：观察者能透过软组织"直视"血管。

**主要临床应用**：

| 部位 | 疾病 | MIP 优势 |
|------|------|----------|
| 冠状动脉 | 冠心病、斑块、支架 | 弯曲走行的冠脉全程显示 |
| 脑血管 | 动脉瘤、AVM、血管狭窄 | Willis 环及分支清晰可见 |
| 主动脉 | 夹层、瘤样扩张 | 主动脉全程及重要分支 |
| 下肢动脉 | 闭塞、支架随访 | 下肢动脉树从盆腔到足部 |
| 肾动脉 | 肾动脉狭窄 | 肾动脉起始段精确显示 |

### 2.2 MRA（磁共振血管造影）

MRI 中，流动的血液在特定序列（如 TOF-MRA, Time-of-Flight MRA）中信号强度远高于静止组织。MIP 对 MRI 体数据同样有效：

- **TOF-MRA**：流动血液的自旋被新鲜质子连续替换，信号强（亮），MIP 将其显示出来
- **无造影剂**：不需要注射造影剂，适合对碘过敏或肾功能不全患者
- **典型应用**：脑血管 MRA、颈动脉 MRA、肾动脉 MRA

**MRA vs CTA MIP**：
- MRA MIP：软组织信号较低，背景干净，无骨骼干扰
- CTA MIP：分辨率更高，但需去骨处理

### 2.3 肺结节筛查（低剂量 CT）

低剂量 CT（LDCT）肺癌筛查中，厚板 MIP（Thick Slab MIP）是重要的辅助工具：

- **标准轴位**：层厚 1mm，阅片工作量大（200~300 张/例）
- **厚板 MIP**：将相邻 5~10mm 范围做 MIP，生成较少张数的"投影图"
- **优势**：小结节（3~5mm）在单层面可能被遗漏，但在 MIP 投影图中更容易被发现

**为什么 MIP 能发现小结节？**

肺结节密度（-100 ~ +100 HU）高于周围肺组织（-700 ~ -900 HU），在 MIP 中会"浮现"在肺野中。薄层 MIP 在噪声控制和结节可见性之间取得平衡。

### 2.4 骨骼成像

骨骼（密度 400~1000 HU，皮质骨可达 1800 HU）是天然的高密度结构，MIP 无需造影剂即可清晰显示：

- **骨折线显示**：从最佳角度观察骨折形态
- **骨密度分布**：骨皮质 vs 骨松质的密度差异
- **植入物随访**：骨钉、钢板、假体位置

**局限性**：骨骼常遮挡血管，CTA 后处理时通常需要先做"骨骼去除"（Bone Subtraction），再对剩余数据做 MIP。

---

## 3. MinIP 医学应用详解

### 3.1 气道重建（支气管、气管）

肺部气道内充满空气（CT 值约 -1000 HU），与周围肺组织（-700 ~ -900 HU）及胸壁有显著密度差异。MinIP 可清晰显示气管、主支气管、叶支气管乃至节段支气管：

**临床应用**：
- **支气管扩张**：气道异常扩张的范围和程度
- **气管插管定位**：气管导管、支气管镜的位置确认
- **异物定位**：儿童误吸异物的位置（气道内低密度阴影）
- **肿瘤侵犯评估**：支气管腔内肿瘤的累及范围

**技术要点**：气道 MinIP 通常配合窗口设置（肺窗：WW=-600, WL=-1600）使用，突出气道内腔。

### 3.2 结肠检查（CT 结肠成像）

CT 结肠镜检查（CTC）前需要肠道准备（清洁灌肠）并充气扩张结肠。MinIP 用于：

- **结肠内腔显示**：充气结肠（-1000 HU）的全程显示
- **结肠皱襞评估**：肠壁内气体的分布
- **替代传统内镜**：创伤小，适合不耐受肠镜的患者

### 3.3 肺气肿评估

肺气肿区域由于肺泡破坏，局部含气量增加，CT 值极低（-950 HU 以下）。MinIP 可：

- **量化气肿范围**：像素值低于阈值（如 -950 HU）的比例
- **分布分析**：小叶中央型、全小叶型、间隔旁型肺气肿的分布差异
- **随访评估**：治疗（如支气管镜肺减容术）前后的比较

---

## 4. AverageIP 特性详解

### 4.1 等同于 X 射线 DRR（数字重建放射图像）

数字重建放射图像（DRR, Digitally Reconstructed Radiograph）是放疗计划中的核心工具，其数学本质是 Beer-Lambert 定律的线积分：

```
DRR(u,v) = exp(-∫ μ(x,y,z) dl)
```

其中 μ 是线性衰减系数，与 CT HU 值线性相关。在体数据已归一化到 [0,1] 且忽略指数的情况下，AverageIP 是对这个积分的近似：

```
AverageIP ≈ (1/L) · ∫₀ᴸ f(s) ds
```

与真实 DRR 相比，AverageIP 更简单（不做 exp 运算），但视觉效果类似。

### 4.2 对比度低但整体结构清晰

AverageIP 的特点是"平均化"：
- **高密度结构**（骨骼）：被大量低密度背景"稀释"，不如 MIP 突出
- **整体分布**：所有密度层次都有贡献，结构完整但层次感差
- **类 X 光效果**：熟悉 X 光阅片的医生可能更容易接受

### 4.3 放疗计划验证用途

在放射治疗中，DRR/AverageIP 用于与实际 X 光定位片（Portal Image）配准：

1. 从 CT 体数据生成与治疗角度一致的 DRR
2. 与直线加速器拍摄的摆位验证 X 光对比
3. 确认患者体位与计划一致（误差 < 3mm）

这要求 AverageIP 方向必须与治疗床的 Gantry 角度精确匹配。

---

## 5. 算法实现详解

### 5.1 Ray Casting 步进框架（MIP 版本）

完整的 MIP 步进积累实现，每一行都有详细注释：

```glsl
void main()
{
    // ── Step 1: 构建光线 ────────────────────────────────────────────
    // vPos 是包围盒顶点着色器插值的体空间坐标（[0,1]³）
    // uCameraPos 是相机在体空间中的位置（MVP 逆变换得到）
    vec3 rayDir = normalize(vPos - uCameraPos);

    // ── Step 2: 光线与 AABB 求交（Slab Method）────────────────────
    // 对 AABB [0,1]³ 的每个轴，求光线与两个平面的参数 t
    // tMin[i] = (0 - origin[i]) / dir[i]  （与近面交点）
    // tMax[i] = (1 - origin[i]) / dir[i]  （与远面交点）
    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);   // 取 max(0) 避免相机在体内时 tEntry 为负
    float tExit  = t.y;

    // 若无有效交叉（tEntry >= tExit），该片段位于包围盒外，丢弃
    if (tEntry >= tExit) discard;

    // ── Step 3: 计算步长 ────────────────────────────────────────────
    // 步长 = 光线在体内实际长度 / 步数
    // 优点：无论从哪个方向观察，每步对应的世界空间距离大致相同
    float stepSize = (tExit - tEntry) / float(uSteps);

    // 起始位置：入射点 + 半步（避免从边界开始，减少边缘伪影）
    vec3 pos = uCameraPos + rayDir * (tEntry + stepSize * 0.5);

    // ── Step 4: 初始化投影累积变量 ─────────────────────────────────
    float mipVal   = 0.0;   // MIP 初始值：0（任何正密度都大于 0）
    float minipVal = 1.0;   // MinIP 初始值：1（任何密度都小于 1）
    float sumVal   = 0.0;   // AverageIP：累积和
    int validCount = 0;     // AverageIP：有效采样计数

    // ── Step 5: 步进循环 ─────────────────────────────────────────────
    for (int i = 0; i < uSteps; ++i)
    {
        // 跳过体外点（光线端点附近可能出现）
        if (!inBounds(pos)) {
            pos += rayDir * stepSize;
            continue;
        }

        // 从 3D 纹理采样密度值（GPU 三线性插值）
        float density = texture(uVolume, pos).r;

        // MIP：取最大值（max 操作是 MIP 的核心）
        mipVal = max(mipVal, density);

        // MinIP：取最小值
        minipVal = min(minipVal, density);

        // AverageIP：累加
        sumVal += density;
        ++validCount;

        // 步进到下一位置
        pos += rayDir * stepSize;
    }

    // ── Step 6: 根据模式输出结果 ─────────────────────────────────────
    float result = 0.0;
    if (uMode == 0) {
        // MIP 模式：直接输出最大密度
        result = mipVal;
    } else if (uMode == 1) {
        // MinIP 模式：取反（低密度显示为亮），气道呈白色
        result = 1.0 - minipVal;
    } else {
        // AverageIP 模式：防止除以零
        result = (validCount > 0) ? (sumVal / float(validCount)) : 0.0;
    }

    // 伽马修正（略微提升暗部细节）
    result = pow(result, 0.8);
    fragColor = vec4(vec3(result), 1.0);
}
```

### 5.2 步数 N 对结果的影响

步数 N（`uSteps`）决定了沿光线方向的采样频率，直接影响结果质量：

**奈奎斯特采样定理的应用**：若体数据最高频率为 f_max，则采样频率需 ≥ 2·f_max。对于 128³ 体数据，沿对角线方向的体素数约为 128√3 ≈ 222，因此理论上至少需要 256 步才能无损重建。

```
理论最小步数 = √(W² + H² + D²) × 过采样系数
过采样系数通常取 1.5~2.0（保证中间层不漏掉细节）
```

**N 太少时的问题（欠采样伪影）**：

```
N = 32  → 步长 ≈ 体对角线/32，相邻采样点间距远大于体素尺寸
         → 细小血管（直径 1-2 体素）可能完全被跳过
         → MIP 结果出现"虚线"效果（断裂的血管）
         → 图像呈现明显阶梯状（Staircase Artifact）

N = 64  → 基本可接受，细节有轻微损失
N = 128 → 良好质量，适合实时交互
N = 256 → 高质量，适合诊断
N = 512 → 最高质量，性能开销显著增加
```

**建议策略**：交互时用 64~128 步（流畅旋转），确认最终视角后用 256~512 步导出高质量图像。

### 5.3 方向积分的数值稳定性

GLSL 中，当光线方向某分量为零时（光线垂直某轴），会出现除以零。但 GLSL 规范保证：

```
1.0 / 0.0 = +Infinity
-1.0 / 0.0 = -Infinity
```

Slab Method 对 ±Infinity 能正确处理：

```glsl
// 当 dir.x = 0 时：
// tMin.x = (0 - origin.x) / 0 = -inf（若 origin.x > 0）或 +inf（若 origin.x < 0）
// tMax.x = (1 - origin.x) / 0 = +inf 或 -inf
// min(tMin.x, tMax.x) 会选出 -inf，max 后被"淹没"
// 结果：沿 X 方向无限延伸，等价于该轴不限制交叉区间
// 这是正确行为！
```

因此 Slab Method 在 GLSL 中无需特殊处理零方向分量，浮点 Infinity 的行为保证了算法正确性。

---

## 6. 投影方向对结果的影响

### 6.1 正交投影 vs 透视投影 MIP 的视觉差异

本模块使用**透视投影**（Perspective Projection）：光线从相机位置发出，光线方向随像素位置变化。

医学软件通常使用**正交投影**（Orthographic Projection）：所有光线平行，方向一致。

| 属性 | 透视投影 MIP | 正交投影 MIP |
|------|------------|------------|
| 光线方向 | 从焦点发散 | 所有光线平行 |
| 尺寸失真 | 有（近大远小） | 无 |
| 血管测量 | 受深度影响 | 精确（等比例） |
| 临床诊断 | 不推荐 | 推荐 |
| 视觉体验 | 更有立体感 | 平面感强 |

正交 MIP 能保证血管直径测量的准确性（深处和浅处的血管在图像中尺寸相同），这对于计算血管狭窄率（狭窄处/正常处直径比）至关重要。

### 6.2 厚板（Thick Slab）MIP

厚板 MIP 只对体数据中某个深度范围 [d_min, d_max] 进行 MIP 投影：

```glsl
// 厚板 MIP 的步进限制
// slabMin, slabMax 是用户定义的深度范围（0.0~1.0 的体坐标比例）
float slabEntry = tEntry + (tExit - tEntry) * slabMin;
float slabExit  = tEntry + (tExit - tEntry) * slabMax;
float slabStep  = (slabExit - slabEntry) / float(uSteps);
vec3 pos = uCameraPos + rayDir * (slabEntry + slabStep * 0.5);

for (int i = 0; i < uSteps; ++i) {
    float t_curr = slabEntry + slabStep * float(i);
    if (t_curr > slabExit) break;  // 超出厚板范围
    // ... 正常 MIP 逻辑
}
```

**临床意义**：
- 冠状动脉 MIP：只取包含心脏的深度范围，避免前方肋骨遮挡
- 脑血管 MIP：只取颅内范围，避免颅骨遮挡
- 下肢动脉 MIP：分段观察（盆腔段、大腿段、小腿段），避免全程骨骼干扰

### 6.3 旋转角度与血管显示的关系

MIP 投影角度对血管显示有决定性影响。血管的最佳观察角度是其走行方向**垂直**于观察方向（即光线平行于血管走行平面）：

```
最佳角度：光线方向 ⊥ 血管主要走行方向
         → 血管在投影图中显示为最长、最完整的连续结构

最差角度：光线方向 ∥ 血管走行方向
         → 血管在投影图中缩短为点，无法判断走行
```

**旋转 MIP 动画（Rotating MIP）**：将体数据绕固定轴（通常是头-脚轴）旋转 360°，每隔 5° 或 10° 生成一帧 MIP 图，组合成动画。观察者通过视差效果获得三维立体感，同时可找到每段血管的最佳显示角度。

---

## 7. 着色器代码完整注释

### 7.1 mip.vert — 包围盒顶点着色器

```glsl
#version 450 core

// 输入：包围盒顶点位置（体空间，[0,1]³）
layout(location = 0) in vec3 aPos;

// MVP 矩阵：将体空间坐标变换到裁剪空间
// M = 模型矩阵（缩放/旋转，将[0,1]³映射到世界空间）
// V = 视图矩阵（相机变换）
// P = 投影矩阵（透视/正交）
uniform mat4 uMVP;

// 输出：体空间坐标（传递给 fragment shader 用于光线方向计算）
out vec3 vPos;

void main()
{
    // 直接传递体空间坐标（不做变换）
    // Fragment shader 用 vPos（体空间） - uCameraPos（体空间）求光线方向
    vPos = aPos;

    // 裁剪空间位置（用于光栅化和深度测试）
    gl_Position = uMVP * vec4(aPos, 1.0);
}
```

**为什么 vPos 直接传体空间坐标？**

体绘制的 Ray Casting 需要在**体纹理坐标空间**（[0,1]³）中步进，因为 `texture(uVolume, pos)` 要求坐标在 [0,1]³。如果在顶点着色器中把 aPos 变换到世界空间，fragment shader 还需要逆变换回来。直接传 aPos 最高效。

### 7.2 mip.frag — 三模式 Ray Casting 完整注释

```glsl
#version 450 core

// ── 输入/输出 ──────────────────────────────────────────────────────────
in  vec3 vPos;        // 来自顶点着色器的体空间坐标（光栅化插值）
out vec4 fragColor;   // 最终输出颜色

// ── Uniform 参数 ─────────────────────────────────────────────────────
uniform sampler3D uVolume;   // 3D 密度纹理（GL_R32F）
uniform vec3      uCameraPos; // 相机在体空间中的位置
uniform int       uMode;     // 0=MIP, 1=MinIP, 2=AverageIP
uniform int       uSteps;    // 步进次数（64~512）

// ── 辅助函数：边界检查 ─────────────────────────────────────────────────
// 判断体空间坐标 p 是否在 [0,1]³ 内
// 使用 GLSL 内置的 greaterThanEqual/lessThanEqual 向量化比较
bool inBounds(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0.0))) &&
           all(lessThanEqual(p, vec3(1.0)));
}

// ── 辅助函数：AABB 相交（Slab Method）────────────────────────────────
// 输入：光线起点 origin，光线方向 dir（必须归一化）
// 输出：vec2(tEntry, tExit)，光线进入/离开 AABB [0,1]³ 的参数值
// 若 tEntry > tExit，则光线未与 AABB 相交
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    // 对 [0,1]³ 的每个轴，计算光线与两个平面的交点参数
    // 平面 x=0: t = (0 - origin.x) / dir.x
    // 平面 x=1: t = (1 - origin.x) / dir.x
    vec3 tMin = (vec3(0.0) - origin) / dir;
    vec3 tMax = (vec3(1.0) - origin) / dir;

    // 每个轴的"进入 t"（较小值）和"离开 t"（较大值）
    vec3 t0 = min(tMin, tMax);   // 各轴进入参数
    vec3 t1 = max(tMin, tMax);   // 各轴离开参数

    // 整体进入 t：三轴进入 t 的最大值（所有轴都已进入才算真正进入 AABB）
    float tEntry = max(max(t0.x, t0.y), t0.z);

    // 整体离开 t：三轴离开 t 的最小值（任一轴离开就算离开 AABB）
    float tExit  = min(min(t1.x, t1.y), t1.z);

    return vec2(tEntry, tExit);
}

void main()
{
    // 光线方向：从相机位置 → 当前片段的体空间坐标
    vec3 rayDir = normalize(vPos - uCameraPos);

    // 光线与包围盒求交
    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);   // 相机可能在体内，限制为非负
    float tExit  = t.y;

    // 无交叉：此片段不在包围盒投影内
    if (tEntry >= tExit) discard;

    // 步长：均匀等分光线在体内的路程
    float stepSize = (tExit - tEntry) / float(uSteps);

    // 起始采样位置：入射点 + 半步（半像素偏移，避免边界伪影）
    vec3 pos = uCameraPos + rayDir * (tEntry + stepSize * 0.5);

    // 投影累积变量初始化
    float mipVal   = 0.0;   // MIP 最大值累积器（初始 0，保证第一次 max 有效）
    float minipVal = 1.0;   // MinIP 最小值累积器（初始 1，保证第一次 min 有效）
    float sumVal   = 0.0;   // AverageIP 密度总和
    int validCount = 0;     // AverageIP 有效体素计数（排除体外点）

    // 主步进循环：沿光线逐步采样
    for (int i = 0; i < uSteps; ++i)
    {
        // 越界检查：步进中光线可能短暂离开 [0,1]³（浮点精度问题）
        if (!inBounds(pos)) {
            pos += rayDir * stepSize;
            continue;
        }

        // 从 3D 体纹理采样密度值
        // GPU 自动进行三线性插值（如果纹理设置了 GL_LINEAR）
        float density = texture(uVolume, pos).r;

        // MIP：更新最大值（核心操作，只有一行）
        mipVal = max(mipVal, density);

        // MinIP：更新最小值
        minipVal = min(minipVal, density);

        // AverageIP：累加
        sumVal += density;
        ++validCount;

        // 向前步进
        pos += rayDir * stepSize;
    }

    // 根据模式选择输出
    float result = 0.0;
    if (uMode == 0) {
        // MIP：直接输出最大密度（高密度结构显示为亮）
        result = mipVal;
    } else if (uMode == 1) {
        // MinIP：取反（低密度→高亮度），使气道等低密度结构呈白色
        result = 1.0 - minipVal;
    } else {
        // AverageIP：均值（防除零）
        result = (validCount > 0) ? (sumVal / float(validCount)) : 0.0;
    }

    // 轻微伽马修正：提升暗部细节（0.8 < 1.0 使暗部变亮）
    // 注意：pow(0, 0.8) = 0, pow(1, 0.8) = 1，两端不变
    result = pow(result, 0.8);

    // 输出灰度图（r=g=b=result）
    fragColor = vec4(vec3(result), 1.0);
}
```

---

## 8. Mermaid 三种投影算法对比流程图

```mermaid
flowchart TD
    A["输入: rayDir, uCameraPos, uVolume, uMode, uSteps"] --> B["intersectAABB\n求 tEntry, tExit"]
    B --> C{tEntry < tExit?}
    C -- No --> D["discard\n此片段不在包围盒内"]
    C -- Yes --> E["stepSize = tExit-tEntry / uSteps\npos = 入射点 + 半步"]

    E --> F["初始化:\nmipVal=0.0\nminipVal=1.0\nsumVal=0, count=0"]
    F --> G["循环 i=0..uSteps-1"]
    G --> H{inBounds pos?}
    H -- No --> I["pos += stepSize\n跳过越界点"]
    I --> G
    H -- Yes --> J["density = texture uVolume pos .r"]

    J --> K["MIP: mipVal = max mipVal density"]
    J --> L["MinIP: minipVal = min minipVal density"]
    J --> M["AvgIP: sumVal += density; count++"]

    K & L & M --> N["pos += stepSize"]
    N --> O{i < uSteps?}
    O -- Yes --> G
    O -- No --> P{uMode?}

    P -- "0: MIP" --> Q["result = mipVal\n最大密度直接输出"]
    P -- "1: MinIP" --> R["result = 1.0 - minipVal\n反转使低密度→亮"]
    P -- "2: AvgIP" --> S["result = sumVal/count\n类 X 光效果"]

    Q & R & S --> T["result = pow result 0.8\n伽马修正"]
    T --> U["fragColor = vec4 result result result 1.0"]
```

---

## 9. 性能分析

### 9.1 MIP 比 DVR 快的原因

MIP 的计算模型极为简单，相比 DVR 有以下优势：

| 操作 | MIP | DVR |
|------|-----|-----|
| 每步纹理采样 | 1 次（密度） | 1 + 6 次（密度 + 梯度） |
| 每步数学运算 | 1 次 max | 4 步 Alpha 合成 + Blinn-Phong |
| 中间状态 | 3 个 float | 4 个 float（vec4 accumulated） |
| 条件分支 | 无 | early exit 判断 |

对于 256 步的光线：
- MIP：≈ 256 次纹理采样 + 256 次 max
- DVR（含光照）：≈ 256×7 次纹理采样 + 256 次 Over 合成 + 256 次 Blinn-Phong

GPU 纹理采样是性能瓶颈，MIP 的采样量约为 DVR（含光照）的 1/7。

### 9.2 Early Exit 不适用于 MIP

DVR 中可以在累积 Alpha 达到 0.99 时提前终止（光线已被完全遮挡）。但 **MIP 无法使用 early exit**：

**原因**：MIP 需要找到整条光线上的**全局最大值**。即使前半段光线已经采集到密度 0.9，后半段可能存在密度 0.95 的更高密度结构。提前终止会漏掉这个更大值，导致结果错误。

```glsl
// DVR 可以这样做（MIP 中绝对不能这样做！）
if (accumulated.a >= 0.99) break;  // early exit：可以

// MIP 中：不能提前退出，必须扫完全程
// mipVal = max(mipVal, density);  // 每步都必须执行
```

### 9.3 理论优化：下界剪枝（理论探讨）

理论上，如果有某种机制能预知光线某段中的密度上界小于当前 mipVal，则可以跳过该段：

```
若 max_density_in_segment < current_mipVal
→ 该段不会改变结果 → 可以跳过
```

这可以通过预计算体数据的**最大值金字塔（MaxOctree / MaxMip）**实现。但在本模块的实现中，步长均匀，没有这种跳跃机制。

### 9.4 实测性能参考

| 步数 | 分辨率 | 参考帧时间 | 质量 |
|------|--------|-----------|------|
| 64   | 1080p  | ~1ms  | 明显锯齿，预览用 |
| 128  | 1080p  | ~2ms  | 较好，交互旋转 |
| 256  | 1080p  | ~4ms  | 高质量，诊断 |
| 512  | 1080p  | ~8ms  | 最高质量 |

---

## 10. 常见问题排查

### 10.1 MIP 结果全白（全部像素亮度为 1.0）

**可能原因 A：体数据密度值全部为 1.0**

检查体数据生成代码，确认密度归一化到 [0, 1] 而非 [0, 255]：

```cpp
// 错误：上传了未归一化的 uint8 数据到 GL_R32F 纹理
// 实际密度值可能是 128.0/255 或直接用整数 128，超出 [0,1]
data[i] = (float)rawByte;   // 应该除以 255.0f

// 正确：
data[i] = (float)rawByte / 255.0f;
```

**可能原因 B：TF alpha 设置过高**

（针对 DVR）若传递函数的 alpha 通道对所有密度都接近 1.0，Over 合成在第一步就达到完全不透明。

**可能原因 C：uCameraPos 未正确传入体空间**

若相机位置是世界空间坐标而非体空间坐标，光线方向计算错误：

```cpp
// 确认相机位置传的是体空间坐标
// 若模型矩阵将 [0,1]³ 缩放到世界空间，需要将相机位置逆变换
glm::vec3 cameraPosBodySpace = glm::vec3(
    glm::inverse(modelMatrix) * glm::vec4(cameraPosWorld, 1.0)
);
shader.setVec3("uCameraPos", cameraPosBodySpace);
```

### 10.2 MinIP 显示不对（气道看起来是黑色而非白色）

**检查初始值**：MinIP 初始值必须是 1.0：

```glsl
// 错误：初始值为 0，min(0, any_density) = 0，结果永远是 0
float minipVal = 0.0;   // 错误！

// 正确：
float minipVal = 1.0;   // 任何密度值都小于 1.0，第一次 min 才有效
```

**检查取反显示**：MinIP 需要对结果取反后才显示（低密度→高亮度）：

```glsl
// 若不取反，空气密度（接近 0）显示为黑色，不符合医学习惯
result = 1.0 - minipVal;   // 必须取反
```

### 10.3 AverageIP 图像一片漆黑

**原因**：validCount 为 0（所有采样点都在体外）。

**检查 inBounds 函数和相机位置**。如果相机离体太近，光线在步进起始前就已经出界。

### 10.4 图像有明显阶梯状条纹（Staircase Artifact）

**原因**：步数过少，欠采样。将 `uSteps` 从 64 增加到 256 通常能消除。

**或者**：体纹理使用了 `GL_NEAREST` 滤波，改为 `GL_LINEAR` 启用三线性插值：

```cpp
glTextureParameteri(volTex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
glTextureParameteri(volTex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
```

---

## 11. 扩展阅读：Thick Slab MIP 实现参考

医学软件中常用的厚板 MIP（Thick Slab MIP）实现思路：

```glsl
// Uniform 参数
uniform float uSlabMin;   // 厚板起始（0.0~1.0，相对于光线长度）
uniform float uSlabMax;   // 厚板结束（0.0~1.0）

// 在主函数中修改步进范围
float totalLength = tExit - tEntry;
float slabEntry = tEntry + totalLength * uSlabMin;
float slabExit  = tEntry + totalLength * uSlabMax;
float slabLength = slabExit - slabEntry;

// 步长基于厚板长度而非全程
float stepSize = slabLength / float(uSteps);
vec3 pos = uCameraPos + rayDir * (slabEntry + stepSize * 0.5);

// 步进只在厚板范围内进行
for (int i = 0; i < uSteps; ++i) {
    // 检查是否超出厚板
    float t_curr = slabEntry + stepSize * float(i);
    if (t_curr > slabExit) break;

    if (!inBounds(pos)) { pos += rayDir * stepSize; continue; }
    float density = texture(uVolume, pos).r;
    mipVal = max(mipVal, density);
    pos += rayDir * stepSize;
}
```

在 ImGui 中添加双滑条：

```cpp
ImGui::SliderFloat("Slab Min", &slabMin, 0.0f, 1.0f);
ImGui::SliderFloat("Slab Max", &slabMax, slabMin, 1.0f);  // 确保 Max >= Min
shader.setFloat("uSlabMin", slabMin);
shader.setFloat("uSlabMax", slabMax);
```

---

## 12. 练习题

### 练习 1：局部 MIP（Thick Slab）

**背景**：临床实践中，全程 MIP 常因前后结构重叠而影响诊断。Thick Slab MIP 只对一定深度范围做 MIP，可以减少重叠干扰。

**任务**：在 ImGui 面板中添加两个滑条 `slabMin`（0.0~1.0）、`slabMax`（0.0~1.0），在 `mip.frag` 中修改步进范围，只对 `t ∈ [tEntry + slabMin*(tExit-tEntry), tEntry + slabMax*(tExit-tEntry)]` 范围内的采样点计算 MIP。

**验证**：调整 slabMin/slabMax，观察血管结构随深度范围变化的显示效果。

**参考思路**：修改起始位置为 `pos = uCameraPos + rayDir * slabStart`，添加循环终止条件 `if (t_curr > slabExit) break`，步长基于厚板长度而非全程长度。

---

### 练习 2：彩色 MIP（Color Lookup Table）

**背景**：标准 MIP 输出灰度图，但可以将密度值映射到颜色 LUT，实现伪彩色显示，提高不同密度结构的视觉区分度。

**任务**：
1. 在 CPU 端创建一个 1D `GL_RGBA8` 纹理（256 像素）作为颜色 LUT
2. 实现两个预设：
   - **热图（Hot）**：黑→红→黄→白（密度从低到高）
   - **骨窗（Bone）**：黑→灰→白（线性，但两端强调对比）
3. 在 `mip.frag` 中用最终 `mipVal` 查询颜色 LUT：`vec3 color = texture(uColorLUT, mipVal).rgb;`
4. ImGui 下拉菜单切换预设

**参考思路**：在 CPU 端用 `glTextureSubImage1D` 更新 LUT 内容，无需重建纹理对象。颜色 LUT 的设计参考 `matplotlib` 的 `hot` 和 `bone` colormap。

---

### 练习 3：正交投影 MIP

**背景**：透视投影会引入近大远小变形，不适合医学尺寸测量。正交投影 MIP 中所有光线平行，结构尺寸与深度无关。

**任务**：在 ImGui 中添加"正交/透视"切换开关。正交模式下，修改相机投影矩阵为 `glm::ortho`，并在 `mip.frag` 中正确计算正交光线（所有片段光线方向相同）。

**提示**：正交模式下光线方向是固定的（相机朝向），与 `vPos` 无关。可以通过传入一个 `uViewDir` uniform 在 shader 中直接使用：

```glsl
// 正交模式：所有光线方向相同
vec3 rayDir = normalize(uViewDir);  // 相机朝向，不随像素变化

// 透视模式：光线从焦点发散
// vec3 rayDir = normalize(vPos - uCameraPos);
```

**注意**：正交投影时光线起点的计算也需要修改——不再是 `uCameraPos`，而是每个片段对应的近裁剪面位置。

---

### 练习 4：MIP 与 DVR 混合模式

**背景**：某些临床场景需要同时展示高密度结构的清晰轮廓（MIP 的优势）和半透明的整体结构（DVR 的优势）。

**任务**：在 `mip.frag` 中同时实现 MIP（获取 `mipVal`）和 DVR Over 合成（获取 `dvrColor`），在步进结束后混合：
```glsl
vec4 mipColor = vec4(vec3(mipVal), 1.0);
vec4 finalColor = mix(dvrColor, mipColor, uBlend);  // uBlend: 0=纯DVR, 1=纯MIP
```
在 ImGui 中添加混合系数滑条。

**参考思路**：在同一个步进循环中同时维护 MIP 的 max 累积和 DVR 的 Over 合成累积，步进结束后再混合。注意 DVR 的 Early Exit 与 MIP 的"必须全程"存在矛盾，混合模式需要禁用 Early Exit。

---

### 练习 5：MIP 骨骼减除（Bone Subtraction）

**背景**：临床 CTA 后处理中，骨骼（密度 > 350 HU）常遮挡血管显示。骨骼减除通过设置密度阈值，跳过高密度骨骼采样点，使血管更清晰。

**任务**：添加 uniform `uBoneThreshold`（默认 0.7，对应约 350 HU），在步进循环中判断：若当前采样点密度 > `uBoneThreshold`，则跳过该点（不参与 MIP 计算）：

```glsl
float density = texture(uVolume, pos).r;
// 骨骼减除：跳过高密度点
if (density > uBoneThreshold) {
    pos += rayDir * stepSize;
    continue;
}
mipVal = max(mipVal, density);
```

在 ImGui 中添加阈值滑条，观察不同阈值下血管与骨骼的显示变化。

**进一步思考**：简单阈值切除会产生截断伪影（血管与骨骼密度有重叠区域）。实际临床软件使用更复杂的骨骼分割算法（如形态学腐蚀 + 连通域分析）。

---

## 参考资料

- **Drebin et al. (1988)**："Volume Rendering"，SIGGRAPH 1988 — 体绘制开创性论文
- **Fishman EK et al. (2006)**："Volumetric rendering techniques: applications for 3D aortic imaging"，Radiology
- **ITK-SNAP 文档**：医学体数据可视化工具，开源实现参考
- **VTK 文档**：vtkVolumeRayCastMIPFunction — 工业级 MIP 实现

---
