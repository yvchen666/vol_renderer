# Module 01 — 3D 纹理与体数据基础

## 学习目标

完成本模块后，你将能够：

1. 理解 3D 纹理在 OpenGL 中的存储模型与坐标系
2. 用 DSA（Direct State Access）API 创建、上传、采样 `GL_R32F` 3D 纹理
3. 编写无需顶点缓冲的全屏四边形渲染管线（`gl_VertexID` 技巧）
4. 使用 ImGui 在运行时动态控制渲染参数
5. 建立"体素空间 → 纹理空间 → 世界空间"三层坐标系的直觉

---

## 1. 3D 纹理原理

### 1.1 什么是 3D 纹理

2D 纹理用两个坐标 (s, t) 索引一张图像；3D 纹理增加第三个坐标 r，索引一个**体积数据块**。
每个元素称为**体素（voxel，volumetric pixel）**，类似 2D 纹理中的像素。

```
3D 纹理逻辑布局（W=4, H=4, D=4）：

Depth=0    Depth=1    Depth=2    Depth=3
┌──┬──┐   ┌──┬──┐   ┌──┬──┐   ┌──┬──┐
│  │  │   │  │  │   │  │  │   │  │  │
├──┼──┤   ├──┼──┤   ├──┼──┤   ├──┼──┤
│  │  │   │  │  │   │  │  │   │  │  │
└──┴──┘   └──┴──┘   └──┴──┘   └──┴──┘
```

内存布局（row-major，与 2D 纹理一致）：
```
data[z * W * H + y * W + x]
```

### 1.2 GL_R32F 格式

| 内部格式 | 含义 | 每体素字节数 |
|---------|------|------------|
| `GL_R32F` | 32 位浮点，单通道 | 4 bytes |
| `GL_RGBA8` | 8 位×4 通道，归一化 | 4 bytes |
| `GL_R16F` | 16 位浮点，单通道 | 2 bytes |

医学体数据通常是单通道密度/衰减系数，因此 `GL_R32F` 最自然。
64³ 数据大小 = 64×64×64×4 = **1 MB**，非常轻量。

### 1.3 GL_LINEAR 三线性插值

当采样坐标落在两个体素之间时，OpenGL 在 X、Y、Z 三个轴上分别做线性插值：

```
双线性（XY平面）：

  P00 ──── P10
   │   P    │     P = lerp(lerp(P00,P10,fx), lerp(P01,P11,fx), fy)
  P01 ──── P11

三线性 = 前一层双线性结果 与 后一层双线性结果 再 lerp(fz)
```

`GL_LINEAR` 对 3D 纹理自动执行三线性插值，只需设置一次：
```cpp
glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
```

---

## 2. 坐标系说明

体渲染涉及三层坐标系，混淆它们是最常见的 bug 来源：

### 2.1 体素空间（Voxel Space）

- 整数坐标 `(ix, iy, iz)`，范围 `[0, W-1] × [0, H-1] × [0, D-1]`
- 这是数据在 CPU 内存中的原始索引
- 体素中心在整数坐标处

### 2.2 纹理空间（Texture Space / UVW）

- 浮点坐标 `(u, v, w)`，范围 `[0.0, 1.0]³`
- OpenGL 采样 3D 纹理用的坐标
- 体素中心 ix 对应 u = (ix + 0.5) / W

转换公式：
```
u = (ix + 0.5) / W
v = (iy + 0.5) / H
w = (iz + 0.5) / D
```

### 2.3 世界空间（World Space）

- 3D 场景中的物理位置，通常体的包围盒是 `[0, 1]³` 或 `[-0.5, 0.5]³`
- 通过模型矩阵变换到裁剪空间
- 本模块暂不涉及世界变换（2D 切片直接映射）

```
体素空间 ──(归一化)──▶ 纹理空间 ──(模型矩阵)──▶ 世界空间
  ix ∈ [0,W-1]          u ∈ [0,1]              x ∈ 任意
```

---

## 3. 数据流图

