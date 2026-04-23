# Module 03 — 传递函数（Transfer Function）与直接体绘制（DVR）

## 学习目标

完成本模块后，你将能够：

1. **理解传递函数的核心作用**：能清晰解释为什么没有传递函数只能看到轮廓，传递函数如何将密度值映射为视觉上有意义的颜色和不透明度。
2. **推导 Beer-Lambert 定律并离散化**：从连续积分形式手推离散步进近似，理解光在体积介质中的衰减规律。
3. **掌握 Over 合成公式**：推导前向和后向 Over 合成的数学形式，理解预乘 alpha 的含义，正确实现 DVR 着色器中的颜色积累。
4. **推导不透明度修正公式**：理解参考步长与实际步长之间的关系，推导 α_c = 1-(1-α)^(Δt/Δt_ref) 的来源。
5. **实现 1D 传递函数查找表**：在 CPU 端生成 256 项查找表，上传为 GL_RGBA8 纹理，在着色器中通过一次纹理采样完成传递函数查询。
6. **设计有意义的传递函数预设**：理解骨骼/软组织/彩虹三种预设的密度范围和颜色选择原理，能与真实 CT HU 值范围对应。
7. **使用 ImGui 绘制颜色条预览**：掌握 ImDrawList 的使用方法，实现传递函数的实时可视化预览。
8. **分析 DVR 的医学应用场景**：了解骨骼显示、CT 血管造影、肺结节检测等典型 DVR 应用，理解传递函数设计在临床中的实际意义。

---

## 1. 传递函数（TF）定义与重要性

### 1.1 为什么需要传递函数

在 module02 中，我们实现了基础的 Ray Casting：每步采样密度值，直接积累为灰度亮度。结果是一张灰度图——密度高的地方亮，密度低的地方暗。

这种方式有严重的局限性：

```
问题 1：所有组织"混在一起"
  空气（密度 0.0）→ 黑色透明
  软组织（密度 0.3-0.5）→ 灰色半透明
  骨骼（密度 0.7-1.0）→ 亮灰色较不透明
  ❌ 无法突出显示某一种组织

问题 2：无法区分组织类型
  密度 0.5 的软组织和密度 0.5 的病变组织
  在灰度图中完全相同
  ❌ 缺乏诊断信息

问题 3："看到的是轮廓，而不是内部"
  所有半透明层叠加后，内部结构被外层模糊掩盖
  ❌ 难以观察特定解剖结构
```

**传递函数的解决方案**：

```
传递函数 TF: density ∈ [0,1]  →  (R, G, B, α) ∈ [0,1]⁴

策略：
  密度 0.0-0.3（空气）  →  完全透明 (r,g,b,0)   → 看穿
  密度 0.3-0.6（软组织）→  半透明红色 (1,0,0,0.3) → 微弱显示
  密度 0.6-1.0（骨骼）  →  白色不透明 (1,1,1,0.9) → 清晰显示

结果：用户看到的是清晰的骨架，软组织作为半透明背景
```

### 1.2 1D TF vs 2D TF 介绍

**1D 传递函数**（本模块实现）：
- 输入：单一标量值（密度 d）
- 输出：RGBA 四通道颜色
- 实现：256 个预计算条目的查找表（1D 纹理或 2D height=1 纹理）
- 优点：简单、快速（单次纹理采样），直觉上易于调节
- 缺点：仅基于密度值，无法区分同密度不同组织

```
1D TF 示意：
density: 0    0.1  0.2  0.3  0.4  0.5  0.6  0.7  0.8  0.9  1.0
alpha:   0    0    0    0.1  0.2  0.3  0.4  0.6  0.7  0.8  0.9
color:   透   透   透   浅红  红   红   浅白  白   白   白   白
```

**2D 传递函数**（module09 详细介绍）：
- 输入：(密度, 梯度幅度) 二元组
- 密度区分组织类型，梯度幅度区分内部与边界
- 优点：更精确的组织分类，可以分离组织表面和内部
- 缺点：需要预计算梯度体，UI 设计复杂

```
2D TF 直方图：
梯度幅度
  高 │     ○ 骨骼边界（高密度+高梯度）
     │
  低 │        ● 骨骼内部（高密度+低梯度）
     └─────────────────→ 密度
    低                 高

2D TF 允许对"骨骼边界"和"骨骼内部"分别指定颜色和透明度
```

---

## 2. Beer-Lambert 定律与 Over 合成

### 2.1 Beer-Lambert 定律：连续形式推导

当光穿越吸收介质时，强度随路径长度指数衰减。设 μ(s) 为位置 s 处的吸收系数（单位：1/长度）：

```
微分形式：
  dI/ds = -μ(s) × I(s)     （微小路径 ds 内的强度衰减）

解微分方程（积分因子法）：
  I(s) = I₀ × exp(-∫₀ˢ μ(t) dt)

定义光学深度（optical depth）：
  τ(s) = ∫₀ˢ μ(t) dt      （累积吸收量）

则：
  I(s) = I₀ × exp(-τ(s))  （Beer-Lambert 定律连续形式）
  透射率 T(s) = I(s)/I₀ = exp(-τ(s))
```

**物理意义**：
- τ=0：介质完全透明，光强不变
- τ=1：光强衰减为 e⁻¹ ≈ 36.8%
- τ=∞：介质完全不透明，光强为零

### 2.2 离散近似（有限步长积分）

将连续积分离散化，用有限步长 Δs 近似：

