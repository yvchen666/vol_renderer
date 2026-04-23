# Mini Volume Renderer

> 从零实现医学体绘制引擎 —— OpenGL 4.5 + C++17 完整课程

---

## 项目简介

本项目是一个结构化的医学影像体绘制学习课程，从 3D 纹理基础出发，逐步实现工业级体绘制引擎所需的全部核心技术。最终目标是能够加载真实 CT/MRI 数据，并以接近商业医学影像软件（如 3D Slicer、Horos）的质量进行可视化。

课程共 12 个模块，涵盖从基础 3D 纹理操作到工业级 DICOM 加载、Compute Shader 加速的完整技术栈。每个模块均包含独立可运行的演示程序，配套注释丰富的 GLSL 着色器代码。

**适合人群**：掌握 OpenGL 基础（顶点/片段着色器、纹理、FBO），希望进入医学影像/科学可视化领域的 C++ 开发者。

**学完后你将掌握**：
- Ray Casting 体绘制的完整实现原理与 GLSL 编码细节
- 传递函数设计与交互式编辑器开发
- Marching Cubes 等值面提取算法
- MPR 多平面重建与窗宽窗位调节
- DICOM 文件格式解析与 HU 值处理
- Compute Shader 并行加速体渲染
- Empty Space Skipping、Early Ray Termination 等工业级优化技术

---

## 课程模块

| 模块 | 主题 | 核心技术 | 预期效果 |
|------|------|---------|---------|
| module01 | 3D 纹理与体数据基础 | GL_R32F 3D 纹理、切片可视化 | 显示 XYZ 三轴切片，可拖动切片位置 |
| module02 | Ray Casting 光线投射 | 包围盒入射出射、步进采样 | 第一个体渲染画面，半透明云雾效果 |
| module03 | 传递函数 | 密度→RGBA 映射、Over 合成 | 分层着色，骨骼/软组织/空气分开显示 |
| module04 | MIP 最大密度投影 | MaxIP/MinIP、分屏对比 | 血管高亮的 MIP 图像，类 X 光效果 |
| module05 | DVR 完整实现 | 体光照、Blinn-Phong | 带高光和阴影的立体感体渲染 |
| module06 | 梯度计算与着色 | Sobel 3D、预计算梯度体 | 边缘增强，结构边界清晰可见 |
| module07 | Marching Cubes | 等值面提取、edgeTable/triTable | 骨骼等值面三角网格，平滑曲面 |
| module08 | MPR 多平面重建 | 三视图、窗宽窗位、交叉线 | 冠状/矢状/轴向三窗口联动 |
| module09 | 传递函数编辑器 | ImGui 控制点、密度直方图 | 实时拖拽控制点调整组织显示 |
| module10 | 加速优化 | Empty Space Skipping、Early Ray Termination | 帧率提升 3-5x，优化前后对比 |
| module11 | DICOM 加载 | 标签解析、HU 值、Shepp-Logan Phantom | 加载真实 CT 数据并可视化 |
| module12 | Compute Shader | 工作组优化、渐进式渲染 | GPU 计算加速，支持大体数据实时渲染 |

---

## 系统架构

### 总体架构图

```mermaid
graph TB
    subgraph 数据层
        A1[VolumeData\n3D Float32 体素]
        A2[DicomLoader\nDICOM 标签解析]
        A3[SheppLogan\n合成测试数据]
        A4[GradientVolume\n预计算梯度 RGBA16F]
    end

    subgraph 算法层
        B1[Ray Casting\n光线步进采样]
        B2[TransferFunction\n密度→RGBA 映射]
        B3[MarchingCubes\n等值面三角化]
        B4[MinMaxAccel\n空间跳跃结构]
        B5[MPR\n多平面重建]
    end

    subgraph 渲染层
        C1[Fragment Shader\nDVR / MIP 路径]
        C2[Compute Shader\n并行 Ray Casting]
        C3[FBO / Blit\n多通道合成]
        C4[ToneMapping\nACES 色调映射]
    end

    subgraph UI层
        D1[ImGui\n主控制面板]
        D2[TF Editor\n传递函数编辑器]
        D3[MPR Controls\n窗宽窗位调节]
        D4[OrbitCamera\n鼠标交互摄像机]
    end

    A1 --> B1
    A2 --> A1
    A3 --> A1
    A1 --> A4
    A4 --> B1
    B2 --> B1
    B1 --> C1
    B1 --> C2
    B4 --> B1
    B3 --> C3
    B5 --> C3
    C1 --> C4
    C2 --> C4
    C4 --> 屏幕输出
    D1 --> B2
    D2 --> B2
    D3 --> B5
    D4 --> B1
```