```mermaid
flowchart TD
    A[CPU: generateSphereDensity\n64×64×64 float 数组] -->|glTextureSubImage3D| B[GPU: GL_TEXTURE_3D\nGL_R32F 3D 纹理]
    B -->|绑定到单元 0| C[片段着色器\nsampler3D uVolume]
    D[ImGui: sliceZ 滑条] -->|uniform uSliceZ| C
    E[gl_VertexID → vTexCoord] --> C
    C -->|texture\(uVolume, vec3\(uv, sliceZ\)\)| F[密度 r]
    F -->|灰度映射| G[屏幕像素 fragColor]
```

---

## 4. 关键代码讲解

### 4.1 DSA 纹理创建（volume.h / upload()）

```cpp
// GL 4.5 DSA：不需要先 bind，直接用 texID 操作
glCreateTextures(GL_TEXTURE_3D, 1, &texID);

// 不可变存储：一次声明格式和尺寸，之后只能 SubImage 更新数据
// 参数：target, levels(mip), internalFormat, W, H, D
glTextureStorage3D(texID, 1, GL_R32F, w, h, d);

// 上传数据
// 参数：texID, mip, x, y, z, W, H, D, format, type, data
glTextureSubImage3D(texID, 0,
    0, 0, 0,        // 偏移
    w, h, d,        // 尺寸
    GL_RED, GL_FLOAT, data.data());
```

`glTextureStorage3D` vs `glTexImage3D`：
- Storage 版本声明后大小不可变，驱动可以做更好的内存对齐优化
- 这是 GL 4.5 推荐的方式

### 4.2 全屏四边形（slice.vert）

```glsl
const vec2 positions[6] = vec2[6](
    vec2(-1.0, -1.0),  // 第一个三角形
    vec2( 1.0, -1.0),
    vec2( 1.0,  1.0),
    vec2(-1.0, -1.0),  // 第二个三角形
    vec2( 1.0,  1.0),
    vec2(-1.0,  1.0)
);
```

优点：
- 零顶点缓冲，节省 CPU-GPU 传输开销
- 代码清晰，坐标硬编码在着色器中
- 适合后处理、全屏效果等场景

### 4.3 球体密度场生成

```cpp
glm::vec3 center(0.5f, 0.5f, 0.5f);
float invSize = 1.0f / static_cast<float>(size);

for (int z = 0; z < size; ++z)
for (int y = 0; y < size; ++y)
for (int x = 0; x < size; ++x)
{
    // 体素中心归一化坐标
    glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invSize;

    float dist = glm::length(pos - center);  // 到球心距离

    // 球半径 = 0.5（刚好填满 [0,1]³ 空间）
    // dist=0 → density=1（中心最密）
    // dist=0.5 → density=0（边界为0）
    float density = 1.0f - glm::clamp(dist / 0.5f, 0.0f, 1.0f);

    data[z * size * size + y * size + x] = density;
}
```

`+0.5f` 的作用：体素中心在整数坐标，若不加 0.5 则体素左下角在原点，球心会偏移半个体素。

### 4.4 片段着色器采样

```glsl
vec3 texCoord = vec3(vTexCoord.x, vTexCoord.y, uSliceZ);
float density = texture(uVolume, texCoord).r;
fragColor = vec4(vec3(density), 1.0);
```

- `vTexCoord` 是屏幕 UV [0,1]²，直接作为体纹理的 XY 坐标
- `uSliceZ` 是深度切片位置，由 ImGui 控制
- `.r` 取红色通道（GL_R32F 只有红色通道有数据）

### 4.5 ImGui 集成

```cpp
// 每帧三步：新帧 → 构建 UI → 渲染
ImGui_ImplOpenGL3_NewFrame();
ImGui_ImplGlfw_NewFrame();
ImGui::NewFrame();

ImGui::Begin("Volume Slice Controls");
ImGui::SliderFloat("Slice Z", &sliceZ, 0.0f, 1.0f, "%.3f");
ImGui::End();

ImGui::Render();
// ... 绘制体 ...
ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
```

ImGui 必须在主绘制之后、`SwapBuffers` 之前渲染，否则被遮挡。

---

## 5. 运行效果说明