```
τ(N) = Σᵢ₌₀ᴺ μᵢ × Δs      （黎曼和近似积分）

透射率：
  T_N = exp(-Σᵢ₌₀ᴺ μᵢ × Δs) = Πᵢ₌₀ᴺ exp(-μᵢ × Δs)

引入单步不透明度 αᵢ：
  αᵢ = 1 - exp(-μᵢ × Δs)   （单步从全透明到全不透明）
  exp(-μᵢ × Δs) = 1 - αᵢ   （单步透射率）

则整段透射率：
  T_N = Πᵢ₌₀ᴺ (1 - αᵢ)
```

这就是 Over 合成中"剩余透射率"的来源。

### 2.3 Over 合成公式（前向 vs 后向）

**前向合成（Front-to-Back，从前到后）**：从离相机最近的体素开始积累，适合 Early Exit 优化。

```
初始状态：C_acc = (0,0,0), α_acc = 0

每步更新（第 i 个体素，颜色 Cᵢ，不透明度 αᵢ）：
  C_acc = C_acc + Cᵢ × αᵢ × (1 - α_acc)
  α_acc = α_acc + αᵢ × (1 - α_acc)
```

**直觉解释**：
- `Cᵢ × αᵢ`：当前体素贡献的预乘颜色（自身颜色 × 自身不透明度）
- `(1 - α_acc)`：前面所有体素尚未遮挡的"剩余通透率"（越靠后贡献越小）
- `α_acc + αᵢ × (1 - α_acc)`：更新总不透明度（自身不透明度 × 剩余通透率叠加上去）

**后向合成（Back-to-Front，从后到前）**：从离相机最远的体素开始积累，无法使用 Early Exit。

```
初始状态：C_acc = (0,0,0)

每步更新（第 i 个体素，从后往前）：
  C_acc = Cᵢ × αᵢ + C_acc × (1 - αᵢ)
```

**两种合成的等价性**：对于同一组体素（顺序相反），两种合成的最终结果完全相同。但前向合成支持 Early Exit（α_acc 单调增加，达到阈值即停止），因此在性能上有优势。

### 2.4 不透明度修正（Opacity Correction）推导

传递函数中存储的 α 值是在**参考步长 Δs_ref** 下的不透明度。若实际步长 Δs ≠ Δs_ref，需要修正：

**推导**：

设参考步长 Δs_ref 对应的吸收系数为 μ：
```
α_ref = 1 - exp(-μ × Δs_ref)
=> exp(-μ × Δs_ref) = 1 - α_ref
=> -μ × Δs_ref = ln(1 - α_ref)
=> μ = -ln(1 - α_ref) / Δs_ref
```

实际步长 Δs 对应的修正不透明度：
```
α_actual = 1 - exp(-μ × Δs)
         = 1 - exp(ln(1 - α_ref) × Δs / Δs_ref)
         = 1 - (1 - α_ref)^(Δs / Δs_ref)
```

**结论**：
```
α_corrected = 1 - (1 - α_table)^(Δs / Δs_ref)
```

当 `Δs = Δs_ref` 时，`α_corrected = 1 - (1-α)^1 = α`（退化为原值，正确）。
当 `Δs < Δs_ref` 时，步长更小，每步贡献的不透明度更少（`α_corrected < α_table`）。
当 `Δs > Δs_ref` 时，步长更大，每步贡献的不透明度更多（`α_corrected > α_table`）。

**GLSL 实现**：
```glsl
// Δs_ref = 1/200（参考步长，对应 TF 设计时的步长）
// STEP_SIZE = Δs（实际步长）
float stepAlpha = 1.0 - pow(1.0 - tf.a, STEP_SIZE * 200.0);
// 等价于：1 - (1 - α_table)^(STEP_SIZE / (1/200))
```

### 2.5 预乘 Alpha（Pre-Multiplied Alpha）原理

**标准 Alpha（Non-Premultiplied）**：颜色通道和 Alpha 通道独立存储。

```
颜色存储：(R, G, B, α)
Over 合成：C_out = C_src × α_src + C_dst × (1 - α_src)
```

**预乘 Alpha（Pre-Multiplied Alpha）**：颜色通道已经乘以 Alpha。

```
颜色存储：(R×α, G×α, B×α, α) = (R', G', B', α)
Over 合成（更简单）：C_out = C_src' + C_dst × (1 - α_src)
```

**预乘 Alpha 的优点**：
1. Over 合成公式更简单（少一次乘法）
2. 线性插值时不产生"黑色晕圈"伪影（半透明边缘更自然）
3. 数值稳定性更好（避免 α=0 时颜色值的歧义）

在 DVR 的前向合成中，我们事实上使用了预乘 Alpha 的思想：
```glsl
// accColor += tf.rgb * stepAlpha * (1.0 - accAlpha)
//             ↑ 这里 tf.rgb * stepAlpha 就是预乘后的颜色
```

---

## 3. 1D 传递函数实现

### 3.1 查找表（LUT）：256 条目

1D 传递函数实现为一个包含 256 个 RGBA 条目的查找表：

```cpp
struct TFEntry {
    float r, g, b, a;
};

class TransferFunction
{
public:
    std::array<TFEntry, 256> table;   // 256 个密度级别
    GLuint texID = 0;

    // 根据密度值 [0,1] 查询传递函数（CPU 端，用于预览）
    TFEntry sample(float density) const
    {
        // 密度映射到 0-255 索引
        int idx = static_cast<int>(glm::clamp(density, 0.0f, 1.0f) * 255.0f);
        return table[idx];
    }
};
```

查找表的索引 i 对应密度范围 `[i/255, (i+1)/255)`：
```
索引 0   → 密度 0.000 - 0.004
索引 127 → 密度 0.498 - 0.502（约等于 0.5）
索引 255 → 密度 0.996 - 1.000
```

