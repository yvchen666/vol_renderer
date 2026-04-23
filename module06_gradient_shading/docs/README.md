# Module06 Gradient Shading

## 概述

本模块深入研究体数据中的**梯度计算**与**高级着色**技术，核心内容：

1. CPU 端预计算梯度场，存储为 `GL_RGBA16F` 3D 纹理
2. 实时梯度（Shader 内中心差分）vs 预计算梯度（查表）对比
3. 各向异性体素间距修正
4. 梯度方向调试视图（梯度方向→RGB）

---

## 1. 体数据梯度的物理意义

### 1.1 梯度是什么

体数据 `f(x,y,z)` 的梯度定义为：

```
∇f = (∂f/∂x, ∂f/∂y, ∂f/∂z)
```

它是一个向量场，每个位置的梯度向量满足：
- **方向**：指向 `f` 增加最快的方向
- **模长**：该方向上 `f` 的变化率（越大说明该处密度变化越剧烈）

### 1.2 在体渲染中的意义

| 梯度特征 | 物理含义 | 渲染应用 |
|----------|----------|----------|
| 梯度模长大 | 密度边界（如骨骼表面）| 近似法线，用于光照 |
| 梯度模长小 | 均匀区域（空气、均质组织）| 光照不显著 |
| 梯度方向 | 指向密度增加方向 | 法线方向（外表面） |

**关键洞察**：体数据中没有显式的三角面法线，但梯度向量天然地描述了隐式等密度面的法线方向。这是体绘制光照的物理基础。

### 1.3 梯度在 CT 数据中的含义

- **空气-骨骼界面**：密度从 -1000 HU 跃升到 +400 HU，梯度极大
- **骨骼内部**：密度均匀，梯度接近 0
- **软组织-空气界面**：密度梯度中等
- **造影剂充填血管**：血管壁处梯度大，内部梯度小

---

## 2. Sobel 3D vs 中心差分

### 2.1 中心差分（本模块使用）

```
∂f/∂x ≈ [f(x+1,y,z) - f(x-1,y,z)] / 2
```

**优点**：
- 实现简单，6 次纹理采样
- 精度等同于 Sobel 核心差分（二阶精度）

**缺点**：
- 对高频噪声敏感（噪声会产生虚假梯度）
- 不做方向加权

### 2.2 Sobel 3D

Sobel 算子是对中心差分加权邻域平均的扩展，3D Sobel X 核为：

```
前面 (z-1):   | 1  2  1 |   | 0  0  0 |   |-1 -2 -1 |
              | 2  4  2 |   | 0  0  0 |   |-2 -4 -2 |
              | 1  2  1 |   | 0  0  0 |   |-1 -2 -1 |

中间 (z=0):   | 0  0  0 |   （中心面）     | 0  0  0 |

后面 (z+1):   相应镜像
```

计算时对周围 26 个邻域加权，共需 26 次纹理采样。

**优点**：
- 各方向各向同性（旋转不敏感）
- 内建平滑，对噪声鲁棒

**缺点**：
- 运算量是中心差分的 4.3 倍（26 vs 6 次采样）
- 实时计算成本高，适合预计算

### 2.3 对比总结

| 特性 | 中心差分 | Sobel 3D |
|------|----------|----------|
| 采样次数 | 6 | 26 |
| 噪声鲁棒性 | 低 | 高 |
| 各向同性 | 不完全 | 是 |
| 精度（阶数）| 2 | 4 |
| 适用场景 | 实时、预处理噪声低 | 预计算、噪声数据 |

**本模块选择**：CPU 端预计算梯度时使用 Sobel 3D，Shader 内实时梯度使用中心差分（性能优先）。

---

## 3. 梯度幅值在 TF 中的应用（2D TF 概念）

### 3.1 1D TF 的局限性

传统 1D TF 仅以密度值为参数：
```
color, alpha = TF(density)
```

**问题**：软组织和骨骼可能有重叠的密度范围，1D TF 无法区分。

### 3.2 2D TF：密度 × 梯度幅值

2D TF 以密度值和梯度幅值为双参数：
```
color, alpha = TF(density, |∇f|)
```

**物理含义**：
- `(density=高, |∇f|=大)`：骨骼表面 → 骨骼颜色
- `(density=高, |∇f|=小)`：骨骼内部 → 可半透明
- `(density=中, |∇f|=大)`：软组织边界
- `(density=低, |∇f|=小)`：均匀空气区域 → 透明

**优势**：同一密度范围内，用梯度幅值区分"边界"和"内部"，实现更精细的分类。

