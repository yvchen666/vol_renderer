# Module 01 — 3D 纹理与体数据基础

## 学习目标

完成本模块后，你将能够：

1. **理解 3D 纹理存储模型**：掌握体素（voxel）的内存布局，了解 GPU 如何组织三维纹理数据，包括 Z-slice 排列顺序和行优先布局。
2. **熟练使用 OpenGL DSA API**：用 `glCreateTextures`、`glTextureStorage3D`、`glTextureSubImage3D` 等 GL 4.5 直接状态访问接口创建和上传 3D 纹理，而不依赖旧式 bind-then-operate 模式。
3. **理解 GL_R32F 格式的选择依据**：能解释为什么体渲染中优先选用 32 位浮点单通道格式，而非 GL_R8 或 GL_RGBA8。
4. **推导三线性插值原理**：手推 8 邻域加权平均公式，理解 GPU 硬件如何在体素之间平滑过渡。
5. **建立三层坐标系直觉**：清晰区分体素空间（Voxel Space）、纹理空间（Texture Space）、世界空间（World Space），并能推导三者之间的转换矩阵。
6. **编写无 VBO 全屏四边形**：利用 `gl_VertexID` 技巧在顶点着色器内直接生成坐标，无需任何顶点缓冲对象。
7. **实现程序化球体密度场**：理解球体密度公式的数学含义，并能扩展为多球体叠加和噪声叠加。
8. **集成 ImGui 实时 UI**：掌握 NewFrame / Render 调用时序，使用 SliderFloat 等控件动态调节渲染参数，并了解如何防止 ImGui 与 GLFW 事件冲突。

---

## 1. 3D 纹理原理

### 1.1 2D 纹理 vs 3D 纹理对比

| 特性 | 2D 纹理 | 3D 纹理 |
|------|---------|---------|
| 坐标轴 | (s, t) 两轴 | (s, t, r) 三轴 |
| 数据单元 | 像素（pixel） | 体素（voxel） |
| 典型用途 | 贴图、法线图 | 体渲染、3D 噪声、烟雾 |
| 采样器类型 | `sampler2D` | `sampler3D` |
| 插值方式 | 双线性插值 | 三线性插值 |
| 内存增长 | O(W×H) | O(W×H×D)，显存消耗大 |
| mipmap 维度 | 每级缩减为 1/2 × 1/2 | 每级缩减为 1/2 × 1/2 × 1/2 |
| OpenGL 目标 | `GL_TEXTURE_2D` | `GL_TEXTURE_3D` |

3D 纹理在逻辑上是一个三维数组，可以用体素坐标 (ix, iy, iz) 直接索引，也可以用归一化坐标 (u, v, w) ∈ [0,1]³ 采样。

### 1.2 内存布局：行优先 + Z-slice 排列

3D 纹理在 CPU 内存和 GPU 显存中均采用**行优先（row-major）**布局：最内层是 X 轴，其次是 Y 轴，最外层是 Z 轴（Depth 方向）。

```
逻辑布局（W=4, H=4, D=4）：

Depth=0    Depth=1    Depth=2    Depth=3
┌──┬──┬──┬──┐ ┌──┬──┬──┬──┐ ┌──┬──┬──┬──┐ ┌──┬──┬──┬──┐
│00│01│02│03│ │00│01│02│03│ │00│01│02│03│ │00│01│02│03│
├──┼──┼──┼──┤ ├──┼──┼──┼──┤ ├──┼──┼──┼──┤ ├──┼──┼──┼──┤
│10│11│12│13│ │10│11│12│13│ │10│11│12│13│ │10│11│12│13│
├──┼──┼──┼──┤ ├──┼──┼──┼──┤ ├──┼──┼──┼──┤ ├──┼──┼──┼──┤
│20│21│22│23│ │20│21│22│23│ │20│21│22│23│ │20│21│22│23│
├──┼──┼──┼──┤ ├──┼──┼──┼──┤ ├──┼──┼──┼──┤ ├──┼──┼──┼──┤
│30│31│32│33│ │30│31│32│33│ │30│31│32│33│ │30│31│32│33│
└──┴──┴──┴──┘ └──┴──┴──┴──┘ └──┴──┴──┴──┘ └──┴──┴──┴──┘
```

线性内存地址计算（Z-slice 排列）：
```
index = z * (W * H) + y * W + x
      = z * stride_z + y * stride_y + x
```

其中：
- `stride_y = W`（一行的体素数）
- `stride_z = W * H`（一个 Z-slice 的体素数）

**GPU 显存对齐**：GPU 通常按 4 字节或 16 字节边界对齐每一行（`GL_PACK_ALIGNMENT`）。对于 `GL_R32F`（4 字节/体素），64 宽度的行恰好是 256 字节，天然对齐。但如果使用 `GL_R8`（1 字节/体素）且宽度不是 4 的倍数，需要显式设置：

```cpp
glPixelStorei(GL_UNPACK_ALIGNMENT, 1);  // 关闭行对齐，按字节对齐
```

### 1.3 GL_R32F 格式解析：为什么不用 GL_R8

| 格式 | 位宽 | 精度 | 每体素字节数 | 值域 | 适用场景 |
|------|------|------|------------|------|---------|
| `GL_R8` | 8 位 | 256 级 (0~255) | 1 byte | [0, 1] 归一化 | 低精度密度、存储节省优先 |
| `GL_R16F` | 16 位 | ~1000 级有效位 | 2 bytes | 半精度浮点 | 中等精度，显存敏感 |
| `GL_R32F` | 32 位 | ~16M 级有效位 | 4 bytes | 单精度浮点 | 高精度密度、CT HU 值、物理模拟 |
| `GL_R16` | 16 位 | 65536 级 | 2 bytes | [0, 1] 归一化 | 医学 CT 12-bit 数据（4096 级） |

**为什么体渲染首选 `GL_R32F`**：