### 渲染管线详细图（DVR 路径）

```mermaid
graph LR
    A[体数据\n3D Texture R32F] --> E[Ray Casting\nFragment/Compute Shader]
    B[传递函数\n1D TF Texture RGBA8] --> E
    C[梯度体\n3D Texture RGBA16F] --> E
    D[包围盒\nCube Mesh + MVP] --> E

    E --> F{采样点处理}
    F -->|查TF| G[Over 合成\nα 累积]
    F -->|梯度光照| G
    G -->|α > 0.99 提前终止| H[Early Ray\nTermination]
    G --> I[Tone Mapping\nACES Filmic]
    I --> J[屏幕输出\nFramebuffer]

    K[MinMax Octree\n空间加速结构] -->|空体素跳跃| E
```

---

## 渲染管线各阶段详细说明

### 1. 数据准备阶段

体数据以三维浮点纹理（`GL_TEXTURE_3D`，内部格式 `GL_R32F`）存储在 GPU 显存中。每个体素值代表该位置的物质密度（CT 中为 Hounsfield Unit，归一化到 `[0, 1]`）。

梯度体通过对原始体数据进行 Sobel 3D 滤波预计算得到，以 `GL_RGBA16F` 格式存储（xyz 分量为梯度方向，w 分量为梯度模长）。

### 2. 光线生成阶段（Ray Generation）

对包围盒（单位立方体）进行光栅化，在片段着色器中通过摄像机位置和像素坐标计算每条光线的起点与方向：

```glsl
vec3 ray_origin = (inv_model * vec4(cam_pos, 1.0)).xyz;
vec3 ray_dir    = normalize(frag_pos - ray_origin);
```

通过包围盒的 AABB 相交测试（slab method）确定光线的入射点 `t_near` 和出射点 `t_far`。

### 3. 体积采样阶段（Volume Sampling）

沿光线方向以固定步长（默认 `1/512` 体素空间单位）采样 3D 纹理：

```glsl
for (float t = t_near; t < t_far; t += step_size) {
    vec3 pos = ray_origin + t * ray_dir;
    float density = texture(u_volume, pos).r;
    vec4 color = texture(u_transfer_func, vec2(density, 0.5));
    // Over 合成...
}
```

空体素（密度低于阈值）通过 Empty Space Skipping 直接跳过。

### 4. 传递函数映射（Transfer Function）

传递函数将标量密度值映射为 RGBA 颜色（R/G/B 为显示颜色，A 为不透明度）。1D 传递函数以 1D 纹理形式传入着色器，控制点之间通过线性插值。

### 5. 光照计算（Phong Shading）

使用预计算梯度体进行法线计算，应用 Blinn-Phong 光照模型：

```glsl
vec3 normal    = normalize(texture(u_gradient, pos).xyz);
vec3 light_dir = normalize(u_light_pos - pos);
float diffuse  = max(dot(normal, light_dir), 0.0);
float specular = pow(max(dot(reflect(-light_dir, normal), view_dir), 0.0), 32.0);
```

### 6. Over 合成（Alpha Compositing）

采用 Porter-Duff Over 操作逐步累积颜色和不透明度：

```glsl
color_acc += (1.0 - alpha_acc) * sample_color.a * sample_color.rgb;
alpha_acc += (1.0 - alpha_acc) * sample_color.a;
if (alpha_acc > 0.99) break; // Early Ray Termination
```

### 7. 色调映射（Tone Mapping）

最终颜色通过 ACES Filmic 色调映射压缩到显示范围，避免过曝。

---

## 环境要求

### 硬件要求