### 3.3 实现思路

```glsl
// 2D TF 查询（使用 sampler2D）
vec2 tfCoord = vec2(density, gradMag);
vec4 tfColor = texture(uTF2D, tfCoord);
```

TF 纹理为 256×256 RGBA 纹理，横轴为密度，纵轴为梯度幅值。

---

## 4. 实时 vs 预计算性能分析

### 4.1 实时梯度开销

每个采样点需要 6 次额外纹理采样（`estimateGradient`），相比无光照版本增加 6 倍纹理采样量。对于步数 256 的光线，每片段需要约 `256 × 7 = 1792` 次纹理采样（含密度本身）。

### 4.2 预计算梯度开销

预计算在程序启动时进行一次 CPU 运算（对 128³ 体约耗时 10ms），运行时每个采样点只需 2 次纹理采样（密度 + 梯度）。

### 4.3 基准数据（参考）

| 方案 | 每片段采样次数 (256步) | GPU 时间参考 |
|------|----------------------|-------------|
| 无光照 DVR | 256 | 1× |
| 实时梯度 DVR | 256 × 7 = 1792 | ~5× |
| 预计算梯度 DVR | 256 × 2 = 512 | ~1.8× |

### 4.4 内存开销对比

| 数据 | 格式 | 大小（128³） |
|------|------|------------|
| 密度体 | GL_R32F | 8 MB |
| 梯度体 | GL_RGBA16F | 32 MB |
| 梯度体（低精度）| GL_RGBA8 | 16 MB |

**权衡**：对于交互式应用，预计算梯度是值得的内存换性能交易。对于内存受限（如 WebGL/移动端），实时梯度更合适。

---

## 5. 各向异性修正原理

### 5.1 什么是各向异性体素

医学 CT 数据通常不是各向同性的：
- **层内分辨率**（X/Y 轴）：0.5~1.0 mm/像素
- **层间间距**（Z 轴）：2~5 mm/像素（通常更大）

如果直接做中心差分而不考虑体素尺寸差异，Z 方向的差分会被"放大"（因为层间距大），导致梯度方向偏向 Z 轴。

### 5.2 修正公式

设体素间距为 `(sx, sy, sz)`（单位：毫米）：

```
∂f/∂x_world ≈ [f(i+1,j,k) - f(i-1,j,k)] / (2 · sx)
∂f/∂y_world ≈ [f(i,j+1,k) - f(i,j-1,k)] / (2 · sy)
∂f/∂z_world ≈ [f(i,j,k+1) - f(i,j,k-1)] / (2 · sz)
```

在 CPU 端 `gradient_volume.h` 中：

```cpp
float gx = (idx(x+1,y,z) - idx(x-1,y,z)) / (2.0f * spacing.x);
float gy = (idx(x,y+1,z) - idx(x,y-1,z)) / (2.0f * spacing.y);
float gz = (idx(x,y,z+1) - idx(x,y,z-1)) / (2.0f * spacing.z);
```

在 Shader 实时梯度中：

```glsl
return vec3(dx / uSpacing.x, dy / uSpacing.y, dz / uSpacing.z);
```

### 5.3 可视化效果

调整 Spacing 滑条，观察梯度调试视图中颜色分布的变化：
- 当 `spacing.z` 增大（模拟大层间距），Z 轴方向梯度被缩小，法线趋向均匀
- 当 `spacing` 设为 (1,1,1) 时，等同于标准中心差分

---

## 6. Mermaid 预计算梯度管线图

```mermaid
flowchart LR
    subgraph CPU["CPU 启动阶段"]
        A[原始密度数组<br>rawData float W×H×D] --> B[中心差分<br>含边界 clamp]
        B --> C[各向异性修正<br>÷ spacing.xyz]
        C --> D[计算幅值 mag=length grad]
        D --> E[归一化<br>÷ maxMag]
        E --> F[glTextureSubImage3D<br>GL_RGBA16F 3D 纹理]
    end

    subgraph GPU["GPU 渲染阶段（每帧）"]
        G[Fragment Shader<br>步进光线] --> H{uUsePrecomp?}
        H -- 是 --> I[texture uGradient pos<br>1次采样]
        H -- 否 --> J[中心差分<br>6次采样<br>uSpacing 修正]
        I & J --> K[normalize → 法线]
        K --> L[Blinn-Phong 光照]
        L --> M[Over 合成]
    end

    F --> GPU
```

---

## 7. 练习题

### 练习 1：Sobel 3D 预计算

当前 `GradientVolume::compute()` 使用中心差分（6 邻域）。