1. **精度需求**：真实 CT 数据的 HU 值范围是 [-1000, 3000]，共约 4000 个有效密度级别。`GL_R8` 只有 256 级，压缩后每个 HU 对应约 15 级，精度丢失严重。`GL_R32F` 可以精确存储任意 HU 值。

2. **浮点运算兼容**：GLSL 中所有计算均为浮点，`GL_R32F` 上传和采样都无需类型转换。而 `GL_R8` 在着色器中会被归一化到 [0,1]，需要额外的反归一化步骤。

3. **传递函数插值**：步进积分中要对密度进行精确的插值运算，8 位整数精度在梯度计算时误差明显。

4. **64³ 数据大小可接受**：64×64×64×4 = 1,048,576 bytes = **1 MB**，对现代 GPU 来说微不足道。

### 1.4 三线性插值（Trilinear Interpolation）原理推导

当采样坐标 (u, v, w) 落在 8 个相邻体素之间时，GPU 自动执行三线性插值。设 8 个邻域体素的值为 V_{ijk}（i,j,k ∈ {0,1}），局部小数部分为 (fx, fy, fz)：

```
设采样点在体素 [ix, ix+1] × [iy, iy+1] × [iz, iz+1] 内：
  fx = u * W - ix   (X 方向局部分数，∈[0,1])
  fy = v * H - iy   (Y 方向局部分数，∈[0,1])
  fz = w * D - iz   (Z 方向局部分数，∈[0,1])

8 个邻域体素：
  V000 = 体素(ix,   iy,   iz  )
  V100 = 体素(ix+1, iy,   iz  )
  V010 = 体素(ix,   iy+1, iz  )
  V110 = 体素(ix+1, iy+1, iz  )
  V001 = 体素(ix,   iy,   iz+1)
  V101 = 体素(ix+1, iy,   iz+1)
  V011 = 体素(ix,   iy+1, iz+1)
  V111 = 体素(ix+1, iy+1, iz+1)
```

**第一步：沿 X 轴做 4 次线性插值**（前后两层各 2 次）：
```
// iz 层（前层）：
Vx00 = lerp(V000, V100, fx) = V000*(1-fx) + V100*fx
Vx10 = lerp(V010, V110, fx) = V010*(1-fx) + V110*fx

// iz+1 层（后层）：
Vx01 = lerp(V001, V101, fx) = V001*(1-fx) + V101*fx
Vx11 = lerp(V011, V111, fx) = V011*(1-fx) + V111*fx
```

**第二步：沿 Y 轴做 2 次线性插值**：
```
Vxy0 = lerp(Vx00, Vx10, fy) = Vx00*(1-fy) + Vx10*fy
Vxy1 = lerp(Vx01, Vx11, fy) = Vx01*(1-fy) + Vx11*fy
```

**第三步：沿 Z 轴做 1 次线性插值**（最终结果）：
```
result = lerp(Vxy0, Vxy1, fz) = Vxy0*(1-fz) + Vxy1*fz
```

展开后等价于 8 个体素的加权平均：
```
result = V000*(1-fx)*(1-fy)*(1-fz)
       + V100*fx    *(1-fy)*(1-fz)
       + V010*(1-fx)*fy    *(1-fz)
       + V110*fx    *fy    *(1-fz)
       + V001*(1-fx)*(1-fy)*fz
       + V101*fx    *(1-fy)*fz
       + V011*(1-fx)*fy    *fz
       + V111*fx    *fy    *fz
```

**权重之和为 1**（验证）：乘积展开后 8 项系数之和 = (fx+(1-fx)) × (fy+(1-fy)) × (fz+(1-fz)) = 1³ = 1 ✓

设置 `GL_LINEAR` 后，GPU TMU（Texture Mapping Unit）硬件自动完成上述 7 次插值：

```cpp
// 设置三线性插值（需同时对 MIN 和 MAG 滤波器设置）
glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
```

### 1.5 Mipmap 在 3D 纹理中的应用

Mipmap 是预先降采样的多级分辨率层级。对于 3D 纹理：
- Level 0：原始分辨率 64×64×64
- Level 1：32×32×32（每轴缩小 1/2）
- Level 2：16×16×16
- Level k：max(1, 64/2^k) 的立方

**3D mipmap 的显存消耗**：
```
总显存 = W*H*D * (1 + 1/8 + 1/64 + ...) ≈ W*H*D * 8/7 ≈ 1.14 倍原始大小
```

（等比数列求和：1/(1-1/8) = 8/7，而不是 2D 的 4/3）

**体渲染中 mipmap 的用途**：
- 当相机距离体数据较远时，GPU 自动选择低分辨率层级，减少采样点数，提升性能。
- 使用 `GL_LINEAR_MIPMAP_LINEAR` 可以在层级之间也做插值（三线性过滤，即 trilinear mipmapping）。
- 但本模块不使用 mipmap（`levels=1`），因为交互场景中相机距离基本固定。

---

## 2. 体数据坐标系详解

体渲染涉及三层坐标系，混淆它们是最常见的 bug 来源。

### 2.1 体素空间（Voxel Space）：整数索引

```
坐标类型：整数三元组 (ix, iy, iz)
范围：    ix ∈ [0, W-1]，iy ∈ [0, H-1]，iz ∈ [0, D-1]
含义：    数据在 CPU 内存中的原始索引
特点：    体素中心在整数坐标处
```

访问方式：
```cpp
float density = data[iz * W * H + iy * W + ix];
```

注意：体素 (0,0,0) 的中心位于体素空间原点，但在纹理空间中对应的不是 (0,0,0) 而是 (0.5/W, 0.5/H, 0.5/D)。

### 2.2 纹理空间（Texture Space）：[0,1]³ 归一化

```
坐标类型：浮点三元组 (u, v, w)
范围：    [0.0, 1.0]³
含义：    OpenGL 采样 3D 纹理使用的归一化坐标
特点：    体素中心 ix 对应 u = (ix + 0.5) / W
```

**为什么体素中心不在 u=0 而在 u=0.5/W**：

