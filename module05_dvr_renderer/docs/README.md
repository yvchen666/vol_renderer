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

---

## 9. 实现架构

### 9.1 文件结构

```
module05_dvr_renderer/
├── CMakeLists.txt
├── include/
│   ├── shader.h          # Shader 工具类（编译、链接、uniform设置）
│   └── camera.h          # OrbitCamera 轨道相机
├── shaders/
│   ├── dvr.vert          # 包围盒顶点着色器，输出纹理空间坐标
│   └── dvr.frag          # DVR 片段着色器（Over合成 + Blinn-Phong）
├── src/
│   └── main.cpp          # 主程序：体数据生成、纹理上传、渲染循环
└── docs/
    └── README.md
```

### 9.2 Shader 工具类

`include/shader.h` 封装着色器编译、链接和 uniform 设置，避免在 main.cpp 中重复的 glGetUniformLocation 调用：

```cpp
// shader.h 核心接口
struct Shader {
    GLuint id = 0;

    void use() const { glUseProgram(id); }

    void setInt(const char* name, int v)           { glUniform1i(loc(name), v); }
    void setFloat(const char* name, float v)        { glUniform1f(loc(name), v); }
    void setVec3(const char* name, glm::vec3 v)    { glUniform3fv(loc(name), 1, glm::value_ptr(v)); }
    void setMat4(const char* name, glm::mat4 m)    { glUniformMatrix4fv(loc(name), 1, GL_FALSE, glm::value_ptr(m)); }

private:
    GLint loc(const char* name) const {
        return glGetUniformLocation(id, name);
    }
};
```

### 9.3 包围盒渲染策略

本模块使用**背面包围盒**（Back-face cube）策略：
1. 在顶点着色器中输出顶点的纹理空间坐标 `vTexPos`
2. 开启背面剔除（`GL_CULL_FACE`），只渲染背面
3. 在片段着色器中，`vTexPos` 即为光线出射点，结合相机位置计算入射点和光线方向

这种方式的优点：
- 无需额外的 FBO 来存储包围盒入射点纹理
- 对于 alpha 混合正确性无需特殊处理
- 代码简洁

---

## 10. 关键代码解析

### 10.1 DVR 片段着色器主循环

```glsl
// dvr.frag 核心循环（带注释）
void main() {
    // 从相机到当前片段方向
    vec3 rayDir = normalize(vTexPos - uCameraPos);
    
    // AABB 相交：求光线进出包围盒 [0,1]³ 的参数 t
    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);  // 不能为负（相机在包围盒内时 t.x < 0）
    float tExit  = t.y;
    if (tEntry >= tExit) discard;   // 未命中包围盒

    float stepSize = (tExit - tEntry) / float(uSteps);
    vec3  pos = uCameraPos + rayDir * (tEntry + stepSize * 0.5);  // 偏移半步避免首采样在边界

    vec4 accumulated = vec4(0.0);  // (rgb_premult, alpha)

    for (int i = 0; i < uSteps; ++i) {
        if (all(greaterThanEqual(pos, vec3(0.0))) && all(lessThanEqual(pos, vec3(1.0)))) {
            float density = texture(uVolume, pos).r;
            vec4  tfColor = texture(uTF, density);

            // Alpha 步长修正：保证物理正确性
            float refStep = 1.0 / 256.0;
            float alpha   = 1.0 - pow(max(1.0 - tfColor.a, 0.0), stepSize / refStep);
            alpha = clamp(alpha, 0.0, 1.0);

            // 体光照（仅在密度边界处）
            vec3 color = tfColor.rgb;
            if (uLighting == 1 && alpha > 0.01) {
                vec3 grad = estimateGradient(pos);
                float gradLen = length(grad);
                if (gradLen > 0.001) {
                    vec3 normal = grad / gradLen;
                    if (dot(normal, -rayDir) < 0.0) normal = -normal;  // 双面法线
                    vec3 lDir = normalize(uLightPos - pos);
                    color = blinnPhong(normal, -rayDir, lDir, tfColor.rgb);
                }
            }

            // 前向 Over 合成（预乘形式）
            accumulated.rgb += color * alpha * (1.0 - accumulated.a);
            accumulated.a   += alpha * (1.0 - accumulated.a);
        }

        // Early Ray Termination
        if (accumulated.a >= 0.99) break;
        pos += rayDir * stepSize;
    }

    // 合成背景
    vec3 bg = vec3(0.06, 0.06, 0.08);
    fragColor = vec4(accumulated.rgb + bg * (1.0 - accumulated.a), 1.0);
}
```

### 10.2 Blinn-Phong 函数

```glsl
vec3 blinnPhong(vec3 normal, vec3 viewDir, vec3 lightDir, vec3 baseColor) {
    // Blinn-Phong 三分量
    float ambient  = 0.2;
    float diff     = max(dot(normal, lightDir), 0.0);
    vec3  halfway  = normalize(viewDir + lightDir);
    float spec     = pow(max(dot(normal, halfway), 0.0), 32.0);

    vec3 result = baseColor * (ambient + 0.7 * diff)   // 环境 + 漫反射
                + vec3(0.5) * spec;                      // 高光（白色）
    return result;
}
```

---

## 11. 调用时序图

