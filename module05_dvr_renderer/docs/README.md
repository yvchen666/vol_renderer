# Module05 DVR Renderer

## 概述

本模块实现完整的**直接体绘制（DVR, Direct Volume Rendering）**，包含：

1. Over 合成（前向 Alpha 合成）
2. 1D 传递函数（TF）纹理映射
3. 体光照：Blinn-Phong 着色，法线由中心差分梯度估计

---

## 1. Over 合成推导

### 1.1 连续模型：Beer-Lambert 定律

体绘制的物理基础是光线在参与介质（participating medium）中的传播。Beer-Lambert 定律描述光强衰减：

```
dI/ds = -σ(s) · I(s) + q(s)
```

其中：
- `σ(s)`：消光系数（extinction coefficient），描述每单位距离的吸收+散射
- `q(s)`：发射项（emission），描述体素自发光（如热体、荧光）
- `s`：光线参数

求解该 ODE 得到光线积分：

```
I(0→L) = ∫₀ᴸ q(s) · T(s) ds + I(L) · T(L)
```

透射率（transmittance）：
```
T(s₁→s₂) = exp(-∫_{s₁}^{s₂} σ(u) du)
```

### 1.2 离散近似

将光线离散为 N 个等距采样点，步长 Δs：

**透射率近似**：
```
T_i ≈ exp(-σ_i · Δs) ≈ 1 - α_i
```

其中 `α_i = 1 - exp(-σ_i · Δs)` 为第 i 个样点的不透明度。

**Over 合成（前到后）**：

```
C_out = C_in + C_i · α_i · (1 - A_in)
A_out = A_in + α_i · (1 - A_in)
```

这是 Porter-Duff "Over"操作的递推形式，其中 `(1 - A_in)` 是到达第 i 个样点时剩余的"透明度"（transmittance）。

### 1.3 后到前 vs 前到后

| 方向 | 公式 | 特点 |
|------|------|------|
| 前到后（Front-to-Back）| 上述递推 | 支持 early exit，节省计算 |
| 后到前（Back-to-Front）| `C = C_back · (1-α) + C_i · α` | 实现更简单，但不支持 early exit |

本模块采用**前到后**，因为体绘制中 early exit 对性能至关重要（遇到完全不透明结构即可停止）。

---

## 2. 预乘 Alpha（Premultiplied Alpha）

### 2.1 概念

标准（非预乘）颜色存储为 `(r, g, b, a)`，Over 合成时：
```
C_out = C_src * α_src + C_dst * (1 - α_src)
```

预乘 alpha 存储为 `(r·a, g·a, b·a, a)`，Over 合成简化为：
```
C_out_pm = C_src_pm + C_dst_pm * (1 - α_src)
```

### 2.2 优势

1. **数值精度**：避免颜色与 alpha 分别插值时的颜色"晕边"（color fringing）
2. **计算效率**：减少一次乘法
3. **正确混合**：GPU 的混合状态与预乘格式天然兼容

### 2.3 本模块实现

```glsl
// 前到后 Over 合成（隐式预乘）
accumulated.rgb += color * srcAlpha * (1.0 - accumulated.a);
accumulated.a   += srcAlpha * (1.0 - accumulated.a);
```

最终颜色 `accumulated.rgb` 已经是预乘格式（`Σ c_i · α_i · T_i`），最终输出时需要合成背景：

```glsl
vec3 finalRGB = accumulated.rgb + bgColor * (1.0 - accumulated.a);
```

---

## 3. Alpha 步长修正

### 3.1 问题

传递函数中的 `α` 值是针对某个**参考步长**（referenceStep）设计的。当实际步长不同时，直接使用 TF 中的 α 会导致过暗（步长过小）或过亮/饱和（步长过大）。

### 3.2 修正公式

假设参考步长为 `Δs_ref`，实际步长为 `Δs`：

```
α_corrected = 1 - (1 - α_TF)^(Δs / Δs_ref)
```