OpenGL 约定：纹理坐标 u=0 对应第一个体素的**左边缘**，u=1 对应最后一个体素的**右边缘**。体素宽度 = 1/W，因此体素 ix 的中心在：

```
u_center(ix) = (ix + 0.5) / W

验证：
  ix=0  → u = 0.5/W       （第一个体素中心）
  ix=W-1→ u = (W-0.5)/W = 1 - 0.5/W（最后一个体素中心）
```

### 2.3 世界空间（World Space）：物理尺寸（mm）

```
坐标类型：浮点三元组 (x, y, z)
范围：    由物理尺寸决定（如 CT 扫描体积 200mm × 200mm × 300mm）
含义：    3D 场景中的物理位置
特点：    通过模型矩阵从纹理空间变换而来
```

本模块中，体的包围盒是 [0,1]³（模型矩阵为单位矩阵），因此世界空间与纹理空间重合。真实应用中需要将纹理空间缩放到物理尺寸：

```
x_world = u * physical_size_x_mm
y_world = v * physical_size_y_mm
z_world = w * physical_size_z_mm
```

### 2.4 三者之间的转换矩阵推导

**体素空间 → 纹理空间**：

设体积尺寸为 (W, H, D)，体素中心的纹理坐标：

```
[u]   [1/W   0    0  ] [ix + 0.5]   [1/W   0    0    0.5/W ] [ix]
[v] = [ 0   1/H   0  ] [iy + 0.5] = [ 0   1/H   0    0.5/H ] [iy]
[w]   [ 0    0   1/D ] [iz + 0.5]   [ 0    0   1/D   0.5/D ] [iz]
[1]   [ 0    0    0  1]    [  1  ]   [ 0    0    0      1   ] [ 1]
```

即 M_voxel_to_tex = Scale(1/W, 1/H, 1/D) × Translate(0.5, 0.5, 0.5)

**纹理空间 → 世界空间**（本模块为单位矩阵）：

```
M_tex_to_world = Scale(size_x, size_y, size_z) × Translate(offset_x, offset_y, offset_z)
```

**完整转换链**：

```
voxel → 纹理 → 世界 → 视图 → 裁剪

体素空间   纹理空间   世界空间
  (ix,iy,iz) ──→ (u,v,w) ──→ (x,y,z) ──→ 投影到屏幕
     ↑                 ↑
  整数索引          归一化[0,1]³
```

GLSL 中的转换示例（体渲染中光线步进时使用纹理空间）：

```glsl
// 纹理空间坐标直接用于采样
float density = texture(uVolume, texCoord).r;  // texCoord ∈ [0,1]³
```

---

## 3. 数据流图

```mermaid
flowchart TD
    A["CPU: generateSphereDensity<br/>64×64×64 float 数组"] -->|glTextureSubImage3D| B["GPU: GL_TEXTURE_3D<br/>GL_R32F 3D 纹理"]
    B -->|绑定到单元 0| C["片段着色器<br/>sampler3D uVolume"]
    D["ImGui: sliceZ 滑条"] -->|"uniform uSliceZ"| C
    E["gl_VertexID → vTexCoord<br/>无 VBO 全屏四边形"] --> C
    C -->|"texture(uVolume, vec3(uv, sliceZ)).r"| F["密度 r ∈ [0,1]"]
    F -->|灰度映射| G["屏幕像素 fragColor"]
    H["glTextureParameteri<br/>GL_LINEAR + GL_CLAMP_TO_EDGE"] -->|影响采样行为| B
```

---

## 4. OpenGL DSA API 详解

### 4.1 glCreateTextures vs 旧式 glGenTextures 对比

| 特性 | 旧式 (`glGenTextures` + `glBindTexture`) | DSA (`glCreateTextures`) |
|------|----------------------------------------|--------------------------|
| 引入版本 | OpenGL 1.1 | OpenGL 4.5 |
| 对象创建 | `glGenTextures` 只分配名称，不创建对象 | 立即创建完整对象 |
| 操作方式 | 先 bind 到目标，再操作 | 直接用 texID 操作，无需 bind |
| 线程安全 | bind 是全局状态，多线程危险 | 每次操作独立，更安全 |
| 代码风格 | 冗长，状态切换频繁 | 简洁，意图清晰 |

旧式写法：
```cpp
GLuint texID;
glGenTextures(1, &texID);           // 分配名称（尚未创建）
glBindTexture(GL_TEXTURE_3D, texID); // 创建并绑定到目标
glTexStorage3D(GL_TEXTURE_3D, 1, GL_R32F, w, h, d);  // 使用目标操作
glTexSubImage3D(GL_TEXTURE_3D, 0, 0,0,0, w,h,d, GL_RED, GL_FLOAT, data);
glBindTexture(GL_TEXTURE_3D, 0);    // 解绑（避免污染全局状态）
```

DSA 写法：
```cpp
GLuint texID;
glCreateTextures(GL_TEXTURE_3D, 1, &texID);           // 直接创建
glTextureStorage3D(texID, 1, GL_R32F, w, h, d);       // 用 texID 直接操作
glTextureSubImage3D(texID, 0, 0,0,0, w,h,d, GL_RED, GL_FLOAT, data);
// 无需手动解绑
```

### 4.2 glTextureStorage3D 参数解析（Immutable Storage）

```cpp
glTextureStorage3D(
    texID,          // 纹理对象 ID
    levels,         // mipmap 层级数（1 = 不使用 mipmap）
    GL_R32F,        // 内部格式（internal format）：GPU 存储格式
    width,          // 宽度（X 方向体素数）
    height,         // 高度（Y 方向体素数）
    depth           // 深度（Z 方向体素数）
);
```

**Immutable Storage 的含义**：调用 `glTextureStorage3D` 后，纹理的格式和尺寸被**永久固定**，不能再更改。后续只能通过 `glTextureSubImage3D` 更新数据，但不能重新分配大小。这使驱动能提前优化内存分配，并验证数据上传的一致性。