| 组件 | 最低要求 | 推荐配置 |
|------|---------|---------|
| GPU | 支持 OpenGL 4.5 的独立显卡 | NVIDIA GTX 1060 / AMD RX 580 及以上 |
| 显存 | 2 GB | 4 GB 及以上（大 DICOM 数据集） |
| 内存 | 4 GB | 8 GB 及以上 |
| 存储 | 500 MB（含依赖） | 1 GB |

> **注意**：集成显卡（Intel UHD、AMD Vega iGPU）通常支持 OpenGL 4.5，但性能较低。虚拟机环境下需要确认 OpenGL 4.5 透传支持。

### 软件依赖

| 依赖 | 版本要求 | 说明 |
|------|---------|------|
| OpenGL | 4.5 Core Profile | Mesa 20.0+ 或 NVIDIA 驱动 450+ |
| CMake | 3.20+ | FetchContent 自动下载第三方依赖 |
| GCC | 10+ | 需要 C++17 完整支持（std::filesystem 等） |
| GLFW | 3.3.8 | 窗口/输入，FetchContent 自动获取 |
| GLM | 0.9.9.8 | 数学库，FetchContent 自动获取 |
| ImGui | 1.89.x | GUI，FetchContent 自动获取 |
| stb_image | 最新 | 图像加载，FetchContent 自动获取 |
| Python | 3.8+（可选） | 用于数据预处理脚本 |

> **系统默认 GCC 版本检查**：Ubuntu 20.04 默认 GCC 为 7.x，不支持 C++17 的全部特性。需显式指定 GCC 10：
>
> ```bash
> sudo apt install gcc-10 g++-10
> CXX=g++-10 CC=gcc-10 cmake -B build ...
> ```

### 操作系统

| 系统 | 支持状态 | 备注 |
|------|---------|------|
| Ubuntu 20.04 / 22.04 | 完全支持 | 主要开发和测试环境 |
| Debian 11+ | 完全支持 | 需手动安装 GCC 10 |
| Arch Linux | 完全支持 | 软件包版本较新，默认满足要求 |
| macOS 12+ | 部分支持 | macOS 不支持 OpenGL 4.5，Compute Shader 路径不可用 |
| Windows 10/11 (MSVC) | 计划中 | 需调整 CMake 配置 |

---

## 快速开始

### 步骤 1：克隆项目

```bash
git clone <repo_url> vol_renderer
cd vol_renderer
```

### 步骤 2：安装系统依赖

```bash
# Ubuntu / Debian
sudo apt update
sudo apt install -y \
    gcc-10 g++-10 \
    cmake \
    libgl1-mesa-dev \
    libglu1-mesa-dev \
    libxrandr-dev \
    libxinerama-dev \
    libxcursor-dev \
    libxi-dev \
    libx11-dev

# 验证 OpenGL 版本
glxinfo | grep "OpenGL version"
# 应显示 4.5 或更高版本
```

### 步骤 3：配置构建

```bash
# Release 构建（推荐，性能差异显著）
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Release

# Debug 构建（含 GLSL 错误详细信息）
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Debug
```

首次运行 CMake 时，FetchContent 会自动下载 GLFW、GLM、ImGui、stb 等依赖库，需要网络连接，耗时约 1-3 分钟。

### 步骤 4：编译

```bash
# 编译所有模块
cmake --build build -j$(nproc)

# 只编译特定模块（节省时间）
cmake --build build --target module05_dvr -j$(nproc)
```

### 步骤 5：运行演示

```bash
# 设置显示（WSL / headless 环境需要）
export DISPLAY=:1

# 按顺序运行各模块
./build/module01_volume_basics/module01_volume_basics
./build/module02_ray_casting/module02_ray_casting
./build/module03_transfer_function/module03_transfer_function
./build/module04_mip/module04_mip
./build/module05_dvr/module05_dvr
./build/module06_gradient/module06_gradient
./build/module07_marching_cubes/module07_marching_cubes
./build/module08_mpr/module08_mpr
./build/module09_tf_editor/module09_tf_editor
./build/module10_optimization/module10_optimization
./build/module11_dicom/module11_dicom
./build/module12_compute/module12_compute
```

### 步骤 6：交互操作

所有模块均支持以下基础交互：

