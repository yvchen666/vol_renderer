# Module 03 — 传递函数（Transfer Function）

## 学习目标

完成本模块后，你将能够：

1. 理解传递函数的定义及其在体绘制中的作用
2. 实现 CPU 端 1D 传递函数查找表，上传为 GPU 纹理
3. 在 DVR 着色器中正确使用 Over 合成公式
4. 设计骨骼、软组织等常见医学成像预设
5. 理解 1D 与 2D 传递函数的区别

---

## 1. 传递函数定义

### 1.1 什么是传递函数

传递函数（Transfer Function，TF）是体绘制中的核心概念：
**将体素的标量值（如密度/HU值）映射为光学属性（颜色和不透明度）的函数**。

```
TF: density ∈ [0, 1]  →  (R, G, B, α) ∈ [0,1]⁴
```

没有传递函数，你只能看到灰度体渲染（module02 的效果）。
有了传递函数，可以：
- 让骨骼显示为白色、软组织显示为红色
- 让空气完全透明，让骨骼几乎不透明
- 突出显示感兴趣的密度区间

### 1.2 医学 CT 的密度值

CT 数据的原始单位是 **HU（Hounsfield Unit，亨氏单位）**：

| 组织 | HU 范围 |
|------|---------|
| 空气 | -1000 |
| 肺组织 | -700 ~ -200 |
| 脂肪 | -150 ~ -50 |
| 水 | 0 |
| 软组织（肌肉） | 20 ~ 80 |
| 骨骼（松质骨） | 200 ~ 400 |
| 骨骼（密质骨） | 400 ~ 1000 |
| 金属植入物 | >1000 |

归一化到 [0,1]（本模块程序化数据）时的近似对应：
```
0.0  ← 空气
0.2  ← 软组织边界
0.5  ← 软组织中心
0.6  ← 骨骼边界
1.0  ← 致密骨骼
```

---

## 2. 1D 传递函数 vs 2D 传递函数

### 2.1 1D 传递函数

- 输入：密度标量值 d ∈ [0,1]
- 输出：RGBA 颜色
- 实现：256 个预计算条目组成的查找表，存储为 1D 纹理（或 2D height=1 纹理）

优点：
- 实现简单，性能好（单次纹理采样）
- 直觉上容易调节

缺点：
- 不同组织若密度相近则无法区分
- 骨骼与牙齿同为高密度，1D TF 无法单独分离

### 2.2 2D 传递函数

- 输入：(密度, 梯度幅度) 二元组
- 输出：RGBA 颜色
- 原理：梯度大 = 边界处，梯度小 = 内部均匀区域

```
梯度幅度
    ↑
高  │   ○ 边界（骨骼表面）
    │
低  │       ● 内部（骨骼内部）
    └────────────────→ 密度
   低                高
```

2D TF 允许独立控制"骨骼表面"和"骨骼内部"，分类更精确。
实现需要预计算梯度体数据，复杂度更高（module09 介绍）。

---

## 3. Over 合成公式推导

### 3.1 物理基础：Beer-Lambert 定律

光穿越介质时，强度随路径指数衰减：
```
I(s) = I₀ · exp(-∫₀ˢ μ(t) dt)
```
其中 μ(t) 是吸收系数，对应体素的不透明度。

### 3.2 离散化

将积分离散为步进求和：
```
τₙ = Σᵢ₌₀ⁿ μᵢ · Δs     （累积光学深度）
transmittance = exp(-τₙ)  （透射率）
```

### 3.3 Alpha 合成

引入 Alpha 表示不透明度：
```
αᵢ = 1 - exp(-μᵢ · Δs)   （单步不透明度）
```

前向 Over 合成（从前到后）：
```
颜色积累：  C_out = C_out + C_in * α_in * (1 - α_out)
透明度积累：α_out = α_out + α_in * (1 - α_out)
```

直觉解释：
- `C_in * α_in`：当前体素贡献的预乘颜色
- `(1 - α_out)`：之前体素尚未遮挡的"剩余通透率"
- 越往后贡献越小（被前面的体素遮挡）

### 3.4 步长对 Alpha 的影响

直接用 TF 查表得到的 α 是"参考步长 Δs₀"下的不透明度。
若实际步长 Δs ≠ Δs₀，需要修正：
```
α_actual = 1 - (1 - α_table)^(Δs / Δs₀)
```

本模块实现：
```glsl
float stepAlpha = 1.0 - pow(1.0 - tf.a, STEP_SIZE * 200.0);
```
其中 `200.0` 是参考步长的倒数（参考步长约 1/200）。

---

## 4. DVR 着色器代码讲解

### 4.1 完整片段着色器（dvr.frag）