### 3.2 GL_RGBA8 vs GL_RGBA32F 精度对比

| 格式 | 精度 | 每条目字节 | 256 条目总大小 | 适用场景 |
|------|------|-----------|--------------|---------|
| `GL_RGBA8` | 8 位/通道，256 级 | 4 bytes | 1 KB | 传递函数（推荐）|
| `GL_RGBA16F` | 16 位/通道，半精度浮点 | 8 bytes | 2 KB | 高精度颜色 |
| `GL_RGBA32F` | 32 位/通道，全精度浮点 | 16 bytes | 4 KB | 科学可视化精确计算 |

**为什么 GL_RGBA8 足够**：传递函数输出是视觉颜色，人眼对 8 位颜色（256 级/通道）已经足够，显示器通常也是 8 位/通道。但如果传递函数的 Alpha 通道需要非常精确的渐变（如极缓慢的透明度变化），可以考虑 GL_RGBA16F。

### 3.3 CPU 端预设生成

**骨骼预设（preset 0）**：
```cpp
void setBonePreset(TransferFunction& tf)
{
    for (int i = 0; i < 256; ++i)
    {
        float d = i / 255.0f;   // 归一化密度 [0,1]
        TFEntry& e = tf.table[i];

        if (d < 0.3f)
        {
            // 空气和极低密度：完全透明（看穿）
            e = {0.0f, 0.0f, 0.0f, 0.0f};
        }
        else if (d < 0.6f)
        {
            // 软组织区域：淡红色，低透明度（提供解剖上下文）
            float t = (d - 0.3f) / 0.3f;     // 0.3-0.6 → 0-1
            float alpha = t * 0.2f;            // 最大 alpha = 0.2（半透明）
            e = {0.8f, 0.3f, 0.2f, alpha};    // 肉红色
        }
        else
        {
            // 骨骼区域：白色，高不透明度（清晰显示骨架）
            float t = (d - 0.6f) / 0.4f;      // 0.6-1.0 → 0-1
            float alpha = 0.5f + t * 0.4f;     // 0.5-0.9
            e = {0.95f, 0.9f, 0.8f, alpha};   // 骨白色（略带黄调）
        }
    }
}
```

**软组织预设（preset 1）**：
```cpp
void setSoftTissuePreset(TransferFunction& tf)
{
    for (int i = 0; i < 256; ++i)
    {
        float d = i / 255.0f;
        TFEntry& e = tf.table[i];

        if (d < 0.2f)
        {
            // 空气：透明
            e = {0.0f, 0.0f, 0.0f, 0.0f};
        }
        else if (d < 0.7f)
        {
            // 软组织主区域：红色渐变，中等透明度
            float t = (d - 0.2f) / 0.5f;
            float r = glm::mix(0.5f, 1.0f, t);  // 深红→亮红
            float g = glm::mix(0.1f, 0.3f, t);
            float b = 0.1f;
            float a = glm::mix(0.3f, 0.7f, t);  // 透明→半透明
            e = {r, g, b, a};
        }
        else
        {
            // 骨骼/高密度：黄白色，较高不透明度
            float t = (d - 0.7f) / 0.3f;
            e = {1.0f,
                 glm::mix(0.8f, 1.0f, t),
                 glm::mix(0.5f, 0.8f, t),
                 glm::mix(0.6f, 0.85f, t)};
        }
    }
}
```

**彩虹预设（preset 2，调试用）**：
```cpp
void setRainbowPreset(TransferFunction& tf)
{
    for (int i = 0; i < 256; ++i)
    {
        float d = i / 255.0f;
        TFEntry& e = tf.table[i];

        // 全密度范围的彩虹映射：蓝→绿→黄→红
        // HSV 色轮：H 从 240°（蓝）到 0°（红），步长 = 240/255 per step
        float hue = (1.0f - d) * 240.0f;  // 密度 0→蓝，密度 1→红

        // HSV to RGB 转换
        float h6 = hue / 60.0f;
        int   hi = (int)h6 % 6;
        float f  = h6 - (int)h6;
        float p = 0.0f, q = 1.0f - f, t = f;

        float r, g, b;
        switch (hi) {
            case 0: r=1, g=t, b=p; break;
            case 1: r=q, g=1, b=p; break;
            case 2: r=p, g=1, b=t; break;
            case 3: r=p, g=q, b=1; break;
            case 4: r=t, g=p, b=1; break;
            default:r=1, g=p, b=q; break;
        }

        // 低密度附近保留一点透明（避免空气区域遮挡视线）
        float a = glm::smoothstep(0.05f, 0.2f, d) * 0.8f;

        e = {r, g, b, a};
    }
}
```

### 3.4 纹理过滤（GL_LINEAR vs GL_NEAREST）对 TF 的影响

| 过滤模式 | 效果 | 适用场景 |
|---------|------|---------|
| `GL_NEAREST` | 取最近条目，阶梯状跳变 | 需要硬截断的传递函数 |
| `GL_LINEAR` | 相邻条目间线性插值，平滑过渡 | 大多数体渲染场景（推荐）|

```cpp
// 推荐：启用线性插值，传递函数颜色平滑过渡
glTextureParameteri(tfTexID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
glTextureParameteri(tfTexID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

// 必须夹取：密度超出 [0,1] 时取边界值（不重复）
glTextureParameteri(tfTexID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
```

**GL_LINEAR 的数学含义**：当密度值 d 对应表中索引 i.f（i 为整数部分，f 为小数部分）时：

```
sample = (1-f) × table[i] + f × table[i+1]
```

这使得两个控制点之间的密度范围颜色平滑过渡，避免了 GL_NEAREST 在控制点处的明显跳变。