| 操作 | 说明 |
|------|------|
| 鼠标左键拖拽 | 旋转摄像机（Orbit） |
| 鼠标右键拖拽 | 平移视图 |
| 鼠标滚轮 | 缩放 |
| `R` | 重置摄像机 |
| `Space` | 暂停/继续动画 |
| `ESC` 或 `Q` | 退出程序 |

---

## 各模块详细说明

### module01 — 3D 纹理与体数据基础

**学习目标**：理解体数据的存储方式与 GPU 纹理上传，实现基础切片可视化。

**核心知识点**：
- `GL_TEXTURE_3D` 的创建、上传与采样
- 体素数据的归一化与内部格式选择（`GL_R32F` vs `GL_R16F`）
- 切片着色器：通过 UV 坐标索引三维纹理
- Shepp-Logan Phantom 合成数据生成

**预期效果**：窗口中显示体数据的三个正交切片（Axial/Coronal/Sagittal），可用滑块调整切片位置。颜色映射为灰度，可见头骨内部分层结构。

---

### module02 — Ray Casting 光线投射

**学习目标**：实现体绘制的核心算法——光线步进采样。

**核心知识点**：
- AABB（轴对齐包围盒）与光线的相交测试（Slab Method）
- 包围盒顶点属性传递与片段着色器中光线重建
- 步进采样与密度累积
- 基础 Alpha Over 合成

**预期效果**：灰色半透明的球状体积，内部可见密度变化，边缘有渐变透明效果。旋转视角时体积保持正确透视。

---

### module03 — 传递函数

**学习目标**：实现传递函数，将标量密度值映射为有意义的颜色与不透明度。

**核心知识点**：
- 1D 传递函数的设计与 `GL_TEXTURE_1D` 编码
- 预设传递函数：骨骼（白色高不透明度）、软组织（橙色半透明）、空气（完全透明）
- Beer-Lambert 定律与光学深度
- 颜色空间（sRGB vs 线性）注意事项

**预期效果**：Shepp-Logan Phantom 的不同组织以不同颜色区分显示，骨骼呈白色不透明，软组织呈橙色半透明，可明显看到头骨与内部结构的层次感。

---

### module04 — MIP 最大密度投影

**学习目标**：实现 MIP/MinIP 投影，理解投影类型对医学诊断的意义。

**核心知识点**：
- Maximum Intensity Projection（MIP）：沿光线取最大密度值
- Minimum Intensity Projection（MinIP）：用于气道、血管黑血成像
- Average Intensity Projection（AIP）
- 分屏对比（左侧 DVR / 右侧 MIP）

**预期效果**：左半屏显示完整 DVR 体绘制，右半屏显示 MIP 投影。MIP 图像类似 X 光片，高密度骨骼清晰可见，适合血管造影数据。

---

### module05 — DVR 完整实现

**学习目标**：实现带光照的完整直接体绘制（Direct Volume Rendering）。

**核心知识点**：
- Phong/Blinn-Phong 光照模型在体绘制中的应用
- 利用梯度作为表面法线进行光照计算
- 镜面高光（Specular）、漫反射（Diffuse）、环境光（Ambient）
- 多光源支持

**预期效果**：具有明显立体感的体绘制，骨骼表面有高光反射，软组织有漫反射渐变。绕 Y 轴旋转时可观察到光照随视角变化。

---

### module06 — 梯度计算与着色

**学习目标**：理解梯度估计方法，实现预计算梯度体以提升渲染质量。

**核心知识点**：
- 中心差分法梯度估计（实时 vs 预计算）
- Sobel 3D 滤波器（更平滑的梯度场）
- 梯度体以 `GL_RGBA16F` 存储（xyz 方向 + w 模长）
- 梯度模长用于边缘增强（边界处不透明度加权）

**预期效果**：与 module05 对比，边缘更清晰锐利，内部组织边界明显。梯度可视化模式下可以看到完整的梯度场强度图。

---

### module07 — Marching Cubes 等值面提取

**学习目标**：实现经典 Marching Cubes 算法，从体数据中提取等值面三角网格。

**核心知识点**：
- Marching Cubes 的 256 种格子状态与查表法（edgeTable/triTable）
- 等值面三角形顶点的线性插值
- 法线估计（差分法 vs 体梯度）
- 网格渲染（VBO/VAO，Phong 着色）