程序启动后你会看到：
- 窗口中央显示 64³ 球体在 Z=0.5 切片处的截面 —— 一个圆形灰度渐变图
- 圆心最亮（密度=1），边缘渐变到黑色（密度=0）
- 拖动 ImGui 滑条改变 `Slice Z`：
  - Z=0.5：最大圆（赤道截面）
  - Z=0.1 或 Z=0.9：小圆（靠近极点）
  - Z=0.0 或 Z=1.0：接近点（边缘体素密度极低）
- 窗口标题实时显示 FPS

---

## 6. 常见问题排查

### 6.1 切片花屏 / 全黑

**原因**：着色器编译失败，程序回退到默认值（全黑或未定义）。

**排查**：
```cpp
// 检查编译日志（main.cpp 中 compileShader 已做）
glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
if (!ok) { /* 打印日志 */ }
```

常见 GLSL 错误：
- 忘记 `#version 450 core`
- `sampler3D` 写成 `sampler2D`
- uniform 名字拼写不一致

### 6.2 采样越界 / 边缘黑边

**原因**：纹理坐标超出 [0,1] 范围，寻址模式决定结果。

| 寻址模式 | 效果 |
|---------|------|
| `GL_CLAMP_TO_EDGE` | 边缘体素重复（推荐） |
| `GL_REPEAT` | 重复平铺（不适合体数据） |
| `GL_CLAMP_TO_BORDER` | 超出部分为边界色 |

本模块设置 `GL_CLAMP_TO_EDGE`，全屏四边形恰好覆盖 [0,1]，不会越界。

### 6.3 纹理显示横纹 / 错位

**原因**：数据上传时行对齐问题。

OpenGL 默认按 4 字节对齐读取像素行。对于 GL_R32F（每体素 4 字节），64 宽度恰好对齐，不会有问题。
若使用 GL_R8 等 1 字节格式且宽度不是 4 的倍数，需要：
```cpp
glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
```

### 6.4 ImGui 不显示

**原因**：初始化顺序错误或 GLSL 版本不匹配。

确保：
```cpp
// 在 glfwMakeContextCurrent 之后、gladLoadGL 之后
ImGui_ImplOpenGL3_Init("#version 450");  // 版本与着色器一致
```

### 6.5 着色器文件找不到

**原因**：工作目录不是可执行文件目录。

CMakeLists.txt 中的 `POST_BUILD` 命令会把 `shaders/` 复制到可执行文件旁边。
确保从可执行文件所在目录运行程序，或在代码中拼接可执行文件路径。

---

## 7. 扩展练习

### 练习 1：多轴切片

在 ImGui 中增加 X 切片和 Y 切片控制，同时显示三个正交视图（横断面、矢状面、冠状面）。
提示：可以使用 `glViewport` 分割屏幕，或在一个着色器中用 `if/else` 根据区域切换轴。

### 练习 2：密度窗口映射（Window/Level）

真实 CT 数据的密度范围是 [-1000, 3000] HU，直接显示对比度很差。
实现 Window/Level 映射：
```glsl
float windowed = (density - (level - window*0.5)) / window;
float display = clamp(windowed, 0.0, 1.0);
```
添加 ImGui 控制 `window`（宽度）和 `level`（中心）参数。

### 练习 3：棋盘格背景

为切片渲染添加棋盘格背景，使透明区域（密度=0）可区分于实际黑色区域：
```glsl
// 在密度为0的地方显示棋盘格
vec2 checker = floor(vTexCoord * 16.0);
float c = mod(checker.x + checker.y, 2.0) * 0.3 + 0.1;
fragColor = mix(vec4(c, c, c, 1.0), vec4(density), density);
```

---

## 8. 参考资料

- [OpenGL 4.5 Specification - Texture Images](https://www.khronos.org/registry/OpenGL/specs/gl/glspec45.core.pdf)
- [learnopengl.com - Textures](https://learnopengl.com/Getting-started/Textures)
- [OpenGL Direct State Access (DSA) Guide](https://www.khronos.org/opengl/wiki/Direct_State_Access)
- [Volume Rendering Overview - Scratchapixel](https://www.scratchapixel.com/lessons/3d-basic-rendering/volume-rendering-for-developers)