推导：`α = 1 - T = 1 - exp(-σΔs)`，所以 `σ = -ln(1-α)/Δs`

新步长下：`α' = 1 - exp(-σ · Δs') = 1 - (1-α)^(Δs'/Δs)`

```glsl
float refStep = 1.0 / 256.0;
float alphaCorrected = 1.0 - pow(max(1.0 - tfColor.a, 0.0),
                                  stepSize / refStep);
```

---

## 4. 体光照原理（梯度法线）

### 4.1 为什么用梯度作为法线

体数据中没有显式的表面，但**密度梯度方向**指向密度增加最快的方向——这恰好垂直于等密度面，即隐式表面的法线方向。

```
N(p) = ∇f(p) = (∂f/∂x, ∂f/∂y, ∂f/∂z)
```

**直觉**：站在 CT 骨骼表面，向内部看密度越来越高，梯度指向骨骼内部，法线向外（取负）

### 4.2 在哪里有意义

只有在**密度边界处**（梯度模长大）才应用光照，平坦区域（梯度≈0）跳过光照计算：

```glsl
float gradLen = length(grad);
if (gradLen > 0.001) {
    vec3 normal = grad / gradLen;
    color = blinnPhong(normal, viewDir, lDir, tfColor.rgb);
}
```

### 4.3 双面法线处理

梯度方向可能与视线方向同向或反向（取决于从体的哪一侧观察），应使用双面光照：

```glsl
// 确保法线朝向视点
if (dot(normal, viewDir) < 0.0) normal = -normal;
```

（本模块 dvr_lit.frag 中可自行添加此优化）

---

## 5. 中心差分梯度估计

### 5.1 公式

```
∂f/∂x ≈ [f(x+ε, y, z) - f(x-ε, y, z)] / (2ε)
```

在 shader 中对体纹理做 6 次采样（±x, ±y, ±z）：

```glsl
vec3 estimateGradient(vec3 pos) {
    float eps = 1.0 / 64.0;  // ≈ 2 体素步长（128³ 体）
    float dx = texture(uVolume, pos + vec3(eps,0,0)).r
             - texture(uVolume, pos - vec3(eps,0,0)).r;
    float dy = texture(uVolume, pos + vec3(0,eps,0)).r
             - texture(uVolume, pos - vec3(0,eps,0)).r;
    float dz = texture(uVolume, pos + vec3(0,0,eps)).r
             - texture(uVolume, pos - vec3(0,0,eps)).r;
    return vec3(dx, dy, dz);
}
```

注意：此处 `dx` 未除以 `2ε`，因为最终做了 `normalize`，方向不变，可省略常数因子。

### 5.2 采样频率选择

`eps` 的选择影响梯度质量：
- `eps` 太小：接近单体素差分，噪声大
- `eps` 太大：过平滑，丢失细节
- 经验值：2~4 体素间距（归一化体空间中约 `2/size` ~ `4/size`）

---

## 6. Mermaid DVR + 光照流程图

```mermaid
flowchart TD
    A[Fragment Shader 入口<br>vPos=包围盒插值坐标] --> B[intersectAABB<br>求入射/出射参数 t]
    B --> C{tEntry < tExit?}
    C -- No --> D[discard]
    C -- Yes --> E[初始化<br>accumulated=0, pos=入射点]
    E --> F[步进循环 i=0..steps]
    F --> G[采样 density = texture uVolume pos]
    G --> H[查询 TF<br>tfColor = texture uTF density]
    H --> I[Alpha 步长修正<br>alphaCorrected]
    I --> J{uLighting==1<br>且 alpha>0.01?}
    J -- Yes --> K[estimateGradient<br>6次纹理采样]
    K --> L[normalize 得法线]
    L --> M[Blinn-Phong<br>ambient+diffuse+specular]
    M --> N[得到光照后颜色 color]
    J -- No --> N2[color = tfColor.rgb]
    N & N2 --> O[Over 合成<br>accum.rgb += color*α*1-accum.a<br>accum.a += α*1-accum.a]
    O --> P{accum.a >= 0.99<br>Early Exit?}
    P -- Yes --> Q[结束循环]
    P -- No --> F
    Q --> R[合成背景色<br>final = accum.rgb + bg*1-accum.a]
    R --> S[输出 fragColor]
```