对比 `glTexImage3D`（可变存储）：可以多次调用重新分配，但每次调用都可能导致显存重新分配，性能不稳定。

### 4.3 glTextureSubImage3D 数据上传

```cpp
glTextureSubImage3D(
    texID,          // 纹理对象 ID
    0,              // mipmap 层级（0 = 基础层）
    0, 0, 0,        // 偏移量 (xOffset, yOffset, zOffset)
    width,          // 上传区域宽度
    height,         // 上传区域高度
    depth,          // 上传区域深度
    GL_RED,         // 像素格式（pixel format）：数据通道排列
    GL_FLOAT,       // 像素类型（pixel type）：每个值的 C++ 类型
    data.data()     // 指向 CPU 内存数据的指针
);
```

注意区分：
- **内部格式（internal format）**：GPU 侧的存储格式（`GL_R32F`），在 `Storage` 时指定
- **像素格式（pixel format）**：CPU 数据的通道排列（`GL_RED` = 单通道）
- **像素类型（pixel type）**：CPU 数据的 C++ 类型（`GL_FLOAT` = `float`）

三者的对应关系决定了 OpenGL 如何将 CPU 数据转换并存储到 GPU 格式。

### 4.4 glTextureParameteri 过滤 / Wrap 模式

```cpp
// 过滤模式：决定采样坐标不在体素中心时如何插值
glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);  // 缩小时三线性
glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);  // 放大时三线性

// Wrap 模式：决定坐标超出 [0,1] 时的行为
glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);  // X 轴
glTextureParameteri(texID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);  // Y 轴
glTextureParameteri(texID, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);  // Z 轴（3D 独有）
```

Wrap 模式对比：

| 模式 | 坐标 < 0 | 坐标 > 1 | 适用场景 |
|------|---------|---------|---------|
| `GL_CLAMP_TO_EDGE` | 取边缘体素 | 取边缘体素 | 体渲染（推荐）|
| `GL_REPEAT` | 从另一端重复 | 从另一端重复 | 无缝平铺纹理 |
| `GL_CLAMP_TO_BORDER` | 取 border color | 取 border color | 超出区域需要特定值 |
| `GL_MIRRORED_REPEAT` | 镜像重复 | 镜像重复 | 对称纹理 |

### 4.5 绑定到 Slot：glBindTextureUnit

```cpp
// DSA 方式绑定纹理到纹理单元（texture unit）
glBindTextureUnit(
    0,      // 纹理单元编号（slot），对应 GLSL 中 binding=0
    texID   // 纹理对象 ID
);

// GLSL 着色器中对应声明：
// layout(binding = 0) uniform sampler3D uVolume;
// 或通过 glUniform1i 手动设置单元编号
```

旧式方式需要两步：
```cpp
glActiveTexture(GL_TEXTURE0 + slot);  // 选择激活的纹理单元
glBindTexture(GL_TEXTURE_3D, texID);  // 绑定到当前激活单元
```

DSA 的 `glBindTextureUnit` 一步完成，更清晰简洁。

---

## 5. 全屏四边形无 VBO 技巧

### 5.1 gl_VertexID 原理

`gl_VertexID` 是 GLSL 顶点着色器中的内建变量，表示当前顶点的绘制序号，从 0 开始计数。调用 `glDrawArrays(GL_TRIANGLES, 0, 6)` 时，顶点着色器会被调用 6 次，`gl_VertexID` 分别为 0, 1, 2, 3, 4, 5。

利用这一特性，可以在着色器内部根据 `gl_VertexID` 直接计算出顶点坐标，完全不需要 VBO：

```glsl
#version 450 core

// 直接在着色器中硬编码 6 个顶点的位置（两个三角形组成一个四边形）
const vec2 positions[6] = vec2[6](
    vec2(-1.0, -1.0),  // 第一个三角形：左下
    vec2( 1.0, -1.0),  //              右下
    vec2( 1.0,  1.0),  //              右上
    vec2(-1.0, -1.0),  // 第二个三角形：左下
    vec2( 1.0,  1.0),  //              右上
    vec2(-1.0,  1.0)   //              左上
);

out vec2 vTexCoord;

void main()
{
    // 根据顶点序号查表获取位置
    vec2 pos = positions[gl_VertexID];
    gl_Position = vec4(pos, 0.0, 1.0);

    // 将 NDC [-1,1] 映射到纹理坐标 [0,1]
    vTexCoord = pos * 0.5 + 0.5;
}
```

### 5.2 生成 [-1,1] 坐标的数学推导

还有一种更紧凑的方式，使用位操作从 `gl_VertexID` 直接推导坐标，只需 3 个顶点（大三角形覆盖全屏）：

```glsl
void main()
{
    // gl_VertexID = 0: x=-1, y=-1  (00 → bit0=0, bit1=0)
    // gl_VertexID = 1: x= 3, y=-1  (01 → bit0=1, bit1=0)
    // gl_VertexID = 2: x=-1, y= 3  (10 → bit0=0, bit1=1)
    //
    // 推导过程：
    //   bit0 = gl_VertexID & 1
    //   bit1 = (gl_VertexID >> 1) & 1
    //   x = bit0 * 4 - 1   → {-1, 3, -1}
    //   y = bit1 * 4 - 1   → {-1, -1, 3}
    //
    // 这个大三角形完全覆盖 [-1,1]² 的裁剪空间

    float x = float((gl_VertexID & 1) << 2) - 1.0;
    float y = float((gl_VertexID & 2) << 1) - 1.0;
    gl_Position = vec4(x, y, 0.0, 1.0);

    // 纹理坐标：将 NDC 映射到 [0,1]
    vTexCoord = vec2(x, y) * 0.5 + 0.5;
}

// 渲染调用：只需 3 个顶点
// glDrawArrays(GL_TRIANGLES, 0, 3);
```

**大三角形 vs 两个小三角形**：大三角形方案只需要 3 个顶点，且避免了对角线处的两次重叠覆盖（性能微优，但差异很小）。