```glsl
void main()
{
    const float STEP_SIZE = 1.0 / 128.0;  // 步长
    const int   MAX_STEPS = 512;

    vec3 rayDir = normalize(vPos - uCameraPos);

    // AABB 相交（与 module02 相同）
    vec2 t = intersectAABB(uCameraPos, rayDir);
    float tEntry = max(t.x, 0.0);
    float tExit  = t.y;
    if (tEntry >= tExit) discard;

    vec3  pos      = uCameraPos + rayDir * (tEntry + STEP_SIZE * 0.5);
    vec4  accColor = vec4(0.0);
    float accAlpha = 0.0;

    for (int i = 0; i < MAX_STEPS; ++i)
    {
        if (!inBounds(pos)) break;

        float density = texture(uVolume, pos).r;

        if (density > 0.001) {
            // 查找传递函数
            vec4 tf = texture(uTF, vec2(density, 0.5));

            // 步长校正
            float stepAlpha = 1.0 - pow(1.0 - tf.a, STEP_SIZE * 200.0);

            // Over 合成（前向，从前到后）
            accColor += vec4(tf.rgb * stepAlpha * (1.0 - accAlpha), 0.0);
            accAlpha += stepAlpha * (1.0 - accAlpha);

            if (accAlpha >= 0.99) break;
        }

        pos += rayDir * STEP_SIZE;
    }

    fragColor = vec4(accColor.rgb, accAlpha);
}
```

关键点解析：

1. **`density > 0.001` 跳过空白**：大部分体素是空气（density≈0），直接跳过可以显著提升性能。

2. **`texture(uTF, vec2(density, 0.5))`**：TF 存储为 256×1 的 2D 纹理，用 `(density, 0.5)` 采样（0.5 是 Y 方向中心）。

3. **步长校正**：`pow(1-α, step*200)` 确保不同步长下视觉效果一致。

4. **前向合成输出带 Alpha**：`fragColor = vec4(color, alpha)`，配合 `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)` 实现与背景混合。

### 4.2 传递函数纹理创建（transfer_function.h）

```cpp
void TransferFunction::upload()
{
    // 转换 float → uint8
    std::vector<uint8_t> bytes(256 * 4);
    for (int i = 0; i < 256; ++i) {
        bytes[i*4+0] = uint8_t(table[i].r * 255);
        bytes[i*4+1] = uint8_t(table[i].g * 255);
        bytes[i*4+2] = uint8_t(table[i].b * 255);
        bytes[i*4+3] = uint8_t(table[i].a * 255);
    }

    glCreateTextures(GL_TEXTURE_2D, 1, &texID);
    glTextureStorage2D(texID, 1, GL_RGBA8, 256, 1);
    glTextureSubImage2D(texID, 0, 0,0, 256,1, GL_RGBA, GL_UNSIGNED_BYTE, bytes.data());
    glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);  // 插值更平滑
    glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
}
```

选择 `GL_LINEAR` 滤波：两个控制点之间的密度值会平滑插值，避免颜色突变。

---

## 5. 三种预设传递函数设计

### 5.1 骨骼预设（preset 0）

```
不透明度
 1.0 │                     ██████
     │                   ██
     │                 ██
 0.0 │_________________
     0    0.3   0.6   1.0  → 密度

颜色：0-0.3 透明 | 0.3-0.6 淡红（软组织）| 0.6-1.0 白色（骨骼）
```

设计原则：
- 低密度（空气，d < 0.3）：完全透明
- 中密度（软组织，d = 0.3-0.6）：微弱红色，低透明度（保留解剖上下文）
- 高密度（骨骼，d > 0.6）：白色，高透明度（清晰显示骨架）

### 5.2 软组织预设（preset 1）

```
不透明度
 0.8 │             ████████
     │          ██
     │       ██
 0.0 │_______
     0   0.2  0.5  0.7  1.0 → 密度

颜色：渐变 深红 → 亮红 → 黄白
```

设计原则：
- 中密度（软组织，d = 0.2-0.7）：红色渐变，半透明（可见内部结构）
- 高密度（骨骼，d > 0.7）：黄白色，较高不透明度

### 5.3 彩虹预设（preset 2）

```
颜色：蓝 → 绿 → 黄 → 红  （全密度范围，调试用）
不透明度：线性增长，低密度处略有偏移防止完全消失
```

---

## 6. DVR 数据流图

```mermaid
flowchart TD
    A[体数据\nGL_R32F 3D 纹理] -->|texture\(uVolume, pos\)| B[密度 density ∈ \[0,1\]]
    C[传递函数\nGL_RGBA8 256×1 纹理] -->|texture\(uTF, vec2\(density, 0.5\)\)| D[RGBA 颜色 + 不透明度]
    B --> D
    D -->|步长校正\n1-\(1-α\)^step| E[校正后 stepAlpha]
    E -->|Over 合成\n前向积累| F[accColor, accAlpha]
    F -->|Early Exit?| G{accAlpha ≥ 0.99?}
    G -->|否| H[推进 pos\n继续步进]
    H --> A
    G -->|是| I[输出 fragColor\nvec4\(color, alpha\)]
```

