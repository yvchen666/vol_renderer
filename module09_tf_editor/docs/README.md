# Module 09 — 交互式传递函数编辑器

## 概述

传递函数（Transfer Function，TF）是体绘制（Volume Rendering）的灵魂。它决定了体数据中不同密度值如何映射为颜色和不透明度，直接决定了最终渲染图像能"看到什么"。

本模块实现一个完整的交互式 TF 编辑器：
- **左侧**：实时 DVR 渲染（前后向合成）
- **右侧**：TF 编辑面板，包含密度直方图背景、可拖拽控制点、颜色编辑、预设切换、文件导入/导出

---

## 目录

1. [TF 编辑器 UX 设计原则](#tf-编辑器-ux-设计原则)
2. [传递函数数学定义](#传递函数数学定义)
3. [密度直方图计算](#密度直方图计算)
4. [控制点线性插值](#控制点线性插值)
5. [B-样条插值 TF](#b-样条插值-tf)
6. [2D 传递函数（密度×梯度幅值）](#2d-传递函数密度梯度幅值)
7. [ImGui 自定义绘制（ImDrawList）](#imgui-自定义绘制imdrawlist)
8. [TF 文件格式](#tf-文件格式)
9. [TF 编辑器架构图](#tf-编辑器架构图)
10. [代码结构](#代码结构)
11. [DVR 着色器原理](#dvr-着色器原理)
12. [预设设计](#预设设计)
13. [颜色空间考量](#颜色空间考量)
14. [练习题](#练习题)
15. [参考文献](#参考文献)

---

## TF 编辑器 UX 设计原则

好的 TF 编辑器应满足以下设计原则：

### 原则 1：直方图可视化上下文

在 TF 曲线背景下显示密度直方图，帮助用户理解体数据的密度分布，从而直觉性地选择控制点位置。直方图的峰值对应体数据中大量存在的密度值（如骨骼对应高密度峰，空气对应低密度峰）。

### 原则 2：即时反馈

每次修改控制点，立刻更新 DVR 渲染。渲染应足够快以在 1/60 秒内完成，或者使用异步更新（后台 GPU 计算）。

### 原则 3：可逆操作

支持撤销/重做（Undo/Redo）。用户探索 TF 参数空间时不可避免地需要回退。最简单的实现是维护一个 TF 状态历史栈。

### 原则 4：预设与自定义并存

提供常用医学预设（骨骼、软组织、肺窗等），同时允许完全自定义。预设是新用户快速上手的入口。

### 原则 5：控制点交互直观

- 点击空白处添加新控制点
- 拖拽控制点修改位置和不透明度
- 右键点击编辑颜色
- 端点（最低密度、最高密度）固定不可删除，只可修改颜色/透明度

### 原则 6：颜色渐变预览

在 TF 画布顶部显示当前 TF 的颜色渐变条（对应所有密度值的插值颜色），让用户直观看到整个 TF 的颜色映射结果。

---

## 传递函数数学定义

传递函数 `TF: [0,1] → ℝ⁴` 将归一化密度值映射为 RGBA 颜色和不透明度：

```
TF(d) = (R(d), G(d), B(d), α(d))
```

在体绘制中，TF 的使用方式：

```
前后向合成 (Front-to-Back):
  for each sample along ray:
    (r,g,b,a) = TF(density[sample])
    α_corrected = 1 - (1 - a)^(Δt / Δt_ref)
    C_accumulated += (1 - A_accumulated) * r,g,b * α_corrected
    A_accumulated += (1 - A_accumulated) * α_corrected
    if A_accumulated > 0.99: break (early termination)
```

`Δt` 是实际步长，`Δt_ref` 是参考步长（通常为体素大小）。不透明度修正保证了采样密度不同时视觉一致性。

---

## 密度直方图计算

密度直方图统计体数据中各密度值的出现频率，是 TF 编辑的重要可视化上下文。

### CPU 端实现

```cpp
void TFEditor::computeHistogram(const std::vector<float>& vol)
{
    histogram.fill(0.f);

    for (float v : vol) {
        int bin = (int)(v * 255.f);
        bin = std::clamp(bin, 0, 255);
        histogram[bin] += 1.f;
    }

    // 归一化 + 对数压缩
    float maxH = *std::max_element(histogram.begin(), histogram.end());
    for (float& h : histogram) {
        h /= maxH;
        // 对数压缩：突出低频密度的峰值，避免主峰完全压制其他特征
        h = std::log(1.f + h * 100.f) / std::log(101.f);
    }
}
```

### 对数压缩的必要性

CT 体数据中，空气（约 -1000 HU）和软组织（约 0~100 HU）的体素数量远多于骨骼（>400 HU）。若不压缩，骨骼对应的直方图峰会被软组织峰完全淹没，用户很难在正确位置放置控制点。

对数压缩公式：`h_log = log(1 + h * k) / log(1 + k)`，其中 k=100 时压缩效果较强，k=10 时较弱。

### GPU 端直方图（进阶）

对于大体数据（512³ 以上），CPU 端统计耗时可达数秒。可以用 Compute Shader 并行统计：

```glsl
// compute_histogram.comp
layout(binding=0, r32f) uniform readonly image3D uVolume;
layout(binding=1) buffer Histogram { uint bins[256]; };

void main() {
    ivec3 pos = ivec3(gl_GlobalInvocationID);
    float v = imageLoad(uVolume, pos).r;
    uint bin = uint(v * 255.0);
    atomicAdd(bins[bin], 1u);
}
```

---

## 控制点线性插值

本模块使用**分段线性插值（Piecewise Linear Interpolation）**。

### 算法

```
控制点列表（按 pos 排序）:
  P₀ = (p₀, c₀)
  P₁ = (p₁, c₁)
  ...
  Pₙ = (pₙ, cₙ)

对于输入密度 d：
  1. 找到 Pᵢ, Pᵢ₊₁ 使得 pᵢ ≤ d ≤ pᵢ₊₁
  2. t = (d - pᵢ) / (pᵢ₊₁ - pᵢ)
  3. 输出 = lerp(cᵢ, cᵢ₊₁, t)
```

### 烘培（Baking）到 256-entry LUT

```cpp
std::array<glm::vec4, 256> TFEditor::bake() const
{
    std::array<glm::vec4, 256> lut;
    for (int i = 0; i < 256; ++i) {
        float d = (float)i / 255.f;
        // 找到 d 对应的控制点区间
        // 线性插值
        lut[i] = interpolate(points, d);
    }
    return lut;
}
```

LUT 存储为 1D 纹理（`GL_TEXTURE_1D`），在着色器中用 `texture(uTF, density)` 采样。

---

## B-样条插值 TF

线性插值在控制点处产生折角，颜色/透明度的导数不连续。B-样条插值产生更平滑的曲线：

### Catmull-Rom 样条

```cpp
glm::vec4 catmullRom(glm::vec4 p0, glm::vec4 p1,
                     glm::vec4 p2, glm::vec4 p3, float t)
{
    float t2 = t * t, t3 = t2 * t;
    return 0.5f * (
        (2.f * p1) +
        (-p0 + p2) * t +
        (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * t2 +
        (-p0 + 3.f * p1 - 3.f * p2 + p3) * t3
    );
}
```

优点：通过所有控制点（插值而非逼近），视觉效果更平滑。
缺点：在端点需要额外的"幻影"控制点，且可能产生过冲（颜色值超出 [0,1] 范围，需要 `clamp`）。

### 何时使用哪种插值

| 场景 | 推荐插值 |
|------|----------|
| 快速原型 / 医学常规 | 线性插值（足够好，直观） |
| 艺术渲染 / 平滑过渡 | Catmull-Rom 样条 |
| 物理精确光学模型 | 三次 Hermite 样条（可控端点导数）|

---

## 2D 传递函数（密度×梯度幅值）

标准 1D TF 仅依赖密度值，可能无法区分具有相同密度但不同结构特征的区域。

2D TF 引入第二个维度——**梯度幅值**（gradient magnitude）：

```
TF2D: (density, gradient_magnitude) → (R, G, B, α)
```

**关键直觉**：
- 物体内部：密度均匀，梯度幅值**低**
- 物体表面/边界：密度快速变化，梯度幅值**高**
- 背景：低密度，低梯度幅值

通过设置 TF2D，可以只对边界区域赋予高不透明度，从而渲染出清晰的表面，同时完全抑制内部均匀区域的渲染。

### 预计算梯度幅值

```cpp
// 预计算每个体素的梯度幅值，存储为独立的 3D 纹理
for (int z=0;z<D;++z)
for (int y=0;y<H;++y)
for (int x=0;x<W;++x) {
    float gx = sample(x+1,y,z) - sample(x-1,y,z);
    float gy = sample(x,y+1,z) - sample(x,y-1,z);
    float gz = sample(x,y,z+1) - sample(x,y,z-1);
    gradMag[x+W*(y+H*z)] = sqrt(gx*gx + gy*gy + gz*gz);
}
```

2D TF LUT 存储为 `GL_TEXTURE_2D`，着色器中：
```glsl
vec2 tfCoord = vec2(density, gradMag);
vec4 tfSample = texture(uTF2D, tfCoord);
```

---

## ImGui 自定义绘制（ImDrawList）

ImGui 的 `ImDrawList` API 允许在任意 ImGui 窗口内绘制自定义 2D 图元（线、矩形、圆、曲线）。

### 获取 DrawList

```cpp
ImDrawList* draw = ImGui::GetWindowDrawList();
// 或者用于全屏覆盖绘制:
ImDrawList* draw = ImGui::GetForegroundDrawList();
```

### 坐标系统

`ImDrawList` 使用**屏幕坐标**（左上角为原点，向右 +X，向下 +Y），单位为像素。

当前 ImGui 窗口内的绘制需要参考 `ImGui::GetCursorScreenPos()` 获取当前光标的屏幕位置。

### 常用绘制函数

```cpp
// 填充矩形
draw->AddRectFilled(ImVec2(x0,y0), ImVec2(x1,y1), IM_COL32(r,g,b,a));

// 描边矩形
draw->AddRect(p_min, p_max, color, rounding, flags, thickness);

// 直线
draw->AddLine(ImVec2(x0,y0), ImVec2(x1,y1), color, thickness);

// 圆（填充）
draw->AddCircleFilled(ImVec2(cx,cy), radius, color, num_segments);

// 折线（多段线）
draw->AddPolyline(points, num_points, color, flags, thickness);

// 贝塞尔曲线
draw->AddBezierCubic(p1, p2, p3, p4, color, thickness);
```

### IM_COL32 宏

```cpp
// 从 0~255 的 RGBA 分量创建 32 位颜色
ImU32 col = IM_COL32(255, 128, 0, 200);  // 半透明橙色

// 从 glm::vec4 (0~1 范围) 转换
ImU32 fromVec4(glm::vec4 c) {
    return IM_COL32(
        (int)(c.r * 255),
        (int)(c.g * 255),
        (int)(c.b * 255),
        (int)(c.a * 255)
    );
}
```

### 不可见按钮技巧

ImGui 没有"画布"控件，常用技巧是在绘制区域上方放一个不可见按钮，捕获鼠标事件：

```cpp
// 1. 记录绘制起点
ImVec2 canvasPos = ImGui::GetCursorScreenPos();

// 2. 绘制（用 DrawList）

// 3. 放置不可见按钮覆盖整个绘制区域
ImGui::InvisibleButton("##canvas", canvasSize);

// 4. 查询按钮交互状态
bool hovered = ImGui::IsItemHovered();
bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
```

---

## TF 文件格式

本模块使用简单的文本格式（`.tf`）：

```
# Transfer Function — vol_renderer module09
# pos r g b a
0.000 0.000 0.000 0.000 0.000
0.200 0.200 0.100 0.100 0.020
0.400 0.600 0.400 0.200 0.100
0.600 0.900 0.800 0.600 0.400
0.800 1.000 1.000 0.900 0.800
1.000 1.000 1.000 1.000 1.000
```

### 设计考虑

1. **人类可读**：纯文本，可用文本编辑器修改
2. **注释支持**：以 `#` 开头的行为注释
3. **版本无关**：简单格式不依赖版本号（如需版本控制，可在首行添加 `version 1`）
4. **空格分隔**：避免 CSV 的逗号解析复杂性

### JSON 格式（可选扩展）

```json
{
  "name": "Bone",
  "version": 1,
  "points": [
    {"pos": 0.0, "r": 0.0, "g": 0.0, "b": 0.0, "a": 0.0},
    {"pos": 0.6, "r": 0.9, "g": 0.8, "b": 0.6, "a": 0.4},
    {"pos": 1.0, "r": 1.0, "g": 1.0, "b": 1.0, "a": 1.0}
  ]
}
```

JSON 格式的优点是可扩展（可加注释、元数据、创建时间等），但需要 JSON 解析库（如 `nlohmann/json`）。

---

## TF 编辑器架构图

```mermaid
graph LR
    subgraph 数据层
        V[体数据 vol\nfloat[64³]] --> H[直方图\nhistogram[256]]
        TFE[TFEditor\n控制点列表] --> B[烘培\nbake]
        B --> LUT[LUT\nglm::vec4[256]]
    end

    subgraph GPU 层
        LUT --> T1D[1D 纹理\nGL_TEXTURE_1D]
        V --> T3D[3D 纹理\nGL_TEXTURE_3D]
        T3D --> DVR[DVR Shader\n前后向光线投射]
        T1D --> DVR
        DVR --> FB[帧缓冲\n最终图像]
    end

    subgraph ImGui 层
        H --> UI[TF 编辑器 UI\nrenderUI]
        UI --> |拖拽控制点| TFE
        UI --> |选择预设| P[Preset\n骨骼/软组织/彩虹/MRI]
        P --> TFE
        UI --> |文件操作| F[TF 文件\n.tf 格式]
        F --> TFE
    end

    TFE --> |modified=true| B
    B --> |glTextureSubImage1D| T1D
```

---

## 代码结构

```
module09_tf_editor/
├── CMakeLists.txt
├── README.md
├── include/
│   └── tf_editor.h        # TFControlPoint, TFEditor 声明
├── src/
│   ├── main.cpp           # 窗口 + 双视口 + DVR 渲染 + TF 更新
│   └── tf_editor.cpp      # TF 编辑器完整实现（预设/烘培/UI/文件）
└── shaders/
    ├── dvr.vert            # 屏幕四边形顶点着色器
    └── dvr.frag            # 前后向 DVR 片元着色器（光线步进 + TF 采样）
```

### TFEditor 类接口

```cpp
struct TFEditor {
    std::vector<TFControlPoint> points;   // 控制点列表
    std::array<float, 256> histogram;     // 密度直方图

    // 核心操作
    void addPoint(float pos, glm::vec4 color);
    void removePoint(int index);
    std::array<glm::vec4, 256> bake() const;  // 线性插值生成 LUT

    // 预设
    void loadPreset(const std::string& name);

    // 文件 I/O
    void saveToFile(const char* path) const;
    void loadFromFile(const char* path);

    // 直方图
    void computeHistogram(const std::vector<float>& vol);

    // ImGui UI（返回 true 表示 TF 已修改）
    bool renderUI();
};
```

---

## DVR 着色器原理

本模块的 DVR 片元着色器实现完整的前后向光线合成：

### 光线生成

```glsl
// 相机位置（单位立方体外部）
vec3 eye = vec3(0.5, 0.5, -2.0);
// 应用旋转矩阵（用户拖拽旋转体数据）
vec3 ro = center + (uInvRot * (eye - center));
vec3 rd = normalize(uInvRot * vec4(ndc_dir, 0.0));
```

### AABB 求交

```glsl
bool rayAABB(vec3 ro, vec3 rd, out float tMin, out float tMax) {
    vec3 t0 = (vec3(0.0) - ro) / rd;
    vec3 t1 = (vec3(1.0) - ro) / rd;
    tMin = max(max(min(t0.x,t1.x), min(t0.y,t1.y)), min(t0.z,t1.z));
    tMax = min(min(max(t0.x,t1.x), max(t0.y,t1.y)), max(t0.z,t1.z));
    return tMax >= max(tMin, 0.0);
}
```

### 前后向合成

```glsl
vec4 accum = vec4(0.0);
for (int i = 0; i < STEPS; ++i) {
    float density = texture(uVolume, pos).r;
    vec4 tf = texture(uTF, density);
    // 不透明度修正（步长自适应）
    float alpha = 1.0 - pow(1.0 - tf.a, dt * ref_scale);
    // 前后向合成
    accum.rgb += (1.0 - accum.a) * tf.rgb * alpha;
    accum.a   += (1.0 - accum.a) * alpha;
    if (accum.a > 0.99) break; // 早退出
}
```

---

## 预设设计

本模块提供 4 个内置预设：

### Bone（骨骼）

模拟 CT 骨窗观察效果：
- 低密度（空气/软组织）：完全透明
- 中密度（肌肉/韧带）：轻微半透明，黄褐色
- 高密度（皮质骨）：不透明，白色

### Soft Tissue（软组织）

突出中等密度范围：
- 极低/高密度：透明
- 中等密度：肉色半透明
- 适合器官轮廓观察

### Rainbow（彩虹）

使用连续色谱（蓝→青→绿→黄→红）映射密度范围，适合快速识别密度分布，科研可视化常用。

### MRI

模拟 MRI 脑部 T1 加权图像配色：
- 背景（低信号）：透明
- 脑白质（高信号）：亮白半透明
- 紫色中间调

---

## 颜色空间考量

### sRGB vs 线性颜色空间

OpenGL 默认的帧缓冲为线性空间，但 ImGui 和显示器通常工作在 sRGB 空间。TF 中的颜色插值应在**线性**颜色空间进行，否则插值结果会有视觉偏差（中间颜色偏暗）。

```
TF 颜色定义（sRGB）→ 转换到线性 → 插值烘培 LUT → 渲染合成 → 输出（sRGB）
```

实际工程中，简单起见通常直接在 sRGB 中插值，视觉差异较小。

### 预乘 Alpha（Premultiplied Alpha）

前后向合成使用预乘 alpha：
```
C_premul = rgb * alpha
A_premul = alpha
```

不预乘时，颜色混合会产生错误（特别是半透明区域边界的"光晕"伪影）。本模块的合成代码已正确使用预乘 alpha。

---

## 练习题

### 练习 1：实现撤销/重做

添加 TF 状态历史栈：

```cpp
struct TFEditor {
    std::vector<std::vector<TFControlPoint>> history;
    int historyIdx = 0;

    void pushHistory() {
        history.resize(historyIdx + 1);
        history[historyIdx++] = points;
    }
    void undo() { if (historyIdx > 0) points = history[--historyIdx]; }
    void redo() { if (historyIdx < history.size()) points = history[historyIdx++]; }
};
```

在每次拖拽结束（鼠标释放时）调用 `pushHistory()`，在 ImGui 响应 Ctrl+Z / Ctrl+Y。

### 练习 2：B-样条插值

将 `bake()` 函数从线性插值改为 Catmull-Rom 样条：
1. 对控制点列表增加首尾两个"幻影"点（镜像端点）
2. 对每个相邻控制点对之间的 LUT 区间，用 Catmull-Rom 四点公式插值
3. 结果 clamp 到 [0,1] 范围
4. 对比线性与样条插值在骨骼预设中的视觉差异

### 练习 3：2D 传递函数

扩展 TFEditor 支持 2D TF（密度 × 梯度幅值）：
1. 预计算体数据的梯度幅值场（与 Module 06 相同）
2. 将 TF LUT 改为 256×256 的 2D 纹理（`GL_TEXTURE_2D`）
3. 修改 UI：用 2D 散点图显示 (密度, 梯度幅值) 的联合直方图
4. 控制点改为 2D 高斯核（在 2D 空间内的半透明"气泡"）

### 练习 4：TF 动画

实现 TF 的平滑时间插值动画：
1. 保存两个 TF 状态：`tfA` 和 `tfB`
2. 在渲染循环中，根据时间 `t = sin(glfwGetTime()) * 0.5 + 0.5` 插值
3. 烘培插值后的 TF LUT，上传到 GPU
4. 实现"骨骼→软组织"之间的渐变动画

```cpp
// 插值两个 LUT
for (int i = 0; i < 256; ++i)
    lut[i] = glm::mix(lutA[i], lutB[i], t);
```

---

## 参考文献

1. Pfister, H. et al. (2001). "The Transfer Function Bake-off." *IEEE Visualization 2001*, 259-266.
2. Kindlmann, G. & Durkin, J.W. (1998). "Semi-Automatic Generation of Transfer Functions for Direct Volume Rendering." *IEEE VGTC Symposium on Volume Visualization*, 79-86.
3. Rezk-Salama, C. et al. (2006). "Advanced Illumination Techniques for GPU Volume Raycasting." *ACM SIGGRAPH Courses*.
4. Hadwiger, M. et al. (2006). "Advanced Illumination Techniques for GPU-Based Volume Raycasting." *ACM SIGGRAPH 2006 Courses*.
5. Engel, K. et al. (2006). *Real-Time Volume Graphics*. A K Peters/CRC Press.
6. Dear ImGui GitHub: https://github.com/ocornut/imgui
7. Bourke, P. (1996). "Colour Ramping for Data Visualization." http://paulbourke.net/texture_colour/colourspace/

---

*Module 09 完。下一模块：Module 10 — 加速结构（空间跳跃与空区域跳过）*