---

## 7. 性能优化方向

### 7.1 Early Ray Termination

本模块已实现：当累积 alpha ≥ 0.99 时提前终止。这对性能影响显著，特别是从正面观察骨骼时，大量光线在前几十步就已达到不透明度阈值。

### 7.2 空间跳跃（Empty Space Skipping）

对于含大量空白区域的体数据，可预计算**最小/最大值金字塔（MinMax Octree）**，跳过透明区域：
1. 构建体数据的 8-树（Octree）或 3D MIP 纹理
2. 光线步进时，若当前区域最大密度 < 透明阈值，直接跳到下一个非空块
3. 可将步数减少 40~80%

### 7.3 梯度预计算

每步调用 `estimateGradient` 需要 6 次纹理采样，成本较高。将梯度预计算为独立的 `GL_RGBA16F` 3D 纹理（xyz=梯度，w=模长），每步只需 1 次纹理采样。这是 module06 的主题。

### 7.4 自适应步长

在高梯度（边界）区域使用小步长，在低梯度（平坦）区域使用大步长，可在保持质量的同时减少总采样次数。

### 7.5 半精度浮点（FP16）

将体纹理从 `GL_R32F` 改为 `GL_R16F`，内存减半，纹理带宽减半，对计算密集型着色器性能提升明显。

---

## 8. 练习题

### 练习 1：双面法线

当前梯度方向未考虑观察方向，可能导致背面光照错误（暗面朝向光源）。

**任务**：在 `dvr_lit.frag` 的 `blinnPhong` 调用前添加双面法线修正：
```glsl
if (dot(normal, viewDir) < 0.0) normal = -normal;
```
观察修正前后的视觉差异，特别是旋转体时法线朝向的变化。

---

### 练习 2：多 TF 预设切换

当前只有骨骼预设。

**任务**：在 `main.cpp` 中实现至少 3 个 TF 预设：
- 骨骼（当前）
- 软组织（0.3~0.7 密度范围，红色半透明）
- 彩虹（全范围，密度 → HSV 色环）

在 ImGui 中添加预设下拉菜单，切换时用 `glTextureSubImage1D` 更新 TF 纹理内容（无需重建纹理对象）。

---

### 练习 3：光照衰减（光源距离衰减）

当前 Blinn-Phong 没有距离衰减。

**任务**：在 `dvr_lit.frag` 中为漫反射和高光乘以距离衰减因子：
```glsl
float dist = length(uLightPos - pos);
float attenuation = 1.0 / (1.0 + 0.1 * dist + 0.01 * dist * dist);
```
添加三个衰减系数的 uniform，在 ImGui 中实时调节，观察效果。

---

### 练习 4：Phong 阴影（体积阴影）

高阶挑战：实现体积自阴影（volumetric self-shadowing）。

**思路**：在每个采样点，向光源方向发射一条"阴影光线"，计算从该点到光源的透射率 `T_shadow`，将其乘到漫反射项：
```glsl
float shadow = computeShadowTransmittance(pos, uLightPos);
diffuse = diff * baseColor * shadow;
```

**提示**：阴影光线步进步长可以比主光线大（牺牲精度换速度），一般取 4~8 倍主步长。

---

### 练习 5：TF 编辑器（1D 样条 TF）

**任务**：结合 module03 的传递函数编辑器思想，实现一个简单的基于控制点的 1D TF 编辑器：
- 支持拖拽控制点调整颜色和 alpha
- 每次修改后实时更新 GL_RGBA8 纹理
- 使用线性插值在控制点之间生成 TF 表

参考 ImGui 的 `PlotLines` 和 `ColorEdit4` 控件。