---

## 4. 骨骼/软组织/彩虹三种预设设计分析

### 4.1 对应真实 CT HU 值范围

本模块使用程序化球体数据（密度 [0,1] 归一化），但传递函数的设计原则来自真实 CT 数据。以下是归一化密度与 HU 值的近似对应关系（假设归一化公式：`d = (HU + 1000) / 4000`）：

| 归一化密度 d | 对应 HU 范围 | 组织类型 |
|------------|-----------|---------|
| 0.00 - 0.05 | -1000 ~ -800 | 空气 |
| 0.05 - 0.20 | -800 ~ -200 | 肺组织 |
| 0.20 - 0.30 | -200 ~ 200  | 脂肪、水、低密度软组织 |
| 0.30 - 0.55 | 200 ~ 1200  | 肌肉、器官等软组织 |
| 0.55 - 0.70 | 1200 ~ 1800 | 松质骨 |
| 0.70 - 1.00 | 1800 ~ 3000 | 密质骨、金属 |

### 4.2 骨骼预设的设计原理

**目标**：清晰显示骨骼，软组织提供轻微背景。

```
密度 0.0-0.3  → 完全透明
  医学依据：空气/肺组织/脂肪无需显示，看穿让骨骼清晰可见

密度 0.3-0.6  → 淡红色半透明 (alpha=0.05-0.2)
  医学依据：软组织区域，低透明度提供解剖背景（可以看到骨骼相对于
  软组织的位置），但不遮挡骨骼

密度 0.6-1.0  → 白色不透明 (alpha=0.5-0.9)
  医学依据：骨骼区域，高不透明度使骨架清晰可见
  颜色选择：骨白色（略带黄调，模拟真实骨骼外观）
```

**应用场景**：骨科外科规划、脊柱分析、骨折诊断、3D 打印骨模型制作前预览。

### 4.3 软组织预设的设计原理

**目标**：显示软组织内部结构（器官、肌肉、血管），骨骼作为边界参考。

```
密度 0.0-0.2  → 完全透明
  软组织中仍有大量空气（如肺腔），这些区域透明

密度 0.2-0.7  → 红色渐变半透明
  经典的软组织红色（模拟 CT 中器官的外观）
  半透明允许观察组织内部的深度信息
  渐变使不同密度的软组织（肌肉/脂肪/器官）有所区分

密度 0.7-1.0  → 黄白色
  骨骼边界，作为解剖参考，不影响软组织显示
```

**应用场景**：腹部器官可视化（肝脏、肾脏）、肿瘤定位、手术规划。

### 4.4 彩虹预设的设计原理

**目标**：调试和数据探索，快速了解体数据的密度分布。

```
密度 0.0 → 蓝色（冷色调，低密度）
密度 0.5 → 绿色/黄色（中间密度）
密度 1.0 → 红色（暖色调，高密度）

不透明度：低密度处接近透明，高密度处较不透明
```

**优缺点**：
- 优点：密度分布一目了然，不同结构有明显颜色区分
- 缺点：不符合解剖颜色习惯，不适合临床使用，彩虹色图存在感知不均匀问题（绿色区间感知变化率更高）

**改进方向**：使用感知均匀的颜色映射（如 Viridis、Inferno 等），见 Module 09。

---

## 5. DVR 着色器完整讲解

### 5.1 完整片段着色器（dvr.frag）