---

## 7. ImGui TF 预览条

本模块在 ImGui 面板中显示传递函数颜色条，使用 `ImDrawList`：

```cpp
ImDrawList* draw = ImGui::GetWindowDrawList();
ImVec2 p = ImGui::GetCursorScreenPos();
for (int i = 0; i < 200; ++i) {
    int idx = int(i / 200.0f * 255.0f);
    glm::vec4 c = tf.table[idx];
    ImU32 col = IM_COL32(c.r*255, c.g*255, c.b*255, 255);
    draw->AddRectFilled({p.x+i, p.y}, {p.x+i+1, p.y+20}, col);
}
ImGui::Dummy(ImVec2(200, 20));  // 占位，使 ImGui 布局正确
```

颜色条将 table[0]...table[255] 横向展开显示，Alpha 不体现（避免视觉混乱）。

---

## 8. 常见问题

### 8.1 渲染结果与预期颜色不符

**可能原因**：`uTF` 绑定的纹理单元与 `glUniform1i(locTF, 1)` 不一致。

检查：
```cpp
tf.bind(1);          // 绑定到单元 1
glUniform1i(locTF, 1);  // 告诉着色器 TF 在单元 1
```

### 8.2 颜色有色带（分段明显）

**原因**：TF 各段之间颜色跳变，没有平滑过渡。

**解决**：在预设函数中用 `glm::mix` 平滑插值：
```cpp
col = glm::mix(startColor, endColor, smoothstep(0, 1, t));
```

### 8.3 体绘制结果太暗

**原因**：TF 的 Alpha 值偏小，或步长缩放因子不合适。

**调整**：
1. 增大 TF 的 alpha 值
2. 增大着色器中的 `STEP_SIZE * 200.0` 因子

### 8.4 切换预设后没有变化

**原因**：修改了 `tf.table` 但没有调用 `tf.upload()` 重新上传 GPU 纹理。

```cpp
// 正确做法：
if (currentPreset != prevSel) {
    tf.setPreset(currentPreset);  // 修改 CPU 端表
    tf.upload();                   // 重新上传到 GPU
}
```

---

## 9. 练习题

### 练习 1：自定义传递函数编辑器

用 ImGui 的 `PlotLines` 或 `DragFloat` 实现一个简单的 TF 编辑器：
- 允许用户拖拽不透明度曲线
- 修改后实时调用 `tf.upload()` 更新

### 练习 2：背向后合成（Back-to-Front）

将着色器改为从出射点向入射点步进（反向步进），使用后向 Over 合成：
```
C_out = C_in * α_in + C_out * (1 - α_in)
```
对比前向合成的视觉差异（注意：后向合成不支持 Early Exit）。

### 练习 3：梯度计算（伪 2D TF）

在着色器中计算采样点的梯度幅度：
```glsl
vec3 gradient;
gradient.x = texture(uVolume, pos + vec3(step,0,0)).r - texture(uVolume, pos - vec3(step,0,0)).r;
gradient.y = texture(uVolume, pos + vec3(0,step,0)).r - texture(uVolume, pos - vec3(0,step,0)).r;
gradient.z = texture(uVolume, pos + vec3(0,0,step)).r - texture(uVolume, pos - vec3(0,0,step)).r;
float gradMag = length(gradient);
```
利用梯度幅度调整 alpha：边界处（梯度大）增强不透明度，内部（梯度小）减弱不透明度。

### 练习 4：多层体渲染（分层 TF）

在 ImGui 中实现两个独立的 TF 层（如骨骼层和软组织层），各自控制颜色和不透明度，
在着色器中叠加两层的结果。

---

## 10. 参考资料

- [Kniss, J. et al. "Multidimensional Transfer Functions for Interactive Volume Rendering" (2002)](https://dl.acm.org/doi/10.1109/TVCG.2002.1021575)
- [Engel, K. et al. "Real-Time Volume Graphics" Chapter 3: Transfer Functions](http://www.real-time-volume-graphics.org/)
- [Porter, T. & Duff, T. "Compositing Digital Images" (1984) — Over 操作原始论文](https://dl.acm.org/doi/10.1145/800031.808606)
- [Beer-Lambert Law - Wikipedia](https://en.wikipedia.org/wiki/Beer%E2%80%93Lambert_law)
- [HU Values in CT - Radiopaedia](https://radiopaedia.org/articles/hounsfield-unit)