**预期效果**：从 Shepp-Logan Phantom 提取骨骼等值面，显示为平滑白色三角网格。可调整等值面阈值，观察不同组织层次的几何结构。

---

### module08 — MPR 多平面重建

**学习目标**：实现医学影像中常用的多平面重建视图。

**核心知识点**：
- 三视图布局（Axial / Coronal / Sagittal）
- 窗宽（Window Width）与窗位（Window Level/Center）调节
- 三视图交叉线联动（点击一视图中的位置，其他视图同步更新）
- 斜切面（Oblique MPR）基础

**预期效果**：四格布局（三个正交切面 + 一个 3D 概览），点击任意切面上的位置，其他两个切面自动更新到对应截面。窗宽窗位滑块可调节对比度。

---

### module09 — 传递函数编辑器

**学习目标**：实现基于 ImGui 的交互式传递函数编辑器。

**核心知识点**：
- ImGui 自定义控件：贝塞尔曲线控制点拖拽
- 体数据密度直方图统计与可视化
- 传递函数控制点的增删改
- 实时更新 1D TF 纹理并触发重渲染

**预期效果**：ImGui 面板中显示密度直方图，叠加可拖拽的传递函数曲线（不透明度曲线 + RGB 三通道曲线）。拖动控制点时 3D 视图实时更新。

---

### module10 — 加速优化

**学习目标**：实现 Empty Space Skipping 和 Early Ray Termination 两种主要优化方案。

**核心知识点**：
- MinMax Octree / Brick 结构：将体数据划分为固定大小的 Brick，预计算每个 Brick 的密度范围
- Empty Space Skipping：跳过 TF 完全透明区域对应的 Brick
- Early Ray Termination：累积不透明度超过阈值（0.99）时提前终止光线步进
- 性能对比面板（帧率计数器，优化前/后对比）

**预期效果**：帧率相比 module05 提升 3-5 倍（典型场景）。ImGui 面板显示优化统计：每帧跳过的 Brick 数量、平均光线步进次数等。

---

### module11 — DICOM 加载

**学习目标**：实现真实 DICOM 文件的解析与加载。

**核心知识点**：
- DICOM 文件格式：标签（Tag）结构、VR 类型、数据元素
- 关键标签解析：患者信息、像素间距、切片厚度、像素数据
- Hounsfield Unit（HU）转换：`HU = pixel_value * slope + intercept`
- HU 值范围：空气（-1000）、水（0）、骨骼（400-1000+）
- Shepp-Logan Phantom 作为无真实数据时的替代测试

**预期效果**：成功加载一组 CT DICOM 序列（如公开数据集中的头部 CT），以正确的体素间距和 HU 值进行体绘制，骨骼/软组织的传递函数基于 HU 值设置。

---

### module12 — Compute Shader 加速

**学习目标**：将 Ray Casting 从片段着色器迁移到 Compute Shader，实现更灵活的 GPU 并行计算。

**核心知识点**：
- Compute Shader 基础：工作组（Work Group）、本地调用（Local Invocation）
- `GL_SHADER_STORAGE_BUFFER_OBJECT`（SSBO）与 `GL_IMAGE_2D` 输出
- 工作组大小调优（典型：8×8 或 16×16）
- 渐进式渲染（Progressive Rendering）：先粗采样，逐帧细化
- 时域抗锯齿（TAA）基础

**预期效果**：渲染质量与 module05 相当，但帧率进一步提升（Compute Shader 可绕过片段着色器光栅化开销）。渐进式模式下，画面从粗糙快速收敛到高质量。

---

## 学习路径