### 5.3 与传统 VBO 四边形方案对比

| 方案 | VBO/VAO 需求 | 代码量 | CPU-GPU 传输 | 灵活性 | 推荐场景 |
|------|------------|--------|------------|--------|---------|
| 无 VBO（`gl_VertexID`） | 不需要 | 极少 | 无 | 坐标固定 | 后处理、全屏效果、体切片 |
| 传统 VBO 四边形 | 需要 VAO + VBO | 较多 | 每帧可更新 | 可动态修改顶点 | 需要动态顶点的场景 |
| 传统 VBO 三角带 | 需要 VAO + VBO | 中等 | 较少传输 | 中等 | 一般四边形渲染 |

无 VBO 方案的优点：
- 零 CPU-GPU 顶点数据传输
- 代码更简洁，初始化开销极低
- 适合任何全屏效果（后处理、屏幕空间操作）

---

## 6. 程序化球体密度场

### 6.1 基础公式

```
density(pos) = 1 - clamp(length(pos - center) / R, 0, 1)
```

其中：
- `pos`：体素中心的归一化坐标（纹理空间）
- `center`：球心，通常为 (0.5, 0.5, 0.5)
- `R`：球半径，通常为 0.5（填满 [0,1]³ 空间）

```cpp
void generateSphereDensity(std::vector<float>& data, int size)
{
    data.resize(size * size * size);
    glm::vec3 center(0.5f, 0.5f, 0.5f);   // 球心在体中央
    float invSize = 1.0f / static_cast<float>(size);

    for (int z = 0; z < size; ++z)
    for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x)
    {
        // +0.5f 的作用：体素中心在 (x+0.5, y+0.5, z+0.5)
        // 若不加 0.5 则体素原点在左下角，球心会偏移半个体素
        glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invSize;

        float dist = glm::length(pos - center);   // 到球心的欧氏距离

        // dist=0 → density=1（中心最密）
        // dist=R → density=0（球面密度为零）
        // dist>R → density=0（球外完全透明）
        float density = 1.0f - glm::clamp(dist / 0.5f, 0.0f, 1.0f);

        data[z * size * size + y * size + x] = density;
    }
}
```

### 6.2 扩展：多球体叠加（模拟血管）

通过叠加多个球体密度场，可以模拟血管网络、细胞群等复杂结构：

```cpp
struct Sphere {
    glm::vec3 center;  // 归一化坐标中的球心
    float radius;      // 归一化半径
    float intensity;   // 密度强度（0~1）
};

void generateMultiSphereDensity(
    std::vector<float>& data, int size,
    const std::vector<Sphere>& spheres)
{
    data.resize(size * size * size, 0.0f);
    float invSize = 1.0f / static_cast<float>(size);

    for (int z = 0; z < size; ++z)
    for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x)
    {
        glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invSize;
        float density = 0.0f;

        // 取所有球体中密度最大值（最大叠加）
        for (const auto& s : spheres)
        {
            float d = 1.0f - glm::clamp(
                glm::length(pos - s.center) / s.radius, 0.0f, 1.0f);
            density = std::max(density, d * s.intensity);
        }

        data[z * size * size + y * size + x] = density;
    }
}

// 使用示例（模拟三个相连血管球）
std::vector<Sphere> vessels = {
    {{0.5f, 0.5f, 0.3f}, 0.2f, 1.0f},   // 主球
    {{0.5f, 0.5f, 0.5f}, 0.15f, 0.9f},  // 中间连接
    {{0.5f, 0.5f, 0.7f}, 0.2f, 1.0f},   // 末端球
};
```

### 6.3 噪声叠加（Perlin Noise 简介）

在球体密度基础上叠加 Perlin 噪声，可以模拟烟雾、云朵、肿瘤等有机形态：

```cpp
// 简化的 3D 值噪声（不是真正的 Perlin，但效果相近）
float hash3(glm::vec3 p) {
    p = glm::fract(p * 0.3183099f + 0.1f);
    p *= 17.0f;
    return glm::fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float noise3(glm::vec3 p) {
    glm::vec3 i = glm::floor(p);
    glm::vec3 f = glm::fract(p);
    // 平滑插值
    glm::vec3 u = f * f * (3.0f - 2.0f * f);

    // 8 个邻域插值（简化实现）
    float n = glm::mix(
        glm::mix(
            glm::mix(hash3(i + glm::vec3(0,0,0)), hash3(i + glm::vec3(1,0,0)), u.x),
            glm::mix(hash3(i + glm::vec3(0,1,0)), hash3(i + glm::vec3(1,1,0)), u.x),
            u.y),
        glm::mix(
            glm::mix(hash3(i + glm::vec3(0,0,1)), hash3(i + glm::vec3(1,0,1)), u.x),
            glm::mix(hash3(i + glm::vec3(0,1,1)), hash3(i + glm::vec3(1,1,1)), u.x),
            u.y),
        u.z);
    return n;
}

// 生成带噪声的球体
float density = baseDensity;
density += 0.15f * noise3(pos * 8.0f);   // 频率 8，幅度 0.15
density += 0.05f * noise3(pos * 16.0f);  // 高频细节
density = glm::clamp(density, 0.0f, 1.0f);
```

---

## 7. ImGui 集成详解

### 7.1 NewFrame / Render 调用时序图

```mermaid
sequenceDiagram
    participant App as 主程序循环
    participant GLFW as GLFW 事件
    participant ImGui as ImGui
    participant GL as OpenGL

    App->>GLFW: glfwPollEvents()
    GLFW-->>ImGui: 鼠标/键盘事件（通过回调）
    App->>ImGui: ImGui_ImplOpenGL3_NewFrame()
    App->>ImGui: ImGui_ImplGlfw_NewFrame()
    App->>ImGui: ImGui::NewFrame()
    Note over ImGui: 开始收集 UI 命令
    App->>ImGui: ImGui::Begin("Controls")
    App->>ImGui: ImGui::SliderFloat(...)
    App->>ImGui: ImGui::End()
    Note over ImGui: UI 构建完成
    App->>GL: 绘制体数据（使用 sliceZ uniform）
    App->>ImGui: ImGui::Render()
    App->>ImGui: ImGui_ImplOpenGL3_RenderDrawData(...)
    Note over GL: ImGui 覆盖在体数据上方
    App->>GLFW: glfwSwapBuffers()
```