```glsl
#version 450 core

// ==================== 常量定义 ====================
const float STEP_SIZE     = 1.0 / 128.0;  // 步进步长（约 0.0078）
const int   MAX_STEPS     = 512;           // 最大步数（防止死循环）
const float REF_STEP_INV  = 200.0;         // 参考步长的倒数（1/Δs_ref）
// Δs_ref = 1/200 = 0.005，与 TF 设计时假设的步长一致

// ==================== 输入/输出 ====================
in  vec3 vPos;             // 从顶点着色器插值的包围盒出射点（纹理空间）
out vec4 fragColor;        // 输出到帧缓冲

// ==================== Uniform ====================
uniform sampler3D uVolume;   // 3D 体纹理，绑定到单元 0
uniform sampler2D uTF;       // 传递函数纹理（256×1），绑定到单元 1
uniform vec3      uCameraPos; // 相机在纹理空间中的位置

// ==================== AABB 求交函数 ====================
vec2 intersectAABB(vec3 origin, vec3 dir)
{
    vec3 tNear = (vec3(0.0) - origin) / dir;
    vec3 tFar  = (vec3(1.0) - origin) / dir;
    vec3 tMin  = min(tNear, tFar);
    vec3 tMax  = max(tNear, tFar);
    float tEntry = max(tMin.x, max(tMin.y, tMin.z));
    float tExit  = min(tMax.x, min(tMax.y, tMax.z));
    return vec2(tEntry, tExit);
}

// ==================== 主函数 ====================
void main()
{
    // ---- 步骤 1：计算光线方向 ----
    // vPos 是包围盒出射面的插值坐标（纹理空间）
    // uCameraPos 是相机在纹理空间中的位置
    vec3 rayDir = normalize(vPos - uCameraPos);

    // ---- 步骤 2：AABB 求交 ----
    vec2 tHit  = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(tHit.x, 0.0);  // 夹取：相机在体内时从 t=0 开始
    float tExit  = tHit.y;

    // 未相交（光线错过体）：丢弃片段
    if (tEntry >= tExit) discard;

    // ---- 步骤 3：初始化步进 ----
    // 半步偏移：避免在包围盒表面恰好采样（浮点误差）
    vec3  pos      = uCameraPos + rayDir * (tEntry + STEP_SIZE * 0.5);
    vec4  accColor = vec4(0.0);   // 积累颜色（RGB），含预乘 alpha
    float accAlpha = 0.0;         // 积累不透明度

    // ---- 步骤 4：步进循环 ----
    for (int i = 0; i < MAX_STEPS; ++i)
    {
        // 越界检查：pos 超出 [0,1]³ 体空间即停止
        // any(lessThan(...)) 比 手写 if 更高效（向量指令）
        if (any(lessThan(pos, vec3(0.0))) ||
            any(greaterThan(pos, vec3(1.0))))
            break;

        // ---- 体纹理采样 ----
        // 三线性插值：GPU TMU 自动完成 8 邻域插值
        float density = texture(uVolume, pos).r;

        // 跳过空白区域（阈值 0.001 避免浮点误差触发计算）
        // 这是简单的 empty space skipping，性能优化
        if (density > 0.001)
        {
            // ---- 传递函数查询 ----
            // TF 纹理为 256×1，用 (density, 0.5) 采样
            // Y=0.5：纹理高度为 1，中心位置确保采样到唯一一行
            // GL_LINEAR 过滤：密度值在条目间线性插值
            vec4 tf = texture(uTF, vec2(density, 0.5));

            // ---- 不透明度修正（Opacity Correction）----
            // 将 TF 中的参考 alpha 修正为实际步长下的 alpha
            // 公式：α_c = 1 - (1-α)^(Δs / Δs_ref)
            // 这里 Δs = STEP_SIZE，Δs_ref = 1/REF_STEP_INV = 1/200
            float stepAlpha = 1.0 - pow(1.0 - tf.a,
                                         STEP_SIZE * REF_STEP_INV);

            // ---- Over 合成（前向，Front-to-Back）----
            // accColor += 当前体素预乘颜色 × 剩余通透率
            // 剩余通透率 = 1 - accAlpha（前面所有体素尚未遮挡的部分）
            accColor += vec4(tf.rgb * stepAlpha * (1.0 - accAlpha), 0.0);

            // 更新积累不透明度
            accAlpha += stepAlpha * (1.0 - accAlpha);

            // ---- Early Exit ----
            // 积累不透明度超过 0.99：后续体素贡献 < 1%，停止步进
            if (accAlpha >= 0.99) break;
        }

        // 推进步进位置（等步长）
        pos += rayDir * STEP_SIZE;
    }

    // ---- 步骤 5：输出 ----
    // 输出带 alpha 的颜色，配合 glBlendFunc 与背景混合
    // 使用 glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA)（预乘 alpha 混合）
    fragColor = vec4(accColor.rgb, accAlpha);
}
```

### 5.2 各步骤关键代码详解

**AABB 求交**（已在 module02 详细说明）：
```glsl
vec2 tHit = intersectAABB(uCameraPos, rayDir);
float tEntry = max(tHit.x, 0.0);  // max(0) 处理相机在体内的情况
float tExit  = tHit.y;
if (tEntry >= tExit) discard;
```

**TF 查找**：
```glsl
// texture(uTF, vec2(density, 0.5))
// 第一维：density 作为查询坐标（GPU 自动插值到最近的两个条目）
// 第二维：0.5（中心，确保采样到 256×1 纹理的唯一行）
vec4 tf = texture(uTF, vec2(density, 0.5));
// tf.rgb：颜色（R,G,B）
// tf.a：参考步长下的不透明度
```

**Alpha 修正**：
```glsl
// pow(1 - tf.a, STEP_SIZE * 200.0)
// = (1 - tf.a)^(STEP_SIZE / Δs_ref)
// = (1 - tf.a)^(Δt / Δt_ref)
float stepAlpha = 1.0 - pow(1.0 - tf.a, STEP_SIZE * REF_STEP_INV);
```

**Over 合成**：
```glsl
// 前向合成：从近到远积累
accColor += vec4(tf.rgb * stepAlpha * (1.0 - accAlpha), 0.0);
accAlpha += stepAlpha * (1.0 - accAlpha);
```

**Early Exit**：
```glsl
if (accAlpha >= 0.99) break;
// 物理含义：前面的体素已经遮挡了 99% 的光，
// 后面体素的贡献最多 1%，可以安全跳过
```

---

## 6. DVR 完整流程图

```mermaid
flowchart TD
    A["Fragment Shader 入口<br/>片段对应包围盒出射面一点 vPos"] --> B["计算光线方向<br/>rayDir = normalize(vPos - uCameraPos)"]
    B --> C["AABB 求交<br/>(tEntry, tExit) = intersectAABB(...)"]
    C --> D{"tEntry < tExit?"}
    D -->|否| E["discard"]
    D -->|是| F["初始化步进<br/>pos = origin + dir × (tEntry + STEP×0.5)<br/>accColor = 0, accAlpha = 0"]
    F --> G{"在体内?<br/>pos ∈ [0,1]³"}
    G -->|否，已出界| O["输出<br/>fragColor = vec4(accColor.rgb, accAlpha)"]
    G -->|是| H["采样体纹理<br/>density = texture(uVolume, pos).r"]
    H --> I{"density > 0.001?<br/>（跳过空白）"}
    I -->|否| N["推进位置<br/>pos += dir × STEP"]
    I -->|是| J["查传递函数<br/>tf = texture(uTF, vec2(density, 0.5))"]
    J --> K["不透明度修正<br/>stepAlpha = 1-(1-tf.a)^(STEP×200)"]
    K --> L["Over 合成<br/>accColor += tf.rgb × stepAlpha × (1-accAlpha)<br/>accAlpha += stepAlpha × (1-accAlpha)"]
    L --> M{"Early Exit?<br/>accAlpha ≥ 0.99?"}
    M -->|是| O
    M -->|否| N
    N --> G
```

