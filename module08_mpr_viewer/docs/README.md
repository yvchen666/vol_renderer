# Module 08 — MPR 多平面重建查看器

## 概述

多平面重建（Multi-Planar Reconstruction，MPR）是医学影像诊断工作站最基础、最重要的功能之一。任何临床级 CT/MRI 查看软件——无论是 OsiriX、Horos、3D Slicer 还是飞利浦、西门子的专业工作站——都以 MPR 作为核心交互界面。

本模块实现完整的四视口 MPR 查看器：
- 左上：轴向切面（Axial）
- 右上：MIP 三维纵览（3-D Overview）
- 左下：冠状切面（Coronal）
- 右下：矢状切面（Sagittal）

每个 2D 视图显示彩色交叉线，指示其他两个视图的切片位置。ImGui 控制切片位置和窗宽窗位（Window/Level）。

---

## 目录

1. [MPR 定义与医学应用](#mpr-定义与医学应用)
2. [三个解剖平面](#三个解剖平面)
3. [斜切面（Oblique MPR）](#斜切面oblique-mpr)
4. [窗宽窗位（Window/Level）](#窗宽窗位windowlevel)
5. [CT 窗口预设](#ct-窗口预设)
6. [四视口布局实现](#四视口布局实现)
7. [切片着色器原理](#切片着色器原理)
8. [交叉线坐标变换](#交叉线坐标变换)
9. [四视口布局图](#四视口布局图)
10. [代码结构](#代码结构)
11. [3-D 纵览（MIP）](#3-d-纵览mip)
12. [扩展：曲面 MPR（CPR）](#扩展曲面-mprcpr)
13. [练习题](#练习题)
14. [参考文献](#参考文献)

---

## MPR 定义与医学应用

MPR 是一种从三维体数据中提取任意平面二维切片的技术。CT 和 MRI 扫描以体素（三维像素）堆栈的形式存储数据，MPR 允许医生在任意平面上查看这些数据，就像用手术刀在虚拟人体上"切"出横截面。

### 诊断价值

- **CT 腹部检查**：轴向切面看肿瘤，冠状切面看器官形态，矢状切面看脊椎排列
- **脊柱 MRI**：矢状切面是主要诊断视图（椎间盘突出方向、神经根受压）
- **心脏 CT**：短轴（垂直于心轴）、长轴切面评估心肌厚度
- **血管造影**：沿血管走行方向做斜切 MPR，展开血管腔

### 历史背景

MPR 技术随 CT 扫描仪的多层探测器发展而成熟：
- 1980s：单层 CT，只能看轴向层面，冠/矢状重建质量差（各向异性）
- 1998：16 排 CT 出现，层厚可达 0.5mm，各向同性数据使高质量 MPR 成为常规
- 2000s：64 排、256 排 CT，冠/矢状 MPR 质量接近原始轴向切面

---

## 三个解剖平面

### 轴向平面（Axial / Transverse）

```
     Superior
         ↑
Left ────┼──── Right
         ↓
     Inferior
(从脚往头看，即从 Inferior → Superior 方向)
```

- **切割方向**：水平切割，将身体分为上下两部分
- **Z 轴**：头脚方向（Superior-Inferior）
- **临床术语**：横断面
- **CT 扫描**：原始采集方向通常即为轴向

### 冠状平面（Coronal / Frontal）

```
     Superior
         ↑
Left ────┼──── Right
         ↓
     Inferior
(从正面看，前→后方向)
```

- **切割方向**：将身体分为前后两部分
- **Y 轴**：前后方向（Anterior-Posterior）
- **临床应用**：肾脏大小评估、髋关节发育不良

### 矢状平面（Sagittal）

```
     Superior
         ↑
Ant ─────┼──── Post
         ↓
     Inferior
(从侧面看，左→右方向)
```

- **切割方向**：将身体分为左右两部分
- **X 轴**：左右方向（Left-Right）
- **正中矢状面**：通过脊椎中心的矢状面
- **临床应用**：脊椎、大脑中线结构

---

## 斜切面（Oblique MPR）

标准三平面之外，还可以提取任意方向的切面：

### 定义方式

1. **旋转角度法**：在标准平面基础上绕某轴旋转
2. **三点定面法**：用户在三维空间中指定三个点，定义一个平面
3. **法向量法**：直接给出平面法线方向 `n` 和原点位置

### 变换矩阵

对于法线为 `n`、中心为 `c`、上方向为 `up` 的斜切面：

```cpp
glm::vec3 n = glm::normalize(normal);
glm::vec3 u = glm::normalize(glm::cross(up, n));
glm::vec3 v = glm::cross(n, u);

// 切片坐标系的基向量
glm::mat4 sliceMat = glm::mat4(
    glm::vec4(u * 0.5f, 0),
    glm::vec4(v * 0.5f, 0),
    glm::vec4(n, 0),
    glm::vec4(c + 0.5f, 1)
);
```

### 曲面 MPR（Curved Planar Reformation，CPR）

沿曲线展开，常用于血管造影：将血管中心线所经过的一系列斜切面"展平"成一张二维图像，使弯曲血管在单一图像中完全可见。

---

## 窗宽窗位（Window/Level）

CT 图像的原始数据以 Hounsfield Unit（HU）存储，范围通常 -1024 ~ +3071。人眼只能分辨约 256 级灰度，而 HU 范围远大于此，因此需要窗宽窗位映射。

### 映射公式

```
output = clamp( (HU - (WC - WW/2)) / WW, 0, 1 )
```

或等价地：

```
float lo = windowCenter - windowWidth * 0.5;
float hi = windowCenter + windowWidth * 0.5;
float mapped = clamp((raw - lo) / (hi - lo), 0.0, 1.0);
```

- **窗宽（Window Width，WW）**：映射范围宽度；越大 → 对比度越低，细节范围越广
- **窗位（Window Center/Level，WC/WL）**：映射中心值；控制显示哪个密度范围

### 直觉理解

把 HU 轴想象成一把尺子：
```
HU:  -1000  -500    0   +500  +1000  +1500
      |─────|──────|─────|──────|──────|
      空气   脂肪  软组织  骨骼   致密骨

窗位=+40, 窗宽=400 → 映射范围 [-160, +240] 覆盖软组织
窗位=+600, 窗宽=1500 → 映射范围 [-150, +1350] 覆盖骨骼
```

---

## CT 窗口预设

临床常用的标准预设：

| 预设名称 | 窗位 (WC) | 窗宽 (WW) | 适用场景 |
|----------|-----------|-----------|----------|
| 软组织   | +40 HU    | 400 HU    | 腹部器官、肌肉 |
| 肺窗     | -600 HU   | 1500 HU   | 肺实质、气道 |
| 骨窗     | +400 HU   | 1500 HU   | 骨骼、钙化 |
| 脑窗     | +35 HU    | 80 HU     | 脑实质、出血 |
| 纵隔窗   | +40 HU    | 350 HU    | 心脏、大血管 |
| 肝窗     | +60 HU    | 160 HU    | 肝脏病变 |

本模块将 HU 值归一化为 [0,1]，对应的窗宽窗位也在 [0,1] 范围内操作。

---

## 四视口布局实现

### glViewport 坐标系统

OpenGL 视口坐标以**窗口左下角**为原点，向右为 +X，向上为 +Y（与屏幕坐标系 Y 轴相反）。

```cpp
glViewport(x, y, width, height);
// x, y: 视口左下角在窗口中的像素坐标
// width, height: 视口尺寸（像素）
```

### 四视口坐标计算

```cpp
int fbW, fbH;
glfwGetFramebufferSize(window, &fbW, &fbH);
int hW = fbW / 2;
int hH = fbH / 2;

// 注意：OpenGL Y 轴向上，所以"上方"视口的 y 坐标更大
glViewport(0,   hH,  hW,      hH);     // 左上：Axial
glViewport(hW,  hH,  fbW-hW,  hH);     // 右上：3-D DVR
glViewport(0,   0,   hW,      hH);     // 左下：Coronal
glViewport(hW,  0,   fbW-hW,  hH);     // 右下：Sagittal
```

### 关键要点

1. 每次调用 `glViewport` 后，所有后续的绘制调用只影响该视口区域
2. 深度缓冲和颜色缓冲的清除（`glClear`）作用于整个帧缓冲，应在视口循环前调用
3. ImGui 的渲染需要在恢复全视口（`glViewport(0,0,fbW,fbH)`）后进行

---

## 切片着色器原理

### 顶点着色器

```glsl
// 输入：clip-space 单位四边形顶点 [-1,1]^2
// 输出：三维纹理坐标 vTexCoord

vec4 tc = uSliceMat * vec4(aPos, 0.0, 1.0);
vTexCoord = tc.xyz;
```

`uSliceMat` 是一个 4×4 矩阵，将 2D 屏幕坐标映射到三维体纹理坐标：

**轴向（Axial）切片矩阵**：
```
[ 0.5  0    0    0.5 ]   x_tex = 0.5 * clipX + 0.5
[ 0    0.5  0    0.5 ] × y_tex = 0.5 * clipY + 0.5
[ 0    0    0    sz  ]   z_tex = slicePos
[ 0    0    0    1   ]
```

### 片元着色器

```glsl
float raw = texture(uVolume, vTexCoord).r;
float lo = uWCenter - uWWidth * 0.5;
float hi = uWCenter + uWWidth * 0.5;
float mapped = clamp((raw - lo) / (hi - lo), 0.0, 1.0);
fragColor = vec4(vec3(mapped), 1.0);
```

**越界处理**：当纹理坐标超出 [0,1] 时显示黑色（通过 `GL_CLAMP_TO_BORDER` 或 shader 判断实现）。

---

## 交叉线坐标变换

每个 2D 视图中显示另外两个视图的切片位置线。

### 坐标映射

切片位置 `slicePos` 在 [0,1] 范围内，需要映射到 NDC（归一化设备坐标）[-1,1]：

```
NDC = slicePos * 2.0 - 1.0
```

例如：
- `slicePos = 0.5` → NDC = 0.0（中心线）
- `slicePos = 0.25` → NDC = -0.5（左/下四分之一）
- `slicePos = 0.75` → NDC = 0.5（右/上四分之一）

### 线段端点

交叉线贯穿整个视口，端点固定为视口边界：
- 水平线：从 (-1, h_ndc) 到 (1, h_ndc)
- 垂直线：从 (v_ndc, -1) 到 (v_ndc, 1)

### 颜色约定

```
Axial 视图    → 黄色交叉线
Coronal 视图  → 绿色交叉线
Sagittal 视图 → 蓝色交叉线
```

在某视图中显示的交叉线颜色对应**那条线所代表的视图的颜色**，帮助用户建立三个视图之间的空间关联。

---

## 四视口布局图

```mermaid
graph TB
    subgraph 屏幕布局
        direction LR
        A["左上\nAxial 轴向\n(Z 方向切片)\n黄×线=轴向深度"]
        B["右上\n3-D MIP\n(沿 Z 轴最大强度投影)\n快速三维纵览"]
        C["左下\nCoronal 冠状\n(Y 方向切片)\n显示左右+头脚"]
        D["右下\nSagittal 矢状\n(X 方向切片)\n显示前后+头脚"]
    end

    subgraph 交叉线规则
        E["Axial 视图中:\n  绿色竖线 = Coronal slicePos\n  蓝色横线 = Sagittal slicePos"]
        F["Coronal 视图中:\n  黄色横线 = Axial slicePos\n  蓝色竖线 = Sagittal slicePos"]
        G["Sagittal 视图中:\n  黄色横线 = Axial slicePos\n  绿色竖线 = Coronal slicePos"]
    end
```

---

## 代码结构

```
module08_mpr_viewer/
├── CMakeLists.txt
├── README.md
├── include/
│   └── mpr.h           # MPRView 结构体定义
├── src/
│   └── main.cpp        # 完整实现：窗口、视口、渲染、UI
└── shaders/
    ├── slice2d.vert     # 切片四边形顶点着色器
    ├── slice2d.frag     # 切片片元着色器（W/L 映射）
    ├── dvr_simple.frag  # 3-D MIP 片元着色器
    ├── crosshair.vert   # 交叉线顶点着色器（直通）
    └── crosshair.frag   # 交叉线片元着色器（单色）
```

### MPRView::sliceTransform() 矩阵设计

```cpp
// Axial: 映射 clip(x,y) → tex(x, y, slicePos)
return glm::mat4(
    0.5, 0,   0,    0,     // col0
    0,   0.5, 0,    0,     // col1
    0,   0,   0,    0,     // col2 (unused)
    0.5, 0.5, sp,   1      // col3: translation
);
```

注意 GLM 是列主序（column-major），上面每行对应一列：
- 第 0 列：clip.x × 0.5 → tex.x 的贡献
- 第 1 列：clip.y × 0.5 → tex.y 的贡献
- 第 3 列：tex 的偏移（中心化 + slice 深度）

---

## 3-D 纵览（MIP）

右上视口显示沿 Z 轴的最大强度投影（Maximum Intensity Projection）：

```glsl
float maxVal = 0.0;
for (int i = 0; i < 64; ++i) {
    float z = (float(i) + 0.5) / 64.0;
    float v = texture(uVolume, vec3(uv, z)).r;
    maxVal = max(maxVal, v);
}
```

MIP 的优点：直观展示体数据的整体结构，高密度结构（如骨骼、对比剂强化血管）始终可见。

MIP 的缺点：深度信息丢失，前后物体叠加在一起难以区分。这也是为什么需要三个正交 2D 视图配合使用。

---

## 扩展：曲面 MPR（CPR）

CPR（Curved Planar Reformation）是高级 MPR 变体，沿血管或骨骼等弯曲结构展开切面：

1. **中心线提取**：从三维分割结果中提取感兴趣结构的骨架/中心线
2. **逐点切面**：沿中心线每个点，提取垂直于中心线的切面
3. **展平**：将所有切面并排排列，形成一张"拉直"的二维图像

CPR 极大简化了主动脉、冠状动脉等弯曲血管的评估，是 CT 血管成像（CTA）的标准处理流程。

---

## 练习题

### 练习 1：鼠标点击同步切片

实现鼠标点击 2D 视图时，其他两个视图自动更新切片位置：
- 在 Axial 视图点击 (x, y) → 更新 Sagittal.slicePos = x, Coronal.slicePos = y
- 需要将屏幕像素坐标 → 视口 NDC → 体素空间 [0,1]

```cpp
// 视口像素坐标 → [0,1] 归一化
float nx = (mouseX - viewportX) / viewportW;
float ny = (mouseY - viewportY) / viewportH;
// 上下翻转（OpenGL Y轴向上，屏幕Y轴向下）
ny = 1.0f - ny;
```

### 练习 2：添加 CT 窗口预设按钮

在 ImGui 面板中添加预设按钮：软组织 / 骨窗 / 肺窗 / 脑窗。
每个按钮点击时更新 `wCenter` 和 `wWidth`。注意本模块体数据已归一化，需要对应调整预设值。

### 练习 3：斜切面实现

添加第五个视口或覆盖模式，显示用户自定义角度的斜切面：
- 两个 ImGui 角度滑条：绕 X 轴旋转、绕 Z 轴旋转
- 修改 `sliceTransform()` 用旋转矩阵生成任意切面
- 提示：`glm::rotate(glm::mat4(1.f), angle, axis)`

### 练习 4：切片位置标尺显示

在每个 2D 视图的边缘绘制位置标尺（用 ImGui DrawList 或 OpenGL 线段）：
- 标注当前切片在总深度中的位置（如 "32/64"）
- 显示该切片对应的 HU 值范围
- 参考 OsiriX 或 3D Slicer 的标注风格

---

## 性能优化

### 优化一：仅重绘脏视口

当用户只移动 Axial 切片滑条时，只需重绘 Axial 视口和包含该切片交叉线的其他视口，而无需重绘 3-D DVR 视口（计算量最大）。

实现方式：为每个视口维护一个 `dirty` 标志，仅在标志为 true 时重绘。由于现代 GPU 的片元吞吐量很高，对于 64³ 体数据这个优化的效果有限，但对于 512³ 或更大数据集可节省约 50% GPU 时间。

### 优化二：预计算切片纹理

对于离线或交互不频繁的场景，可以预先将所有切片渲染为 2D 纹理，然后只显示对应纹理。这将切片显示从「3D 纹理采样」变为「2D 纹理显示」，但需要额外内存存储所有切片。

### 优化三：多分辨率 LOD

在用户快速拖拽切片时，使用低分辨率体数据（如 32³）快速响应，停止拖拽后切换为全分辨率。使用 OpenGL 3D mipmap：
```cpp
glTextureStorage3D(tex, numMipLevels, GL_R32F, W, H, D);
glGenerateTextureMipmap(tex);
// 绘制时指定 LOD 级别
glUniform1f(glGetUniformLocation(prog, "uLOD"), dragActive ? 2.0 : 0.0);
// 着色器中: textureLod(uVolume, tc, uLOD)
```

---

## DICOM 与真实医学数据

本模块使用合成高斯体数据演示 MPR 功能。在真实医学应用中，数据来自 DICOM 文件集：

### DICOM 数据加载流程

```
DICOM 序列目录
    → 按 InstanceNumber 排序
    → 读取每张切片的像素数据（通常 512×512 int16）
    → 乘以 RescaleSlope，加 RescaleIntercept（得到 HU 值）
    → 重采样到各向同性体素（如统一为 0.5mm³）
    → 归一化到 [0,1]（HU 范围 [-1024, +3071]）
    → 上传为 3D 纹理
```

各向异性体素（如层厚 5mm，像素间距 0.5mm×0.5mm）在冠状和矢状切面上会产生**阶梯状**伪影。重采样（trilinear 或 Lanczos 插值）可以改善但不能完全消除。

### HU 值到归一化值的映射

```cpp
// DICOM 元数据
float slope     = dicom.RescaleSlope;       // 通常为 1.0
float intercept = dicom.RescaleIntercept;   // 通常为 -1024

// 读取原始像素（int16）→ HU
float hu = (float)rawPixel * slope + intercept;

// HU → [0,1]（覆盖 [-1024, +3071] 全范围）
const float HU_MIN = -1024.f, HU_MAX = 3071.f;
float normalized = (hu - HU_MIN) / (HU_MAX - HU_MIN);
```

详见 Module 11（DICOM Loader）。

---

## 参考文献

1. Robb, R.A. (2000). *Biomedical Imaging, Visualization, and Analysis*. Wiley-Liss.
2. Drebin, R.A., Carpenter, L., & Hanrahan, P. (1988). "Volume Rendering." *SIGGRAPH '88*, 65-74.
3. Prokop, M. & Galanski, M. (2003). *Spiral and Multislice Computed Tomography of the Body*. Thieme.
4. Preim, B. & Botha, C.P. (2013). *Visual Computing for Medicine*. 2nd Ed. Morgan Kaufmann.
5. Haidekker, M.A. (2013). *Medical Imaging Technology*. Springer.
6. Nema (2023). *DICOM Standard, Part 3: Information Object Definitions*. https://www.dicomstandard.org/

---

*Module 08 完。下一模块：Module 09 — 交互式传递函数编辑器*

---

## 6. 实现架构

### 6.1 文件结构

```
module08_mpr_viewer/
├── CMakeLists.txt
├── include/
│   └── mpr.h           # MPRView 结构体（sliceTransform, crosshairColor）
├── shaders/
│   ├── slice2d.vert    # 2D 切片顶点着色器（uSliceMat 矩阵驱动）
│   ├── slice2d.frag    # 切片片段着色器（Window/Level映射）
│   ├── dvr_simple.frag # 3D DVR 纵览（右上角视口）
│   ├── crosshair.vert  # 交叉线顶点着色器
│   └── crosshair.frag  # 交叉线片段着色器（单色）
├── src/
│   └── main.cpp        # 四视口布局、ImGui控制、交叉线渲染
└── docs/
    └── README.md
```

### 6.2 MPRView 结构体

```cpp
struct MPRView {
    enum class Plane { Axial, Coronal, Sagittal };

    Plane plane        = Plane::Axial;
    float slicePos     = 0.5f;    // 切片位置 [0,1]
    float windowCenter = 0.5f;    // 窗位（归一化）
    float windowWidth  = 1.0f;    // 窗宽（归一化）

    glm::mat4 sliceTransform() const;  // 生成切片矩阵
    glm::vec3 crosshairColor() const;  // 颜色编码约定
};
```

### 6.3 切片矩阵完整推导

`sliceTransform()` 矩阵将 clip 坐标 `[-1,1]²` 映射到体纹理坐标 `[0,1]³`：

**轴位（Axial，XY平面，Z固定）**：

```
clip(x,y) → tex(0.5+x*0.5, 0.5+y*0.5, slicePos)
```

矩阵（列主序，col0=X映射, col1=Y映射, col3=平移/偏移）：
```
| 0.5   0     0   0.5      |
| 0     0.5   0   0.5      |
| 0     0     0   slicePos |
| 0     0     0   1        |
```

**冠状位（Coronal，XZ平面，Y固定）**：

```
clip(x,y) → tex(0.5+x*0.5, slicePos, 0.5+y*0.5)
```

**矢状位（Sagittal，YZ平面，X固定）**：

```
clip(x,y) → tex(slicePos, 0.5+x*0.5, 0.5+y*0.5)
```

---

## 7. 关键代码解析

### 7.1 Window/Level 着色器

```glsl
// slice2d.frag
uniform float uWCenter;  // 窗位（归一化 [0,1]）
uniform float uWWidth;   // 窗宽（归一化 [0,1]，范围可>1）

float applyWindowLevel(float raw) {
    float lo = uWCenter - uWWidth * 0.5;
    float hi = uWCenter + uWWidth * 0.5;
    return clamp((raw - lo) / (hi - lo), 0.0, 1.0);
}

void main() {
    float raw    = texture(uVolume, vTexCoord).r;
    float mapped = applyWindowLevel(raw);
    fragColor = vec4(vec3(mapped), 1.0);  // 灰度输出
}
```

### 7.2 四视口渲染循环

```cpp
// main.cpp 四视口渲染
int hW = fbW/2, hH = fbH/2;

// 左上：轴位（Axial）
glViewport(0, hH, hW, hH);
drawSlice(axial);
drawCrosshairs(/* coronal.slicePos 水平线, sagittal.slicePos 竖线 */);

// 右上：3D DVR
glViewport(hW, hH, fbW-hW, hH);
drawDVR();

// 左下：冠状位（Coronal）
glViewport(0, 0, hW, hH);
drawSlice(coronal);
drawCrosshairs(/* axial.slicePos 水平线, sagittal.slicePos 竖线 */);

// 右下：矢状位（Sagittal）
glViewport(hW, 0, fbW-hW, hH);
drawSlice(sagittal);
drawCrosshairs(/* axial.slicePos 水平线, coronal.slicePos 竖线 */);

// 恢复全视口用于 ImGui
glViewport(0, 0, fbW, fbH);
ImGui::Render();
```

### 7.3 交叉线 NDC 坐标映射

```cpp
// 切片位置 [0,1] 转 NDC [-1,1]
float hy = coronal.slicePos * 2.0f - 1.0f;  // 水平线 Y 坐标
float vx = sagittal.slicePos * 2.0f - 1.0f;  // 竖线 X 坐标

// 水平线（跨越整个视口宽度）
drawLine(-1.0f, hy, 1.0f, hy);

// 竖线（跨越整个视口高度）
drawLine(vx, -1.0f, vx, 1.0f);
```

---

## 8. 调用时序图

```mermaid
sequenceDiagram
    participant User as 用户
    participant Main as main.cpp
    participant ImGui as ImGui
    participant GL as OpenGL

    Main->>GL: 生成体数据，上传 GL_R32F 3D 纹理
    Main->>Main: 初始化四个 MPRView（Axial/Coronal/Sagittal + DVR）

    loop 每帧
        Main->>Main: glfwPollEvents()
        Main->>ImGui: NewFrame()
        User->>ImGui: 拖动切片滑条
        ImGui->>Main: axial.slicePos 更新
        Main->>ImGui: Render()

        Note over Main,GL: 视口0：左上 Axial
        Main->>GL: glViewport(0, hH, hW, hH)
        Main->>GL: glUseProgram(sliceProg)
        Main->>GL: glUniformMatrix4fv(uSliceMat, axial.sliceTransform())
        Main->>GL: glUniform1f(uWCenter, wCenter)
        Main->>GL: glDrawArrays(quad)
        Main->>GL: 绘制交叉线（coronal Y 水平线 + sagittal X 竖线）

        Note over Main,GL: 视口1：右上 3D DVR
        Main->>GL: glViewport(hW, hH, hW, hH)
        Main->>GL: glDrawArrays(quad) [dvr_simple.frag]

        Note over Main,GL: 视口2：左下 Coronal
        Main->>GL: glViewport(0, 0, hW, hH)
        Main->>GL: glUniformMatrix4fv(uSliceMat, coronal.sliceTransform())
        Main->>GL: glDrawArrays(quad)
        Main->>GL: 绘制交叉线（axial Y + sagittal X）

        Note over Main,GL: 视口3：右下 Sagittal
        Main->>GL: glViewport(hW, 0, hW, hH)
        Main->>GL: glDrawArrays(quad)
        Main->>GL: 绘制交叉线

        Main->>GL: glViewport(0, 0, fbW, fbH)
        Main->>GL: ImGui_ImplOpenGL3_RenderDrawData()
        Main->>GL: glfwSwapBuffers()
    end
```

---

## 9. 常用 CT 窗口预设表

| 窗口名称 | 窗位 (Center HU) | 窗宽 (Width HU) | 归一化 Center | 归一化 Width | 适用组织 |
|----------|-----------------|-----------------|--------------|--------------|----------|
| 肺窗 | -600 | 1500 | 0.105 | 0.375 | 肺实质、支气管 |
| 纵隔窗 | 40 | 400 | 0.285 | 0.100 | 心脏、血管、软组织 |
| 骨窗 | 400 | 1800 | 0.350 | 0.450 | 骨骼、骨皮质 |
| 腹窗 | 50 | 350 | 0.263 | 0.088 | 腹腔脏器 |
| 脑窗 | 40 | 80 | 0.260 | 0.020 | 脑灰质、脑白质 |
| 血管窗 | 300 | 800 | 0.325 | 0.200 | CTA 血管 |

注：归一化值基于 HU 范围 [-1024, 3072]（总范围 4096）。
公式：`normalized = (HU + 1024) / 4096`

---

## 10. 常见坑

**坑1：矩阵列主序混乱**

症状：切片方向全部错误（轴位显示矢状位内容）。原因：`glm::mat4` 是列主序，构造时参数顺序是"按列填入"而不是"按行填入"，容易混淆。
修复：理解 `glm::mat4(c0, c1, c2, c3)` 中每个参数是一列，仔细验证每列的含义。

**坑2：视口坐标原点在左下角**

症状：视口顺序颠倒（上面的视口出现在窗口下方）。原因：OpenGL 坐标原点在左下，`glViewport(x, y, w, h)` 中 y=0 是窗口底部。
修复：`glViewport(0, hH, hW, hH)` 才是上半部分，`glViewport(0, 0, hW, hH)` 才是下半部分。

**坑3：交叉线坐标映射错误**

症状：拖动轴位切片时，冠状位和矢状位中的交叉线位置不同步。原因：交叉线表示的是"另外两个视图的切片位置"，需要正确映射：轴位中的水平交叉线代表冠状位的 slicePos，竖线代表矢状位的 slicePos。
修复：认真梳理三个平面的相互关系，绘制交叉示意图辅助理解。

**坑4：Window/Level 范围溢出**

症状：窗宽设为 0 时除零崩溃，或窗位/窗宽超出 [0,1] 范围时切片全黑/全白。原因：ImGui 滑条允许将窗宽设到 0，`(raw-lo)/(hi-lo)` 出现除零。
修复：`uWWidth` 最小值限制为 0.01，并在 GLSL 中用 `clamp` 处理极端值。

**坑5：imGui 窗口遮挡部分视口**

症状：ImGui 控制面板覆盖了部分 DVR 视口内容。原因：ImGui 默认浮动在所有视口上方，位置可能重叠。
修复：固定 ImGui 窗口位置（`ImGui::SetNextWindowPos`），或使用 ImGui Docking 布局。

**坑6：多视口 ImGui 窗口交互问题**

症状：鼠标在某个视口点击时，ImGui 也响应了点击。原因：未检查 `ImGui::GetIO().WantCaptureMouse`。
修复：在自定义鼠标回调中加入 `if (ImGui::GetIO().WantCaptureMouse) return;`。

**坑7：DVR 视口的相机姿态需要独立维护**

症状：旋转 DVR 视口时影响了 MPR 切片方向。原因：共享了一个全局 OrbitCamera，而 MPR 不应受相机影响。
修复：DVR 视口用独立的 `OrbitCamera g_dvrCamera`，MPR 切片矩阵与相机无关。

**坑8：切片边界外区域的处理**

症状：切片边缘出现拉伸或错误颜色，而不是黑色边框。原因：体纹理的 Wrap 模式为 `GL_REPEAT`，导致边界外坐标被重复。
修复：将体纹理的 Wrap 模式设为 `GL_CLAMP_TO_BORDER`，并设置边界颜色为黑色（默认）。

---

## 11. 练习题

### 练习 1：真实 CT 窗口预设

在 ImGui 中添加预设下拉菜单，选择预设后自动设置 wCenter 和 wWidth：

```cpp
const char* presets[] = {"肺窗", "骨窗", "纵隔窗", "脑窗"};
static int preset = 0;
if (ImGui::Combo("CT 预设", &preset, presets, 4)) {
    switch(preset) {
        case 0: wCenter=0.105f; wWidth=0.375f; break;  // 肺窗
        case 1: wCenter=0.350f; wWidth=0.450f; break;  // 骨窗
        // ...
    }
}
```

### 练习 2：同步交叉线点击跳转

在 MPR 视图中实现"点击跳转"：鼠标在轴位视图中点击某点，自动将冠状位和矢状位的切片跳转到对应位置：
1. 将鼠标屏幕坐标转换到 NDC
2. 将 NDC 转换到纹理坐标（通过 sliceTransform 逆矩阵）
3. 提取对应的 x/y/z 分量，更新其他两个视图的 slicePos

### 练习 3：测量工具

在轴位视图中添加距离测量功能：
- 左键点击放置第一个测量点
- 拖动到第二点后显示像素距离和毫米距离（需要知道体素间距）
- 在视图中绘制测量线段（ImDrawList::AddLine）

### 练习 4：伪彩色映射

当前切片只显示灰度。添加伪彩色（热图/冷暖色/彩虹）选项：
- 创建一个 256×1 的 RGBA8 纹理作为颜色映射表
- 在 slice2d.frag 中查询该纹理：`fragColor = texture(uColormap, vec2(mapped, 0.5))`
- 在 ImGui 中切换不同颜色方案

### 练习 5：斜切面（Oblique Slicing）

MPR 的进阶版本：支持任意倾斜的切面。
- 用户可以旋转切面法向量（ImGui 拖动 gizmo）
- 切片矩阵中 col0/col1 不再是标准轴，而是旋转后的切平面基向量
- 计算两个相互垂直的切平面内向量（法线的切空间基）

---

## 12. 延伸阅读

| 资料 | 说明 |
|------|------|
| DICOM PS 3.3 §C.7.6.3 | 图像平面模块，Image Position/Orientation 标签定义 |
| Rasband W. *Image J* | 开源医学图像处理，MPR 实现参考 |
| 3D Slicer 文档 | 开源 MPR 查看器，工业级实现参考 |
| OHIF Viewer | 基于 Web 的 DICOM MPR 查看器 |
| Fenster A. et al. (2001) *3D Ultrasound Imaging* | 三平面重建在超声中的应用 |
| Canny J. (1986) | 边缘检测，可用于 MPR 切片边缘增强 |