**任务**：在 `gradient_volume.h` 中添加 `computeSobel()` 方法，实现完整的 3D Sobel 算子（26 邻域加权），并与当前中心差分结果对比：
- 在调试视图中是否有明显差异？
- 在 Blinn-Phong 着色下高光质量是否提升？

---

### 练习 2：2D 传递函数

**任务**：将 TF 从 `sampler1D`（256×1）升级为 `sampler2D`（256×64），纵轴代表梯度幅值：
1. 修改 `createBoneTF()` 生成 256×64 的 RGBA 纹理
2. 在 fragment shader 中用 `vec2(density, gradMag)` 双参数查询 TF
3. 在 ImGui 中用伪色图显示 2D TF 的 alpha 通道

观察使用 2D TF 后骨骼内部和表面的分类效果。

---

### 练习 3：梯度幅值直方图

**任务**：在 CPU 端分析预计算梯度纹理的幅值分布，输出直方图：
1. 遍历 `gradData`，统计幅值区间 [0,0.1), [0.1,0.2), ..., [0.9,1.0] 的频率
2. 在 ImGui 中用 `ImGui::PlotHistogram` 显示结果
3. 根据直方图，确定"有意义的梯度幅值"阈值，过滤掉低幅值区域的光照计算

---

### 练习 4：平滑梯度（高斯预滤波）

体数据在梯度计算前先做高斯平滑，可以减少噪声引起的虚假梯度。

**任务**：在 `compute()` 前添加 CPU 端 3D 高斯模糊（σ=1.0，核大小 3×3×3）：

```cpp
// 高斯核（归一化后）
float kernel[3] = {0.25f, 0.5f, 0.25f};

// 对 rawData 做三次 1D 可分离高斯滤波（X/Y/Z 轴分别做）
std::vector<float> smoothed = rawData;
// ... 实现可分离高斯滤波
```

对比平滑前后的梯度调试视图和最终着色效果，特别是边界的锐利程度和噪声水平。

---

## 8. 实现架构

### 8.1 文件结构

```
module06_gradient_shading/
├── CMakeLists.txt
├── include/
│   ├── gradient_volume.h   # GradientVolume：CPU端预计算，GL_RGBA16F纹理上传
│   └── camera.h            # OrbitCamera 轨道相机
├── shaders/
│   ├── gradient_precomp.vert  # 包围盒顶点着色器
│   ├── gradient_precomp.frag  # 预计算梯度 DVR（volume + gradient 双纹理采样）
│   └── gradient_debug.frag   # 梯度调试视图（梯度方向→RGB映射）
├── src/
│   └── main.cpp              # 主程序：体数据、梯度体、双模式切换
└── docs/
    └── README.md
```

### 8.2 GradientVolume 结构体

```cpp
// include/gradient_volume.h
struct GradientVolume {
    GLuint texID = 0;

    // 预计算梯度场并上传 GL_RGBA16F 3D 纹理
    // spacing：各向异性体素间距（毫米/体素），默认 (1,1,1)
    void compute(const std::vector<float>& rawData, int W, int H, int D,
                 glm::vec3 spacing = glm::vec3(1.0f));

    void bind(int unit = 2) const {
        glBindTextureUnit(unit, texID);
    }

    ~GradientVolume() {
        if (texID) glDeleteTextures(1, &texID);
    }
};
```

关键点：
- 存储格式 `GL_RGBA16F`：xyz=梯度分量（归一化），w=梯度模长（归一化）
- 上传格式 `GL_RGBA, GL_FLOAT`：先在 CPU 计算 `glm::vec4` 数组，再一次性上传

### 8.3 三种渲染模式

| 模式 | 着色器 | 梯度来源 | 适用场景 |
|------|--------|----------|----------|
| 预计算梯度 DVR | gradient_precomp.frag | uGradient 纹理 | 默认交互模式 |
| 实时梯度 DVR | gradient_precomp.frag | Shader 内中心差分 | 调试对比 |
| 梯度调试视图 | gradient_debug.frag | 同上（可切换）| 可视化梯度分布 |

---

## 9. 片段着色器逐步解析

### 9.1 预计算梯度采样

```glsl
// gradient_precomp.frag
uniform sampler3D uGradient;  // GL_RGBA16F，xyz=归一化梯度，w=幅值

vec3 computeGradientPrecomp(vec3 pos) {
    // 直接查表：一次纹理采样获取梯度和幅值
    vec4 gradSample = texture(uGradient, pos);
    // gradSample.xyz 已经是归一化梯度方向
    // gradSample.w   是归一化梯度幅值 [0,1]
    return gradSample.xyz;  // 直接返回方向（已归一化）
}
```