---

## 7. ImGui TF 预设选择器 + 颜色条预览

### 7.1 ImDrawList 颜色条绘制原理

ImDrawList 是 ImGui 的底层 2D 绘制接口，可以在 ImGui 窗口内绘制自定义图形（矩形、线条、圆形等），不受 ImGui 控件布局的限制。

颜色条的绘制原理：将 256 个传递函数条目横向展开，每个条目绘制为一个 1×20 像素的矩形：

```cpp
void drawTransferFunctionBar(const TransferFunction& tf, float width = 250.0f, float height = 24.0f)
{
    // 获取当前 ImGui 窗口的底层绘制列表
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    // 获取当前光标的屏幕坐标（即颜色条的起始位置）
    ImVec2 p = ImGui::GetCursorScreenPos();

    // 逐条目绘制颜色条
    for (int i = 0; i < 256; ++i)
    {
        // 映射 i → 传递函数索引（颜色条宽度可能不是 256 像素）
        int idx = (int)(i / width * 255.0f);
        idx = std::min(idx, 255);

        const glm::vec4& c = tf.table[idx];

        // 将 float [0,1] 颜色转换为 ImU32 颜色（ABGR 格式）
        // 注意：ImGui 颜色条只显示 RGB，不显示 Alpha（避免视觉混乱）
        ImU32 col = IM_COL32(
            (int)(c.r * 255),   // R
            (int)(c.g * 255),   // G
            (int)(c.b * 255),   // B
            255                  // A（完全不透明，只显示颜色）
        );

        // 计算矩形的起始和结束屏幕坐标
        float x0 = p.x + i * (width / 256.0f);
        float x1 = p.x + (i + 1) * (width / 256.0f);

        // 绘制填充矩形（颜色条一格）
        drawList->AddRectFilled(
            ImVec2(x0, p.y),           // 左上角
            ImVec2(x1, p.y + height),  // 右下角
            col                         // 填充颜色
        );
    }

    // 在颜色条上绘制边框
    drawList->AddRect(
        p,
        ImVec2(p.x + width, p.y + height),
        IM_COL32(200, 200, 200, 255)  // 浅灰色边框
    );

    // 关键：用 Dummy 占位，让 ImGui 布局知道这里有一个宽×高的区域
    // 不调用 Dummy 的话，下一个控件会覆盖颜色条
    ImGui::Dummy(ImVec2(width, height));
}
```

### 7.2 RadioButton 实现预设切换

```cpp
void drawPresetSelector(int& currentPreset, TransferFunction& tf)
{
    bool changed = false;

    // RadioButton：同组的按钮互斥选择
    // 第一参数：标签（显示文字）
    // 第二参数：当前值和比较值，相等时显示为选中状态
    if (ImGui::RadioButton("骨骼##preset0", currentPreset == 0)) {
        currentPreset = 0;
        changed = true;
    }
    ImGui::SameLine();  // 同一行显示

    if (ImGui::RadioButton("软组织##preset1", currentPreset == 1)) {
        currentPreset = 1;
        changed = true;
    }
    ImGui::SameLine();

    if (ImGui::RadioButton("彩虹##preset2", currentPreset == 2)) {
        currentPreset = 2;
        changed = true;
    }

    // 切换预设后重新生成并上传传递函数
    if (changed) {
        switch (currentPreset) {
            case 0: tf.setBonePreset(); break;
            case 1: tf.setSoftTissuePreset(); break;
            case 2: tf.setRainbowPreset(); break;
        }
        tf.upload();   // 重新上传到 GPU（必须！否则 GPU 侧不更新）
    }
}
```

### 7.3 完整的 ImGui UI 面板

```cpp
void drawUI(TransferFunction& tf, float& stepSize, int& currentPreset)
{
    ImGui::Begin("DVR Controls");

    // 传递函数预设选择
    ImGui::SeparatorText("传递函数预设");
    drawPresetSelector(currentPreset, tf);

    // 传递函数颜色条预览
    ImGui::Text("颜色条：");
    drawTransferFunctionBar(tf);

    // 渲染参数
    ImGui::SeparatorText("渲染参数");

    // 步长调节（用对数尺度更直观）
    int stepEnum = 0;  // 0=粗, 1=中, 2=细
    const char* stepLabels[] = {"粗 (1/64)", "中 (1/128)", "细 (1/256)"};
    const float stepValues[] = {1.0f/64, 1.0f/128, 1.0f/256};
    if (ImGui::Combo("步长", &stepEnum, stepLabels, 3)) {
        stepSize = stepValues[stepEnum];
    }

    // 实时帧率显示
    ImGui::Separator();
    ImGui::Text("FPS: %.1f (%.2f ms/frame)",
        ImGui::GetIO().Framerate,
        1000.0f / ImGui::GetIO().Framerate);

    ImGui::End();
}
```

---

## 8. 常见问题排查

### 8.1 全部透明（TF 不透明度太低）

**症状**：渲染结果完全透明，看不到任何体积内容。

**诊断步骤**：
```cpp
// 检查传递函数的 alpha 值是否全为零
float maxAlpha = 0.0f;
for (const auto& e : tf.table)
    maxAlpha = std::max(maxAlpha, e.a);
printf("Max alpha in TF: %.3f\n", maxAlpha);
// 如果 maxAlpha ≈ 0，传递函数设计有误

// 检查 GPU 侧的 TF 纹理是否上传成功
// 读取 TF 纹理中间位置的像素
uint8_t pixel[4];
glGetTextureSubImage(tf.texID, 0,
    128, 0, 0,  // 读取 x=128（中间）的 1×1 像素
    1, 1, 1,
    GL_RGBA, GL_UNSIGNED_BYTE,
    sizeof(pixel), pixel);
printf("TF[128] RGBA: %d %d %d %d\n", pixel[0], pixel[1], pixel[2], pixel[3]);
```