关键原则：
1. `NewFrame()` 必须在 `PollEvents()` 之后（ImGui 需要先接收输入事件）
2. UI 构建（`Begin/End`）在 `NewFrame()` 和 `Render()` 之间
3. 体数据渲染在 UI 构建之后、`Render()` 之前（或之后，取决于层次顺序）
4. `RenderDrawData()` 在主绘制完成之后，`SwapBuffers()` 之前

### 7.2 常用控件

```cpp
// SliderFloat：浮点滑条，用于连续值调节
float sliceZ = 0.5f;
ImGui::SliderFloat("Slice Z",    // 标签（也是控件 ID）
    &sliceZ,                     // 指向修改变量的指针
    0.0f, 1.0f,                  // 最小值、最大值
    "%.3f");                     // 格式字符串

// ColorEdit4：RGBA 颜色选择器
float bgColor[4] = {0.1f, 0.1f, 0.1f, 1.0f};
ImGui::ColorEdit4("Background", bgColor);

// Combo：下拉选择框
const char* presets[] = {"骨骼", "软组织", "彩虹"};
int currentPreset = 0;
ImGui::Combo("TF Preset",        // 标签
    &currentPreset,              // 当前选中索引
    presets,                     // 选项数组
    IM_ARRAYSIZE(presets));      // 选项数量

// Checkbox：布尔开关
bool showGrid = false;
ImGui::Checkbox("Show Grid", &showGrid);

// InputInt：整数输入框
int stepCount = 128;
ImGui::InputInt("Max Steps", &stepCount, 1, 10);
// 第三参数：小步长；第四参数：大步长（Ctrl+Click）
```

### 7.3 防止 ImGui 事件和 GLFW 事件冲突

当用户在 ImGui 控件上操作时（如拖动滑条），不应同时触发 GLFW 的鼠标响应（如旋转相机）。

```cpp
// GLFW 鼠标回调中检查 ImGui 是否在处理输入
void mouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
{
    // 如果 ImGui 正在捕获鼠标，忽略相机旋转逻辑
    if (ImGui::GetIO().WantCaptureMouse)
        return;

    // 正常处理相机旋转...
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS)
        g_dragging = true;
}

void cursorPosCallback(GLFWwindow* window, double xpos, double ypos)
{
    // 同样检查 ImGui 是否在处理鼠标
    if (ImGui::GetIO().WantCaptureMouse)
        return;

    // 处理相机旋转...
}

void scrollCallback(GLFWwindow* window, double xoffset, double yoffset)
{
    if (ImGui::GetIO().WantCaptureMouse)
        return;

    // 处理缩放...
}

// 键盘事件同理：
void keyCallback(...)
{
    if (ImGui::GetIO().WantCaptureKeyboard)
        return;
    // ...
}
```

`ImGui::GetIO().WantCaptureMouse` 会在以下情况返回 `true`：
- 鼠标悬停在 ImGui 窗口上
- 正在拖动 ImGui 控件
- 鼠标按下时位于 ImGui 窗口内

---

## 8. 完整代码逐行注释讲解

### 8.1 体纹理创建（volume.h 关键片段）

```cpp
void VolumeTexture::upload(const std::vector<float>& data,
                            int w, int h, int d)
{
    // 记录体积尺寸，后续坐标转换需要
    this->w = w; this->h = h; this->d = d;

    // GL 4.5 DSA：直接创建 3D 纹理对象
    // 不需要先 bind，对象创建后立即可用
    glCreateTextures(GL_TEXTURE_3D, 1, &texID);

    // 不可变存储：声明格式和尺寸
    // levels=1：不生成 mipmap
    // GL_R32F：GPU 内部存储格式（单通道 32 位浮点）
    glTextureStorage3D(texID, 1, GL_R32F, w, h, d);

    // 上传数据：将 CPU float 数组写入 GPU 纹理
    // GL_RED：CPU 数据是单通道（red）
    // GL_FLOAT：CPU 数据类型是 float
    glTextureSubImage3D(texID, 0,
        0, 0, 0,            // 写入偏移（从原点开始）
        w, h, d,            // 写入区域大小（全部）
        GL_RED, GL_FLOAT,   // CPU 数据格式和类型
        data.data());       // 数据指针

    // 三线性插值：采样点不在体素中心时平滑插值
    glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    // 边缘夹取：坐标超出 [0,1] 时取边缘体素值（不重复）
    // 必须对 3D 纹理的三个轴（S/T/R）全部设置
    glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
}
```

### 8.2 片段着色器（slice.frag 关键片段）

```glsl
#version 450 core

in  vec2 vTexCoord;          // 来自顶点着色器的纹理坐标 [0,1]²
out vec4 fragColor;          // 输出到帧缓冲的颜色

uniform sampler3D uVolume;   // 绑定到单元 0 的 3D 体纹理
uniform float     uSliceZ;   // ImGui 控制的切片 Z 位置 [0,1]

void main()
{
    // 构造 3D 采样坐标：
    // XY 来自屏幕坐标（全屏四边形覆盖了 [0,1]² 的纹理空间）
    // Z 由 uniform 控制（ImGui 滑条）
    vec3 texCoord = vec3(vTexCoord.x, vTexCoord.y, uSliceZ);

    // 三线性采样：GPU 自动在相邻体素间插值
    // .r 取红色通道（GL_R32F 只有红色通道有数据，GBA 均为 0）
    float density = texture(uVolume, texCoord).r;

    // 灰度映射：将密度 [0,1] 映射到灰度颜色
    // density=0 → 黑色（空气/背景）
    // density=1 → 白色（最密集区域）
    fragColor = vec4(vec3(density), 1.0);
}
```