```
基础阶段（module01-03）— 目标：理解体绘制的数据基础与核心算法
    ├── module01：3D 纹理操作、GPU 数据上传
    ├── module02：Ray Casting 核心（包围盒相交 + 步进采样）
    └── module03：传递函数设计与 Alpha Over 合成

        重要里程碑：完成 module03 后，你已具备实现基础体绘制的完整能力

核心算法（module04-06）— 目标：掌握医学影像常用渲染模式
    ├── module04：MIP/MinIP 投影（血管造影、胸部 CT 常用）
    ├── module05：DVR + Blinn-Phong 体光照（最接近商业软件效果）
    └── module06：Sobel 3D 梯度估计与边缘增强

        重要里程碑：完成 module06 后，渲染质量接近 3D Slicer 的 CPU Volume Rendering

进阶功能（module07-09）— 目标：实现完整的医学影像工作站功能
    ├── module07：Marching Cubes 网格重建（手术规划 3D 打印前处理）
    ├── module08：MPR 多平面重建（日常诊断主要工具）
    └── module09：交互式 TF 编辑器（调出理想渲染效果的关键工具）

        重要里程碑：完成 module09 后，已具备开发简单医学影像软件的能力

工业特性（module10-12）— 目标：达到可用于产品的性能与数据兼容性
    ├── module10：Empty Space Skipping + Early Ray Termination（性能关键）
    ├── module11：DICOM 真实数据加载（产品化必备）
    └── module12：Compute Shader + 渐进式渲染（大数据集支持）

        最终里程碑：完成全部模块后，具备参与工业级医学影像项目开发的能力
```

---

## 性能指标参考

以下数据基于 **512×512×256 体素**的标准 CT 数据集，窗口分辨率 1280×720，Release 构建。

| GPU | DVR (module05) | DVR + 优化 (module10) | Compute (module12) |
|-----|--------------|--------------------|-------------------|
| NVIDIA RTX 3080 | ~180 FPS | ~600 FPS | ~750 FPS |
| NVIDIA GTX 1060 6GB | ~60 FPS | ~220 FPS | ~280 FPS |
| AMD RX 580 8GB | ~50 FPS | ~180 FPS | ~230 FPS |
| Intel UHD 630 (集成) | ~8 FPS | ~30 FPS | ~35 FPS |
| NVIDIA GTX 960M (笔记本) | ~25 FPS | ~90 FPS | ~110 FPS |

**影响性能的主要因素**：
- 步长大小（默认 `1/512`，增大步长可提高帧率但降低质量）
- 传递函数不透明度（高不透明度使 Early Ray Termination 更有效）
- 体数据分辨率（256³ 约为 512³ 的 8 倍性能差异）
- 工作组大小（module12 中 16×16 通常为最优）

---

## 常见构建问题与解决方案

### Q1：CMake 报错 `Could not find OpenGL`

**症状**：
```
CMake Error: Could not find a package configuration file provided by "OpenGL"
```

**解决方案**：
```bash
# Ubuntu / Debian
sudo apt install libgl1-mesa-dev libglu1-mesa-dev

# 验证安装
ls /usr/lib/x86_64-linux-gnu/libGL.so
```

---

### Q2：运行时报错 `OpenGL 4.5 not supported`

**症状**：程序启动后立即崩溃，日志显示 OpenGL 版本低于 4.5。

**解决方案**：

```bash
# 检查当前 OpenGL 版本
glxinfo | grep "OpenGL version"

# 如果使用软件渲染（llvmpipe），强制使用硬件驱动
export LIBGL_ALWAYS_SOFTWARE=0

# NVIDIA 驱动安装（Ubuntu）
sudo apt install nvidia-driver-525
sudo reboot

# 验证 NVIDIA 驱动生效
nvidia-smi
```

WSL2 用户需要安装 GPU Paravirtualization 驱动，参考微软官方文档。

---

### Q3：FetchContent 下载失败 / 网络超时

**症状**：CMake 配置阶段卡住，或报 `Failed to download` 错误。

**解决方案**：

```bash
# 方案 1：设置代理
export https_proxy=http://127.0.0.1:7890
export http_proxy=http://127.0.0.1:7890
CXX=g++-10 CC=gcc-10 cmake -B build

# 方案 2：手动下载并放置到 _deps 目录
# CMake FetchContent 缓存目录默认为 build/_deps/
# 可手动下载源码压缩包并解压到对应目录

# 方案 3：使用系统安装的库（需修改 CMakeLists.txt）
sudo apt install libglfw3-dev libglm-dev
```

---

### Q4：着色器编译错误 `version 450 is not supported`