### 9.2 实时梯度计算

```glsl
vec3 computeGradientRT(vec3 pos) {
    float eps = 1.0 / 128.0;  // 对应体数据分辨率的1个体素
    
    float dx = texture(uVolume, pos + vec3(eps, 0, 0)).r
             - texture(uVolume, pos - vec3(eps, 0, 0)).r;
    float dy = texture(uVolume, pos + vec3(0, eps, 0)).r
             - texture(uVolume, pos - vec3(0, eps, 0)).r;
    float dz = texture(uVolume, pos + vec3(0, 0, eps)).r
             - texture(uVolume, pos - vec3(0, 0, eps)).r;
    
    // 各向异性修正（将体素空间梯度转换为物理空间）
    return vec3(dx / uSpacing.x, dy / uSpacing.y, dz / uSpacing.z);
    // 注意：返回的不是归一化向量，需要后续 normalize
}
```

### 9.3 梯度调试视图着色器

```glsl
// gradient_debug.frag：将梯度方向映射为 RGB 颜色
vec3 gradientToColor(vec3 g) {
    // 梯度分量从 [-1,1] 映射到 [0,1]
    return g * 0.5 + 0.5;
    // 解读：
    //   +X 方向(右) → 偏红
    //   +Y 方向(上) → 偏绿
    //   +Z 方向(前) → 偏蓝
    //   纯白(0.5,0.5,0.5) → 梯度为零（均匀区域）
}
```

---

## 10. 调用时序图

```mermaid
sequenceDiagram
    participant Main as main.cpp
    participant GV as GradientVolume
    participant GL as OpenGL
    participant Frag as Shader

    Main->>GV: compute(density, W, H, D, spacing)
    GV->>GV: 三重循环：中心差分 + 各向异性修正
    GV->>GV: 计算 maxMag，全场归一化
    GV->>GL: glCreateTextures(GL_TEXTURE_3D)
    GV->>GL: glTextureStorage3D(GL_RGBA16F)
    GV->>GL: glTextureSubImage3D(gradData)

    loop 每帧
        Main->>GL: glBindTextureUnit(0, volumeTex)
        Main->>GL: glBindTextureUnit(1, tfTex)
        Main->>GV: bind(2) → glBindTextureUnit(2, gradTexID)
        Main->>GL: glUseProgram（根据 renderMode 选着色器）
        Main->>GL: glUniform* (含 uUsePrecomp, uSpacing)

        alt spacing 被修改
            Main->>GV: compute(density, W,H,D, newSpacing)
            note right of GV: 重新计算并上传梯度体
        end

        GL->>Frag: 渲染包围盒背面
        loop 步进
            Frag->>GL: texture(uVolume, pos) → density
            Frag->>GL: texture(uTF, density) → color+alpha
            alt uUsePrecomp == 1
                Frag->>GL: texture(uGradient, pos) → grad (1次)
            else 实时
                Frag->>GL: texture(uVolume, ±eps) × 6 → grad
            end
            Frag->>Frag: normalize(grad) → normal
            Frag->>Frag: Blinn-Phong(normal, viewDir, lightDir)
            Frag->>Frag: Over 合成
        end
        Frag->>GL: fragColor
    end
```

---

## 11. 关键代码片段

### 11.1 CPU 端梯度计算（含归一化）

```cpp
// gradient_volume.h - compute() 核心逻辑
void compute(const std::vector<float>& rawData, int W, int H, int D,
             glm::vec3 spacing)
{
    std::vector<glm::vec4> gradData(W * H * D);
    
    // Lambda：安全访问体素（边界 clamp）
    auto idx = [&](int x, int y, int z) -> float {
        x = std::clamp(x, 0, W-1);
        y = std::clamp(y, 0, H-1);
        z = std::clamp(z, 0, D-1);
        return rawData[z*H*W + y*W + x];
    };
    
    float maxMag = 0.0f;
    for (int z = 0; z < D; ++z)
    for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
        // 中心差分 + 各向异性修正
        float gx = (idx(x+1,y,z) - idx(x-1,y,z)) / (2.0f * spacing.x);
        float gy = (idx(x,y+1,z) - idx(x,y-1,z)) / (2.0f * spacing.y);
        float gz = (idx(x,y,z+1) - idx(x,y,z-1)) / (2.0f * spacing.z);
        float mag = std::sqrt(gx*gx + gy*gy + gz*gz);
        maxMag = std::max(maxMag, mag);
        gradData[z*H*W + y*W + x] = glm::vec4(gx, gy, gz, mag);
    }
    
    // 全场归一化（避免 FP16 溢出，同时统一尺度）
    if (maxMag > 0.0f)
        for (auto& g : gradData)
            g /= maxMag;  // 分量和幅值都除以 maxMag
    
    // 上传 GL_RGBA16F
    if (texID) glDeleteTextures(1, &texID);
    glCreateTextures(GL_TEXTURE_3D, 1, &texID);
    glTextureStorage3D(texID, 1, GL_RGBA16F, W, H, D);
    glTextureSubImage3D(texID, 0, 0,0,0, W,H,D,
                        GL_RGBA, GL_FLOAT, gradData.data());
    // 设置过滤参数（线性插值）
    glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}
```