### 8.3 主循环（main.cpp 关键片段）

```cpp
while (!glfwWindowShouldClose(window))
{
    glfwPollEvents();  // 处理 GLFW 事件（键盘/鼠标/窗口）

    // ImGui 每帧开始（必须在 PollEvents 之后）
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    // 构建 UI（在 NewFrame 之后，Render 之前）
    ImGui::Begin("Volume Slice Controls");
    ImGui::SliderFloat("Slice Z", &sliceZ, 0.0f, 1.0f, "%.3f");
    ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
    ImGui::End();

    // 清除缓冲区
    glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // 使用体渲染着色器
    glUseProgram(shaderProgram);

    // 绑定体纹理到单元 0
    glBindTextureUnit(0, volume.texID);
    glUniform1i(locVolume, 0);    // 告诉着色器 uVolume 在单元 0

    // 上传切片 Z 位置
    glUniform1f(locSliceZ, sliceZ);

    // 全屏绘制（无 VBO，gl_VertexID 自动生成 6 个顶点）
    glBindVertexArray(emptyVAO);   // 绑定空 VAO（GL 要求至少有一个 VAO）
    glDrawArrays(GL_TRIANGLES, 0, 6);

    // 渲染 ImGui（必须在主绘制之后，SwapBuffers 之前）
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    glfwSwapBuffers(window);  // 交换前后缓冲区，显示新帧
}
```

---

## 9. 常见问题排查

### 9.1 纹理全黑（未绑定到正确 slot）

**症状**：渲染结果全黑，调整 sliceZ 无变化。

**诊断步骤**：
```cpp
// 步骤 1：检查 uniform location 是否有效
GLint locVolume = glGetUniformLocation(prog, "uVolume");
if (locVolume == -1)
    printf("[ERROR] uVolume uniform not found (check name spelling)\n");

// 步骤 2：检查纹理 slot 是否一致
glBindTextureUnit(0, volume.texID);  // 绑定到 slot 0
glUniform1i(locVolume, 0);            // 告诉着色器用 slot 0
// 两处的数字必须一致！

// 步骤 3：验证纹理数据不全为零
float sample;
glGetTextureImage(volume.texID, 0, GL_RED, GL_FLOAT,
    sizeof(float), &sample);          // 读取第一个体素
printf("First voxel: %.3f\n", sample);  // 应该非零
```

### 9.2 采样越界（Wrap 模式设置）

**症状**：体边缘出现重复或拉伸伪影。

**原因**：当全屏四边形的纹理坐标恰好等于 1.0 时，可能因浮点精度超出范围。

**解决**：确保三个轴均设置 `GL_CLAMP_TO_EDGE`：
```cpp
for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R})
    glTextureParameteri(texID, wrap, GL_CLAMP_TO_EDGE);
```

### 9.3 切片不更新（Uniform 未设置）

**症状**：拖动 ImGui 滑条，切片位置不变化。

**诊断**：
```cpp
// 确保每帧都更新 uniform（不要只在初始化时设置一次）
while (!glfwWindowShouldClose(window))
{
    // ... UI 构建 ...
    glUseProgram(prog);             // 使用程序（设置 uniform 前必须先 use）
    glUniform1f(locSliceZ, sliceZ); // 每帧更新！（不要放在循环外）
    // ...
}
```

### 9.4 ImGui 初始化失败

**症状**：程序崩溃或 ImGui 窗口不显示。

**检查**：
```cpp
// 初始化顺序必须正确：
glfwMakeContextCurrent(window);   // 1. 激活 OpenGL 上下文
gladLoadGL(glfwGetProcAddress);   // 2. 加载 OpenGL 函数指针
IMGUI_CHECKVERSION();             // 3. 检查 ImGui 版本一致性
ImGui::CreateContext();           // 4. 创建 ImGui 上下文
ImGui_ImplGlfw_InitForOpenGL(window, true);  // 5. GLFW 后端
ImGui_ImplOpenGL3_Init("#version 450");      // 6. OpenGL 后端
// "#version 450" 必须与着色器版本一致
```

---

## 10. 性能考量（3D 纹理缓存一致性）

### 10.1 GPU 纹理缓存的空间局部性

GPU 的纹理缓存（L1/L2 Texture Cache）利用**空间局部性**进行优化：相邻坐标的体素往往被同时访问。然而，3D 纹理有三个维度，相邻体素在内存中并不总是连续：

```
内存布局（Z-slice 优先）：
  ... [z=0,y=0,x=0] [z=0,y=0,x=1] ... [z=0,y=0,x=63]   ← 同一行（连续）
  ... [z=0,y=1,x=0] ...                                   ← 下一行（跨 W=64 个位置）
  ... [z=1,y=0,x=0] ...                                   ← 下一层（跨 W*H=4096 个位置）
```

**最佳访问模式**：沿 X 轴（最内层）步进时，缓存命中率最高。
**最差访问模式**：沿 Z 轴步进（光线沿 Z 方向）时，每步跳过 W*H 个元素，缓存命中率低。

### 10.2 体渲染的缓存友好访问策略

在光线投射中，光线方向任意，无法保证缓存最优。但可以：

1. **使用更小的体素**（降低分辨率）：缓存能容纳更多体积比例，命中率提升
2. **Morton Code（Z-order Curve）排列**：将 3D 坐标编码为 1D Morton Code，相邻 3D 体素在 1D 中也相邻，大幅提升任意方向的缓存局部性（需要自定义上传布局）
3. **Brick Cache（砖块缓存）**：将体数据分成固定大小的 3D 块（如 8³），块内按 Morton Code 排列，块间按传统排列

本模块不涉及高级缓存优化（64³ 数据在现代 GPU 上完全可以放入 L2 缓存），但了解这些原理对大型体数据（如 512³ CT 数据）至关重要。