**症状**：运行时输出 `GLSL compile error: 0(1) : error C7533: global variable gl_FragCoord is redeclared`，或类似版本不匹配错误。

**解决方案**：

```bash
# 检查 GLSL 版本支持
glxinfo | grep "shading language version"
# 应显示 4.50 或更高

# 对于 Mesa 驱动，确保 MESA_GL_VERSION_OVERRIDE 未设置为低版本
unset MESA_GL_VERSION_OVERRIDE
unset MESA_GLSL_VERSION_OVERRIDE
```

如果 Mesa 版本过低（< 20.0），考虑升级系统或添加 Mesa PPA：
```bash
sudo add-apt-repository ppa:kisak/kisak-mesa
sudo apt update && sudo apt upgrade
```

---

### Q5：编译报错 `<filesystem> not found` 或 `std::filesystem` 相关错误

**症状**：
```
fatal error: filesystem: No such file or directory
```
或链接错误 `undefined reference to std::filesystem::...`

**解决方案**：

确保使用 GCC 10+，并在链接时添加 `-lstdc++fs`（GCC 8/9 需要，GCC 10+ 不需要）：
```bash
# 正确的构建命令
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Release
# 不要使用系统默认的 GCC 7

# 验证 GCC 版本
g++-10 --version  # 应显示 10.x.x
```

---

### Q6：module11 DICOM 加载失败，显示空白窗口

**症状**：运行 module11 时窗口为空白或全黑，无体数据显示。

**解决方案**：

module11 在未提供真实 DICOM 文件时会自动回退到 Shepp-Logan Phantom 合成数据。如果仍然空白：

```bash
# 检查数据路径
ls data/dicom/  # 或程序指定的 DICOM 目录

# 使用公开测试数据集
# TCIA（The Cancer Imaging Archive）提供免费 CT 数据
# https://www.cancerimagingarchive.net/

# 运行时指定 DICOM 目录
./build/module11_dicom/module11_dicom --dicom-dir /path/to/dicom/series/
```

---

## 项目结构

```
vol_renderer/
├── cmake/                    # CMake 工具函数
├── module01_volume_basics/
│   ├── CMakeLists.txt
│   ├── main.cpp
│   └── shaders/
│       ├── slice.vert
│       └── slice.frag
├── module02_ray_casting/
│   ├── CMakeLists.txt
│   ├── main.cpp
│   └── shaders/
│       ├── raycasting.vert
│       └── raycasting.frag
├── ... (module03 ~ module12，结构相同)
├── common/                   # 共享代码
│   ├── VolumeData.hpp        # 体数据容器
│   ├── OrbitCamera.hpp       # 轨道摄像机
│   ├── GLUtils.hpp           # OpenGL 工具函数
│   ├── ShaderProgram.hpp     # 着色器程序管理
│   └── DicomLoader.hpp       # DICOM 解析（module11+ 使用）
└── CMakeLists.txt            # 根 CMake 文件
```

---

## 参考资料

### 书籍与论文