---

## 12. 常见坑

**坑1：梯度坐标系不一致**

症状：光照方向明显错误（光源在左但高光在右）。原因：梯度在纹理空间（[0,1]³）中计算，光源位置在世界/观察空间。
修复：将光源位置转换到纹理空间，或确保包围盒是单位立方体（纹理空间=世界空间）。

**坑2：零向量法线导致 NaN**

症状：均匀区域出现黑色斑点或 NaN 传播导致整帧黑屏。原因：均匀区域梯度接近零，`normalize(vec3(0))` 返回 NaN。
修复：检查 `length(grad) > 0.001` 后再归一化，否则跳过光照计算。

**坑3：FP16 归一化前溢出**

症状：梯度纹理中出现 inf 或大量 NaN。原因：高密度对比度体数据的梯度幅值可能超过 FP16 最大值（65504）。
修复：始终先除以 `maxMag` 再上传。本模块已处理此问题。

**坑4：各向异性修正方向错误**

症状：修改 spacing.z 后法线仍偏斜，或修正方向反了。原因：公式中 spacing 应该除而非乘：`gx = diff / (2 * spacing.x)`，而不是 `gx = diff * spacing.x`。
物理原因：spacing 大意味着同样的体素差分代表更大的物理距离，单位长度的梯度应该更小。

**坑5：调试视图颜色全灰**

症状：梯度调试视图显示全部 (0.5, 0.5, 0.5) 灰色，无法判断梯度分布。原因：归一化后梯度的xyz分量都接近0（均匀体或边界太少），幅值权重过低。
修复：在调试视图中放大幅值（`alpha = clamp(mag * 5.0, 0, 1)`），确保有效梯度区域可见。

**坑6：GL_RGBA16F 格式上传数据类型错误**

症状：梯度纹理上传后全为 0 或乱码。原因：`glTextureSubImage3D` 的数据格式参数应为 `GL_RGBA, GL_FLOAT`（CPU 端存储的是 float），而不是 `GL_RGBA16F`（这是内部格式，不是传输格式）。
修复：内部格式（存储格式）和传输格式是两个独立参数，不能混用。

**坑7：只更新梯度体而忘记传递新的 spacing 给 Shader**

症状：间距修改后 Shader 内实时梯度的各向异性修正未生效。原因：CPU 端重新计算了预计算梯度体（使用了新 spacing），但 `uSpacing` uniform 没有同步更新。
修复：每次修改 spacing 后同时更新 `glUniform3fv(loc("uSpacing"), 1, ...)` 和重新调用 `gradVol.compute()`。

**坑8：预计算梯度与实时梯度的 eps 不一致**

症状：切换预计算/实时模式时光照效果差异很大（不是应有的质量差异，而是方向错误）。原因：预计算使用体素坐标差分（差1个体素），实时 Shader 用 `eps = 1/size`，但 size 和实际体素数不匹配。
修复：`eps` 应等于 `1.0 / 体素数`，确保和 CPU 端采样间隔一致。

---

## 13. 延伸阅读

| 资料 | 说明 |
|------|------|
| Engel et al. *Real-Time Volume Graphics* (2006), Ch.5 | 梯度估算与体光照完整章节 |
| Hege et al. *Volume Rendering* (1997) | 梯度方法综述 |
| Lichtenbelt et al. *Introduction to Volume Rendering* (1998) | 预计算梯度体的工业实践 |
| Hadwiger et al. *Advanced Illumination Techniques for GPU Volume Raycasting* (2008) | 高级体光照（阴影、散射） |
| OpenGL Reference - GL_RGBA16F | FP16 格式在 GPU 上的精度分析 |
| Kniss et al. *Multidimensional Transfer Functions for Interactive Volume Shading* (2002) | 2D TF 的经典论文 |