---

## 11. 扩展阅读

- [OpenGL 4.5 Specification - Texture Images](https://www.khronos.org/registry/OpenGL/specs/gl/glspec45.core.pdf)：第 8 章，3D 纹理规范
- [OpenGL Direct State Access (DSA) Guide](https://www.khronos.org/opengl/wiki/Direct_State_Access)：Khronos Wiki 官方 DSA 说明
- [learnopengl.com - Textures](https://learnopengl.com/Getting-started/Textures)：3D 纹理基础教程
- [Volume Rendering Overview - Scratchapixel](https://www.scratchapixel.com/lessons/3d-basic-rendering/volume-rendering-for-developers)：体渲染完整理论
- [Trilinear Interpolation - Wikipedia](https://en.wikipedia.org/wiki/Trilinear_interpolation)：三线性插值推导
- [Morton Code / Z-order Curve](https://en.wikipedia.org/wiki/Z-order_curve)：3D 缓存友好布局

---

## 12. 练习题

### 练习 1：三轴正交切片视图

**题目**：在 ImGui 中添加 X 切片和 Y 切片控制，用 `glViewport` 将屏幕分成四个区域，分别显示：
- 左上：Z 切片（横断面，Axial view）
- 右上：X 切片（矢状面，Sagittal view）
- 左下：Y 切片（冠状面，Coronal view）
- 右下：留空或显示 3D 体渲染（module02 内容）

**思路提示**：
1. 每个视图调用 `glViewport(x, y, w, h)` 设置渲染区域，其余代码相同
2. 三个视图的区别只在于 `uSliceAxis`（切片轴）和 `uSlicePos`（切片位置）
3. 着色器中根据 `uSliceAxis` 选择不同的采样策略：Z 切片用 `(u,v,sliceZ)`，X 切片用 `(sliceX,v,u)`，Y 切片用 `(u,sliceY,v)`

---

### 练习 2：密度窗口映射（Window / Level）

**题目**：实现医学影像标准的 Window/Level 调节功能。给定 `window`（密度窗宽）和 `level`（窗中心），将密度线性映射到显示亮度：

```
display = clamp((density - (level - window/2)) / window, 0, 1)
```

在 ImGui 中添加两个 SliderFloat 控件分别控制 `window` 和 `level`。

**思路提示**：
1. 该映射等价于先平移后缩放：`display = (density - low) / (high - low)`，其中 `low = level - window/2`，`high = level + window/2`
2. 可在着色器中通过 uniform 传入 `low` 和 `high`，减少计算量
3. 注意 `window=0` 时的除零保护

---

### 练习 3：棋盘格背景与透明度分离

**题目**：实现棋盘格背景，使空白区域（density≈0）在视觉上与黑色区域区分。同时，将密度低于阈值的体素设为半透明，高于阈值的体素设为不透明。

**思路提示**：
1. 棋盘格生成：`float check = mod(floor(vTexCoord.x*8) + floor(vTexCoord.y*8), 2.0)`
2. 混合策略：低密度时显示棋盘格，高密度时显示体数据灰度
3. 用 `mix(checkerColor, vec4(density), smoothstep(0.0, 0.2, density))` 实现平滑过渡

---

### 练习 4：mipmap 生成与 LOD 可视化

**题目**：
1. 修改 `glTextureStorage3D` 的 `levels` 参数，生成完整 mipmap 链
2. 调用 `glGenerateTextureMipmap(texID)` 自动生成各级 mipmap
3. 在着色器中使用 `textureLod(uVolume, coord, lod)` 手动指定 mipmap 级别
4. 在 ImGui 中添加 LOD 控制滑条，实时切换分辨率，观察质量变化

**思路提示**：
1. mipmap 级别数 = `floor(log2(max(W,H,D))) + 1`（64 → 7 级）
2. LOD=0 是最高分辨率（原始），LOD 越大分辨率越低
3. 观察不同 LOD 下球体边缘的模糊程度，理解三线性 mipmap 过滤的效果

---

### 练习 5：程序化 CT 模拟数据

**题目**：扩展密度场生成，创建一个模拟 CT 扫描的多层结构体数据：
- 外层：球形外壳（模拟皮质骨），密度 0.8-1.0，厚度约 3-5 个体素
- 中层：环形区域（模拟软组织），密度 0.3-0.5
- 内部：球形空腔（模拟骨髓腔），密度 0.1-0.2
- 叠加低幅度噪声（模拟 CT 噪声）

**思路提示**：
1. 通过距离球心的半径范围来划分三个区域：`dist < r_inner`（内部）、`r_inner <= dist < r_outer`（中层）、`dist >= r_outer`（外壳）
2. 各层密度可以用 `smoothstep` 平滑边界，避免硬截断
3. 叠加 `noise * 0.05` 幅度的高频噪声模拟扫描噪点
4. 在 module03 中用合适的传递函数分别展示各层结构

---

## 参考资料

- [OpenGL 4.5 Specification](https://www.khronos.org/registry/OpenGL/specs/gl/glspec45.core.pdf) — 第 8 章：纹理完整规范
- [learnopengl.com - Textures](https://learnopengl.com/Getting-started/Textures) — 纹理基础（2D），原理相通
- [OpenGL DSA Wiki](https://www.khronos.org/opengl/wiki/Direct_State_Access) — Khronos 官方 DSA 说明
- [Volume Rendering Overview - Scratchapixel](https://www.scratchapixel.com/lessons/3d-basic-rendering/volume-rendering-for-developers) — 体渲染理论完整介绍
- [ImGui Documentation](https://github.com/ocornut/imgui/wiki) — ImGui 控件参考手册
- [Trilinear Interpolation - Wikipedia](https://en.wikipedia.org/wiki/Trilinear_interpolation) — 数学推导
- [Morton Code (Z-order Curve)](https://en.wikipedia.org/wiki/Z-order_curve) — 3D 纹理缓存优化