**常见原因**：
1. TF 预设函数中 alpha 值设置为 0（忘记设置）
2. `tf.upload()` 未被调用（CPU 端修改了表但没有更新 GPU 纹理）
3. 着色器中 `uTF` 绑定到了错误的纹理单元

### 8.2 颜色偏差（Pre-Multiplied Alpha 问题）

**症状**：渲染颜色比预期更暗，或有黑色晕圈。

**原因**：混合模式设置不当。

```cpp
// 问题：使用了标准 alpha 混合（适用于非预乘颜色）
glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

// 但着色器输出的是预乘 alpha 颜色（accColor 已经包含 alpha 权重）
// 此时 GL_SRC_ALPHA 会再乘一次 alpha，导致颜色过暗

// 解决方案 1：使用预乘 alpha 的混合模式
glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

// 解决方案 2：在着色器中输出非预乘颜色
fragColor = vec4(accColor.rgb / max(accAlpha, 0.001), accAlpha);
// 然后使用标准 alpha 混合
glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
```

### 8.3 性能（步长调节）

**症状**：帧率低于 30 FPS（或目标帧率）。

**性能分析**：
```
性能 ∝ 1 / (像素数 × 步数 × 采样开销)

1920×1080 分辨率 × 256 步 × 每步 1 次 3D 纹理采样
≈ 5.6 亿次纹理采样/帧

RTX 3060 Ti 纹理吞吐量：约 200 GTex/s = 2000 亿次/秒
理论帧时间 ≈ 5.6亿 / 2000亿 ≈ 2.8ms → 应该 > 100 FPS

实际更慢的原因：
1. 步数分布不均（Warp Divergence）
2. 3D 纹理缓存不命中
3. Early Exit 后仍有等待
```

**优化策略**：
```cpp
// 策略 1：减少步数（降低质量但提升性能）
const float STEP_SIZE = 1.0f / 64.0f;  // 步数减半

// 策略 2：降低分辨率（常见的实时 DVR 技巧）
// 以 0.5× 分辨率渲染，再上采样到全分辨率
int renderWidth  = windowWidth  / 2;
int renderHeight = windowHeight / 2;
// 渲染到低分辨率 FBO，再 blit 到屏幕

// 策略 3：在 ImGui 中暴露步长控制
// 用户可以在交互时降低质量，最终结果时提高质量
```

---

## 9. TF 医学应用案例

### 9.1 骨骼 CT 可视化

**应用**：骨科手术规划、骨折诊断、骨质疏松评估

**传递函数设计要点**：
- 骨皮质（密质骨）：高不透明度白色/黄色，清晰显示骨骼轮廓
- 松质骨：中等透明度，可见骨小梁结构
- 空气：完全透明，看穿软组织
- 软组织：极低透明度，提供解剖背景

**临床参数**：窗宽 WW=1000 HU，窗位 WL=400 HU（骨窗设置）

### 9.2 CT 血管造影（CTA）

**应用**：血管狭窄/闭塞诊断、动脉瘤检测、支架规划

**特殊性**：注射造影剂后，血管内血液密度显著升高（HU 200-400），与软组织（HU 20-80）形成明显对比。

**传递函数设计**：
```
密度对应关系（注射造影剂后）：
  骨骼（HU > 300）：高不透明度白色（但需要能看穿，因为要看血管）
  血管（HU 200-300）：半透明红色，高亮显示
  软组织（HU 20-80）：极低透明度，几乎透明
  空气（HU < -100）：完全透明

关键技巧：骨骼透明度设为中等（不完全不透明），否则骨骼会遮住血管
```

### 9.3 肺结节检测

**应用**：早期肺癌筛查，结节大小/形态评估

**传递函数设计**：
```
肺组织（HU -700~-200）：极低透明度，仅作背景
正常肺血管（HU -200~100）：中等透明度红色
结节（HU 100~300）：高不透明度橙/红色，高亮显示
支气管壁（HU 300~700）：中等透明度黄色
肋骨（HU > 700）：低透明度白色（避免遮挡肺部）

关键：结节与血管的密度范围有重叠，1D TF 可能混淆两者
→ 这是 2D TF（密度+梯度）的典型应用场景（module09）
```

---

## 10. 扩展：2D TF 简介（为 Module09 铺垫）

### 10.1 1D TF 的根本局限

1D TF 只能根据**密度**区分组织，但在医学图像中：
- 骨骼内部与骨骼表面的密度相同，但视觉需求不同（表面需要轮廓，内部需要半透明）
- 软组织与肿瘤可能有重叠的密度范围

### 10.2 2D TF 的基本原理

2D TF 使用**密度 + 梯度幅度**两个维度来区分体素：

```
梯度幅度的含义：
  高梯度 = 密度变化快 = 组织边界
  低梯度 = 密度均匀   = 组织内部（均匀填充）

组合区分：
  高密度 + 低梯度 = 骨骼内部
  高密度 + 高梯度 = 骨骼表面
  中密度 + 高梯度 = 软组织边界
  中密度 + 低梯度 = 软组织内部

2D TF 允许对这四种情况分别指定颜色和透明度！
```

### 10.3 实现梯度计算的预告