```mermaid
sequenceDiagram
    participant Main as main.cpp
    participant GL as OpenGL
    participant Vert as dvr.vert
    participant Frag as dvr.frag

    Main->>GL: glCreateTextures(GL_TEXTURE_3D) → volTex
    Main->>GL: glTextureStorage3D + glTextureSubImage3D
    Main->>GL: glCreateTextures(GL_TEXTURE_1D) → tfTex
    Main->>GL: glTextureSubImage1D (TF LUT)

    loop 每帧
        Main->>Main: 计算 MVP 矩阵（轨道相机）
        Main->>GL: glBindTextureUnit(0, volTex)
        Main->>GL: glBindTextureUnit(1, tfTex)
        Main->>GL: glUseProgram(dvrProg)
        Main->>GL: glUniform* (MVP, CameraPos, LightPos, 等)
        Main->>GL: glDrawElements(GL_TRIANGLES, 36, ...)

        GL->>Vert: 8个立方体顶点
        Vert->>Vert: 输出 vTexPos = aPos（纹理空间 [0,1]³）
        Vert->>Frag: vTexPos, gl_Position

        Frag->>Frag: intersectAABB → tEntry, tExit
        loop 步进循环（最多 uSteps 次）
            Frag->>GL: texture(uVolume, pos) → density
            Frag->>GL: texture(uTF, density) → tfColor
            Frag->>Frag: Alpha 步长修正
            opt 光照开启
                Frag->>GL: 6次 texture(uVolume) → 梯度
                Frag->>Frag: Blinn-Phong 着色
            end
            Frag->>Frag: Over 合成
            alt 累积 alpha >= 0.99
                Frag->>Frag: Early Exit
            end
        end
        Frag->>GL: fragColor 输出
    end
```

---

## 12. 常见坑

**坑1：Alpha 不校正导致步长敏感性**

症状：调整步进数量时，整体亮度剧烈变化。原因：TF 中的 alpha 值假设某个固定步长，不校正时步长变化直接改变了每步的"吸收量"。
修复：始终使用 `1 - (1-α)^(step/refStep)` 公式校正。

**坑2：预乘 Alpha 和非预乘 Alpha 混用**

症状：颜色偏暗或边界有光晕。原因：Over 合成假设输入是预乘颜色，如果 TF 纹理是非预乘存储（GL_RGBA8 标准颜色），直接做 Over 合成会导致过暗。
修复：要么在 TF 纹理中预乘，要么在 shader 中先乘以 alpha 再合成。

**坑3：梯度坐标系混乱（纹理空间 vs 世界空间）**

症状：光源移动但高光位置不随之改变，或高光方向明显错误。原因：梯度是在纹理空间（[0,1]³）中计算的，而光源位置可能在世界空间或观察空间中。
修复：确保梯度和光源方向处于同一坐标系，通常都转换到世界空间（纹理空间即为世界空间时此问题不存在）。

**坑4：AABB 相交中的 NaN/Inf 处理**

症状：某些视角下出现黑色条纹或全黑画面。原因：当光线方向的某个分量为 0 时，`1/dir` 产生 Inf，但大多数 GPU 能正确处理 Inf 的比较运算（IEEE 754 规范），不必特殊处理。
风险：部分旧驱动可能不符合 IEEE 754，需要加 `if (abs(dir.x) < 1e-6) dir.x = sign(dir.x)*1e-6` 防护。

**坑5：Early Ray Termination 阈值过低**

症状：部分正确不透明区域仍然可以"看穿"。原因：累积 alpha 阈值（如 0.95 或 0.99）设得太低，在一些角度下误提前终止。
修复：通常 0.99 是可靠阈值。注意阈值要和 TF 设计匹配。

**坑6：相机在包围盒内时的入射点错误**

症状：相机拉近到体数据内部时，渲染消失或异常。原因：光线入射参数 `tEntry` 可能为负（相机在包围盒内），需要 `tEntry = max(t.x, 0.0)` 而不是直接使用 `t.x`。
修复：上述 `max` 操作已包含在标准实现中。

**坑7：GL_TEXTURE_1D 支持（WebGL/ES 不支持）**

症状：在 ES/WebGL 环境下程序失败。原因：GL_TEXTURE_1D 在 OpenGL ES 和 WebGL 中不可用，需要使用 GL_TEXTURE_2D（1xN 大小）模拟。
修复：本课程只针对桌面 OpenGL 4.5，不受此影响，但需要注意移植时的差异。

**坑8：步进方向全为 0 时的死循环**

症状：程序卡死或极低帧率。原因：极端相机角度下，光线方向可能计算出接近零向量（浮点精度问题），导致步进无效。
修复：对 `rayDir` 做长度检查，小于阈值时 `discard`。

---

## 13. 延伸阅读

| 资料 | 说明 |
|------|------|
| Engel et al. *Real-Time Volume Graphics* (2006) | 体绘制经典教材，第3章详细推导 Over 合成 |
| Drebin et al. *Volume Rendering* (SIGGRAPH 1988) | DVR 算法原始论文 |
| Max N. *Optical Models for Direct Volume Rendering* (1995) | 光学模型统一框架 |
| Levoy M. *Display of Surfaces from Volume Data* (1988) | 经典 Volume Rendering 开创性论文 |
| LearnOpenGL - Advanced Lighting | Blinn-Phong 光照实现参考 |
| OpenGL 4.5 Specification, §7.6 | Uniform 变量规范 |
| Porter & Duff *Compositing Digital Images* (1984) | Over 合成操作的数学原型 |