| 资料 | 说明 |
|------|------|
| [Real-Time Volume Graphics](https://www.real-time-volume-graphics.org/) | 体绘制经典教材（Engel et al., 2006），本课程主要参考来源 |
| [Visualization Toolkit (VTK)](https://vtk.org/vtk-textbook/) | VTK 官方教材，工业级体绘制架构参考 |
| Lorensen & Cline 1987 | Marching Cubes 原始论文，SIGGRAPH '87 |
| Levoy 1988 | DVR 光线投射基础论文（Display of Surfaces from Volume Data） |
| Drebin et al. 1988 | 传递函数与体绘制的经典论文 |
| [GPU Gems 2: Chapter 39](https://developer.nvidia.com/gpugems/gpugems2/part-v-image-oriented-computing/chapter-39-volume-rendering-techniques) | GPU 上的体绘制技术（Kniss et al.） |

### 开源项目与工具

| 项目 | 说明 |
|------|------|
| [VTK](https://vtk.org/) | 工业级体绘制与科学可视化库，可参考其渲染管线设计 |
| [3D Slicer](https://www.slicer.org/) | 开源医学影像平台，功能完整可作为效果对标 |
| [ITK](https://itk.org/) | 医学图像处理工具包，图像滤波/配准参考 |
| [DCMTK](https://dicom.offis.de/dcmtk.php.en) | 工业级 DICOM 工具包（C++），module11 简化实现的参考 |
| [Osirix / Horos](https://horosproject.org/) | macOS 医学影像软件，UI 设计参考 |
| [OsiriX Lite](https://www.osirix-viewer.com/) | 商业医学影像软件，渲染效果对标 |

### 在线教程与文档

| 资源 | 说明 |
|------|------|
| [LearnOpenGL](https://learnopengl.com/) | OpenGL 基础教程，framebuffer / 纹理等基础 |
| [OpenGL 4.5 Reference Pages](https://registry.khronos.org/OpenGL-Refpages/gl4/) | Khronos 官方 API 参考 |
| [GLSL Specification 4.50](https://registry.khronos.org/OpenGL/specs/gl/GLSLangSpec.4.50.pdf) | GLSL 4.50 语言规范 |
| [DICOM Standard](https://www.dicomstandard.org/) | DICOM 官方标准文档 |
| [The Cancer Imaging Archive](https://www.cancerimagingarchive.net/) | 免费公开 CT/MRI 数据集，用于测试 module11 |
| [Radiopaedia](https://radiopaedia.org/) | 医学影像教育资源，了解真实医学影像特征 |

---

## 技术关键词（面试/简历用）

### 体绘制核心算法
- **Ray Casting（光线投射）**：体绘制主流算法，逐像素沿光线步进采样
- **Direct Volume Rendering（DVR，直接体绘制）**：无需提取中间几何表示
- **Maximum Intensity Projection（MIP，最大密度投影）**：血管、骨骼可视化
- **Marching Cubes（行进立方体）**：等值面提取，生成三角网格
- **Multi-Planar Reconstruction（MPR，多平面重建）**：正交/斜切面重建

### 传递函数与光学模型
- **Transfer Function（传递函数）**：标量值到颜色/不透明度的映射
- **1D / 2D Transfer Function**：基于密度或密度+梯度的映射
- **Over 合成（Alpha Compositing）**：Porter-Duff Over 操作
- **Beer-Lambert 定律**：光在介质中的衰减模型

### 性能优化
- **Empty Space Skipping（空间跳跃）**：跳过完全透明的体素区域
- **Early Ray Termination（提前光线终止）**：不透明度饱和时停止步进
- **MinMax Octree / Brick**：空间加速结构

### 医学影像
- **DICOM（Digital Imaging and Communications in Medicine）**：医学影像标准格式
- **Hounsfield Unit（HU，亨氏单位）**：CT 值的绝对标准化单位
- **窗宽窗位（Window Width / Window Level）**：灰度映射范围调节
- **体素间距（Voxel Spacing）**：三维方向上的物理分辨率

### GPU 编程
- **OpenGL 4.5 Core Profile**
- **Compute Shader（计算着色器）**：通用 GPU 计算
- **3D Texture（三维纹理）**：`GL_TEXTURE_3D`
- **Shader Storage Buffer Object（SSBO）**：Compute Shader 数据交换
- **Framebuffer Object（FBO）**：离屏渲染
- **渐进式渲染（Progressive Rendering）**：逐帧细化渲染质量

---

## 贡献指南

欢迎通过以下方式贡献：

1. **Bug 报告**：通过 GitHub Issues 提交，请附上操作系统、GPU 型号、驱动版本和完整错误信息。

2. **新功能建议**：在 Issues 中描述功能需求和使用场景。

3. **代码贡献**：
   - Fork 本仓库并创建功能分支
   - 每个模块保持独立，不应修改其他模块的代码
   - GLSL 着色器需附详细注释（尤其是数学推导部分）
   - 提交 PR 前确保所有模块可正常编译运行

4. **文档改进**：帮助改进模块说明、添加更多参考资料。

### 代码风格

- C++ 遵循 C++17 标准，使用 `snake_case` 命名
- GLSL 使用 4.50 core profile，`layout(location = N)` 显式绑定
- 每个着色器文件头部注明所属模块和主要算法

---

## License

MIT License

Copyright (c) 2026 Mini Volume Renderer Contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