在 module09 中，我们将：
1. 预计算 3D 梯度体（每个体素的梯度向量）
2. 构建 2D 直方图（密度 vs 梯度幅度的分布）
3. 在 2D 直方图上设计传递函数（交互式 UI）
4. 在着色器中同时查询密度和梯度，使用 2D TF 纹理（256×256）

```glsl
// module09 预告：2D TF 查询
vec3  gradient = /* 中心差分计算梯度 */;
float gradMag  = length(gradient);
vec4  tf2d = texture(uTF2D, vec2(density, gradMag));
```

---

## 11. 练习题

### 练习 1：自定义传递函数编辑器

**题目**：用 ImGui 实现一个简单的 1D TF 编辑器，允许用户拖动不透明度折线节点，实时更新渲染效果。

**思路提示**：
1. 不需要实现完整的曲线编辑器，用 4-8 个关键节点（密度位置 + alpha 值）的折线近似
2. 每个节点的 alpha 用 `ImGui::SliderFloat` 控制，密度位置可以固定
3. 根据节点插值生成完整的 256 条目查找表（节点之间线性插值）
4. 每次滑条值变化后调用 `tf.upload()` 更新 GPU 纹理
5. 思考：如何让节点可以被拖动改变位置？（提示：使用 ImGui 的 `InvisibleButton` + `IsItemHovered` + `IsMouseDragging` 实现）

---

### 练习 2：后向合成（Back-to-Front）实现与对比

**题目**：将着色器改为后向合成（从出射点向入射点步进），对比前向合成的视觉差异和性能差异。

**思路提示**：
1. 步进起点改为 `pos = origin + rayDir * tExit`（出射点），每步减去 `rayDir * STEP_SIZE`
2. 后向合成公式：`C_out = Cᵢ × αᵢ + C_out × (1 - αᵢ)`（当前体素在最前面）
3. 关键限制：后向合成无法使用 Early Exit（必须从头走到尾）
4. 理论上两种方式结果完全相同，但由于浮点精度差异可能有细微偏差
5. 性能对比：后向合成一般更慢（无 Early Exit），用 ImGui 显示帧时间对比

---

### 练习 3：梯度计算实现（预备 2D TF 的基础）

**题目**：在着色器中计算每个采样点的梯度向量，并用梯度法线进行简单的 Phong 光照。

**思路提示**：
1. 中心差分计算梯度：每个轴分别取前后两个邻域点的密度差
   ```
   gradient.x = (density(pos + dx, pos.y, pos.z) - density(pos - dx, ...)) / (2*delta)
   ```
2. 梯度向量的模 = 密度变化速率（即梯度幅度）
3. 对梯度向量归一化得到法线方向
4. Phong 漫反射：`diffuse = max(dot(normal, lightDir), 0.0)`
5. 思考：梯度计算需要 6 次额外的 3D 纹理采样（每轴 2 次），性能开销如何？可以预计算吗？

---

### 练习 4：多层体渲染（分层 TF）

**题目**：实现两个独立的传递函数层，分别控制骨骼层和软组织层，在 ImGui 中可以独立调节每层的颜色和透明度，在着色器中叠加两层结果。

**思路提示**：
1. 上传两个 TF 纹理（`uTF_bone` 和 `uTF_soft`），分别绑定到不同的纹理单元
2. 在步进循环中，查询两个 TF 的结果后相加（加权叠加）
3. ImGui 为两个层分别提供 alpha 乘数（全局强度控制）
4. 思考：两层直接相加 vs 先 Over 合成再加，效果有什么不同？
5. 扩展：能否实现"X 光模式"（所有体素半透明叠加，无 Early Exit，类似最大密度投影的叠加版）？

---

### 练习 5：步长自适应的 Opacity Correction 验证

**题目**：验证 Opacity Correction 公式的正确性。分别用 STEP_SIZE = 1/64、1/128、1/256 渲染同一体数据，若修正公式正确，三种步长下的渲染结果应该（几乎）相同。

**思路提示**：
1. 为每种步长设置对应的修正因子：`stepAlpha = 1 - pow(1-tf.a, STEP_SIZE * REF_STEP_INV)`
2. 渲染三个不同步长的结果，截图对比
3. 如果关闭 Opacity Correction（直接用 `tf.a * STEP_SIZE * scale`），观察不同步长下亮度的明显差异
4. 思考：Opacity Correction 在哪些情况下会失效？（提示：考虑 tf.a 接近 1.0 时，pow 的数值精度问题）

---

## 参考资料

- [Kniss, J. et al. "Multidimensional Transfer Functions for Interactive Volume Rendering" (2002)](https://dl.acm.org/doi/10.1109/TVCG.2002.1021575) — 2D 传递函数经典论文
- [Engel, K. et al. "Real-Time Volume Graphics" Chapter 3](http://www.real-time-volume-graphics.org/) — 传递函数设计完整介绍
- [Porter, T. & Duff, T. "Compositing Digital Images" (1984)](https://dl.acm.org/doi/10.1145/800031.808606) — Over 操作原始论文
- [Beer-Lambert Law - Wikipedia](https://en.wikipedia.org/wiki/Beer%E2%80%93Lambert_law) — Beer-Lambert 定律推导
- [HU Values in CT - Radiopaedia](https://radiopaedia.org/articles/hounsfield-unit) — CT HU 值参考
- [Pre-Multiplied Alpha - NVIDIA](https://developer.nvidia.com/content/alpha-blending-pre-or-not-pre) — 预乘 Alpha 详解
- [Volume Visualization - IEEE VIS](https://ieeevis.org/) — 体可视化顶级会议论文
- [ImDrawList API - ImGui](https://github.com/ocornut/imgui/blob/master/imgui.h) — ImGui 底层绘制接口文档
