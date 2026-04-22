# Mini Volume Renderer

> 从零实现医学体绘制引擎 —— OpenGL 4.5 + C++17 完整课程

---

## 项目简介

本项目是一个结构化的医学影像体绘制学习课程，从 3D 纹理基础出发，逐步实现工业级体绘制引擎所需的全部核心技术。最终目标是能够加载真实 CT/MRI 数据，并以接近商业医学影像软件（如 3D Slicer、Horos）的质量进行可视化。

**适合人群**：掌握 OpenGL 基础（顶点/片段着色器、纹理、FBO），希望进入医学影像/科学可视化领域的 C++ 开发者。

---

## 课程模块

| 模块 | 主题 | 核心技术 |
|------|------|---------|
| module01 | 3D 纹理与体数据基础 | GL_R32F 3D 纹理、切片可视化 |
| module02 | Ray Casting 光线投射 | 包围盒入射出射、步进采样 |
| module03 | 传递函数 | 密度→RGBA映射、Over 合成 |
| module04 | MIP 最大密度投影 | MaxIP/MinIP、分屏对比 |
| module05 | DVR 完整实现 | 体光照、Blinn-Phong |
| module06 | 梯度计算与着色 | Sobel 3D、预计算梯度体 |
| module07 | Marching Cubes | 等值面提取、edgeTable/triTable |
| module08 | MPR 多平面重建 | 三视图、窗宽窗位、交叉线 |
| module09 | 传递函数编辑器 | ImGui 控制点、密度直方图 |
| module10 | 加速优化 | Empty Space Skipping、Early Ray Termination |
| module11 | DICOM 加载 | 标签解析、HU 值、Shepp-Logan Phantom |
| module12 | Compute Shader | 工作组优化、渐进式渲染 |

---

## 系统架构

```
┌─────────────────────────────────────────────────────────────┐
│                     Vol Renderer 架构                         │
├──────────────┬──────────────┬──────────────┬────────────────┤
│  数据层       │   算法层      │   渲染层      │   UI 层        │
├──────────────┼──────────────┼──────────────┼────────────────┤
│ VolumeData   │ Ray Casting  │ Fragment     │ ImGui          │
│ (3D Texture) │ Transfer Fn  │ Shader Path  │ TF Editor      │
│ DicomLoader  │ Marching     │ Compute      │ MPR Controls   │
│ SheppLogan   │ Cubes        │ Shader Path  │ Camera Control │
│ GradientVol  │ MinMax Accel │ FBO/Blit     │ Debug Views    │
└──────────────┴──────────────┴──────────────┴────────────────┘
```

### 渲染管线（DVR 路径）

```mermaid
graph LR
    A[体数据\n3D Texture] --> B[Ray Casting\nFragment/Compute]
    C[传递函数\n1D TF Texture] --> B
    D[梯度体\nRGBA16F] --> B
    B --> E[Over 合成\nα 累积]
    E --> F[Tone Mapping\nACES]
    F --> G[屏幕输出]

    H[摄像机\nOrbitCamera] --> I[包围盒\nCube Mesh]
    I --> B
```

---

## 环境要求

| 依赖 | 版本 | 说明 |
|------|------|------|
| OpenGL | 4.5 Core | Mesa 20+ 或 NVIDIA 驱动 |
| CMake | 3.20+ | FetchContent 自动下载依赖 |
| GCC | 10+ | C++17 支持 |
| 网络 | - | 首次构建自动下载 GLFW/GLM/ImGui/stb |

---

## 快速开始

```bash
# 克隆项目
git clone <repo>
cd vol_renderer

# 构建（首次会下载依赖，需要网络）
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# 运行各模块
DISPLAY=:1 ./build/module01_volume_basics/module01_volume_basics
DISPLAY=:1 ./build/module02_ray_casting/module02_ray_casting
# ...
```

---

## 学习路径

```
基础阶段（module01-03）
    ├── 3D 纹理操作
    ├── Ray Casting 核心
    └── 传递函数

核心算法（module04-06）
    ├── MIP 投影
    ├── DVR + 体光照
    └── 梯度估计

进阶功能（module07-09）
    ├── Marching Cubes 网格重建
    ├── MPR 多平面重建
    └── 交互式 TF 编辑器

工业特性（module10-12）
    ├── 加速优化
    ├── DICOM 真实数据
    └── Compute Shader GPU 计算
```

---

## 参考资料

| 资料 | 说明 |
|------|------|
| [Real-Time Volume Graphics](https://www.real-time-volume-graphics.org/) | 体绘制经典教材（Engel 2006）|
| [VTK](https://vtk.org/) | 工业级体绘制库，可参考其架构 |
| [3D Slicer](https://www.slicer.org/) | 开源医学影像平台 |
| [ITK](https://itk.org/) | 医学图像处理工具包 |
| [DICOM Standard](https://www.dicomstandard.org/) | DICOM 官方标准文档 |
| [dcmtk](https://dicom.offis.de/dcmtk.php.en) | DICOM 工具包（工业级） |
| [LearnOpenGL](https://learnopengl.com/) | OpenGL 基础教程 |

---

## 技术关键词（面试/简历用）

- **体绘制**：Ray Casting、DVR、MIP、Marching Cubes、MPR
- **传递函数**：1D/2D TF、Over 合成、Beer-Lambert 定律
- **性能优化**：Empty Space Skipping、Early Ray Termination、Compute Shader
- **医学影像**：DICOM、Hounsfield Unit、窗宽窗位、体素间距
- **GPU 编程**：OpenGL 4.5、Compute Shader、3D Texture、SSBO

---

## License

MIT License
