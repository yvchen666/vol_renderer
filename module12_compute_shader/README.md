# Module 12 — Compute Shader 加速体绘制

## 概述

本模块将 Ray Casting 从传统的 Fragment Shader 迁移到 **Compute Shader**，探索两者在体绘制场景中的架构差异和性能特性。Compute Shader 提供更灵活的执行模型，支持 Shared Memory、原子操作、更自由的内存访问模式，是高性能 GPU 计算的核心工具。

---

## 1. Compute Shader vs Fragment Shader 架构对比

### 1.1 执行模型对比

```
Fragment Shader 路径（传统）：

应用程序                    GPU
──────────                  ─────────────────────────────────────────
1. 绘制背面立方体
   glDrawElements()  ──→   顶点着色器：输出光线入射点
                     ──→   光栅化：为每个像素生成片元
                     ──→   片元着色器：
                               读取光线入射点
                               执行 Ray March
                               输出颜色到 Framebuffer
                     ──→   写入 Framebuffer

Compute Shader 路径（本模块）：

应用程序                    GPU
──────────                  ─────────────────────────────────────────
1. 绑定 image2D
2. glDispatchCompute()──→  Compute Shader：
                               每个 invocation = 1 像素
                               从相机参数重建光线
                               执行 Ray March
                               imageStore(output, pixel, color)
                    ──→   glMemoryBarrier()
3. 绘制全屏三角形──→       Blit Fragment Shader：
                               texture2D(output) → 屏幕
```

### 1.2 关键架构差异

| 特性 | Fragment Shader | Compute Shader |
|------|----------------|----------------|
| 像素分配 | 由光栅化决定（需绘制几何体） | 由 glDispatchCompute 决定 |
| 线程组织 | 不可控（硬件自动） | 显式 Workgroup 定义 |
| Shared Memory | 不支持 | 支持（`shared` 关键字） |
| 原子操作 | 仅限图像原子 | 完整原子操作支持 |
| 输出目标 | 固定为 Framebuffer | 任意 Buffer/Image/SSBO |
| 渲染次序依赖 | 需要深度测试/Blending | 完全自由 |
| 调度灵活性 | 依赖 Draw Call | 任意 1D/2D/3D 调度 |

### 1.3 何时选择 Compute Shader

**选 Compute Shader 的情形**：
- 需要跨像素通信（例如：全局光照、屏幕空间 AO）
- 需要原子计数器（粒子系统、直方图）
- 算法需要两遍（pass 1 收集，pass 2 写入）
- 需要 Shared Memory 减少带宽

**选 Fragment Shader 的情形**：
- 简单的后处理（无需像素间通信）
- 需要深度测试/Stencil（硬件透明度排序）
- 与 Geometry/Tessellation Shader 配合

---

## 2. 工作组（Workgroup）和调用（Invocation）模型

### 2.1 基本概念

```
GPU 执行层次（从大到小）：

Grid（网格）
└── Workgroup × X ──── glDispatchCompute(X, Y, Z) 指定
    └── Workgroup × Y
        └── Workgroup × Z
            └── Invocation（调用，单个线程）× local_size_x
                └── Invocation × local_size_y
                    └── Invocation × local_size_z
```

### 2.2 内置变量

```glsl
// 工作组尺寸（编译时常量）
layout(local_size_x = 8, local_size_y = 8) in;

// 内置变量
gl_NumWorkGroups    // uvec3: glDispatchCompute 的参数
gl_WorkGroupID      // uvec3: 当前工作组在网格中的坐标
gl_LocalInvocationID// uvec3: 在工作组内的局部坐标 [0, local_size_x)
gl_GlobalInvocationID = gl_WorkGroupID * gl_WorkGroupSize + gl_LocalInvocationID
gl_LocalInvocationIndex  // uint: 1D 线性索引，= z*sx*sy + y*sx + x
```

### 2.3 体绘制的调度计算

```cpp
// 目标：处理 1280×720 的图像
// 工作组大小：8×8 = 64 个线程/工作组
// 需要工作组数量：
int groupsX = (1280 + 8 - 1) / 8;  // = 160
int groupsY = (720  + 8 - 1) / 8;  // = 90
glDispatchCompute(groupsX, groupsY, 1);
// 总调用次数 = 160 × 90 × 64 = 921,600
// 像素数 = 1280 × 720 = 921,600 ✓
```

**边界处理**：
```glsl
void main() {
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    // 检查是否越界（当图像尺寸不整除工作组大小时）
    if (pixel.x >= uResolution.x || pixel.y >= uResolution.y) return;
    // ...
}
```

### 2.4 工作组大小的选择

工作组大小影响：
1. **寄存器压力**：每个 invocation 使用的寄存器
2. **Shared Memory 分配**：工作组共享
3. **占用率（Occupancy）**：同时活跃的 Warp 数量

```
典型 GPU（NVIDIA RTX 系列）限制：
  最大工作组大小：1024 个线程
  最大共享内存/工作组：48 KB（可扩展到 96 KB）
  SM 最大并发工作组：32

体绘制推荐：
  8×8 = 64 线程/工作组  → 平衡占用率和局部性
  16×16 = 256 线程/工作组 → 更好的 SM 利用率（但可能寄存器溢出）
```

---

## 3. Shared Memory 在体绘制中的应用

### 3.1 基本用法

```glsl
layout(local_size_x = 8, local_size_y = 8) in;

// 声明 shared memory（作用域：整个工作组，生命周期：整个 dispatch）
shared vec4 sharedData[8][8];

void main() {
    ivec2 lid = ivec2(gl_LocalInvocationID.xy);
    // 写入
    sharedData[lid.y][lid.x] = someValue;
    // 工作组内同步（确保所有线程都完成写入）
    barrier();
    memoryBarrierShared();
    // 读取（可以访问邻居线程的数据）
    vec4 neighbor = sharedData[lid.y][(lid.x + 1) % 8];
}
```

### 3.2 体绘制中缓存相邻体素

体绘制中，相邻光线（相邻像素）在空间上采样的点非常接近。可用 Shared Memory 缓存一个体素块，避免重复纹理读取：

```glsl
layout(local_size_x = 8, local_size_y = 8) in;

// 缓存当前采样层的 8×8 密度值
shared float densityCache[8][8];

void main() {
    ivec2 lid = ivec2(gl_LocalInvocationID.xy);
    ivec2 gid = ivec2(gl_GlobalInvocationID.xy);

    // 光线步进循环
    for (int step = 0; step < maxSteps; ++step) {
        float t = tStart + float(step) * stepSize;
        vec3 pos = rayOrigin[gid] + t * rayDir[gid];

        // 协作填充：每个线程预取自己的密度
        densityCache[lid.y][lid.x] = texture(uVolume, pos).r;
        barrier();  // 等待所有线程完成预取

        // 现在可以快速访问邻居（用于梯度计算等）
        float dRight = densityCache[lid.y][min(lid.x+1, 7)];
        float dUp    = densityCache[min(lid.y+1, 7)][lid.x];
        // ... 计算局部梯度
        barrier();  // 开始下一轮前同步
    }
}
```

**注意**：纹理缓存（L1/L2）在 GPU 中已经针对空间局部性优化。Shared Memory 的优势主要在**工作组内多次读取同一位置**的场景（如重复卷积核）。对于每步只读一次的 ray casting，Shared Memory 的收益有限，但对梯度计算有帮助。

---

## 4. 图像存储（image2D / imageStore / imageLoad）

### 4.1 图像单元绑定

```cpp
// C++ 端
GLuint outputTex; // GL_RGBA32F 纹理
glBindImageTexture(
    0,               // image unit（绑定点）
    outputTex,       // 纹理对象
    0,               // mipmap level
    GL_FALSE,        // layered
    0,               // layer
    GL_WRITE_ONLY,   // access（READ_ONLY / WRITE_ONLY / READ_WRITE）
    GL_RGBA32F       // internal format（必须与纹理格式一致）
);
```

### 4.2 GLSL 中的图像操作

```glsl
// 声明
layout(rgba32f, binding = 0) uniform image2D uOutput;
// 也可以：
// layout(binding = 0) uniform writeonly image2D uOutput;

// 写入（无需绑定采样器，直接整数坐标）
imageStore(uOutput, ivec2(pixel), vec4(color, alpha));

// 读取
vec4 existing = imageLoad(uOutput, ivec2(pixel));

// 原子操作（仅对整数格式有效）
// layout(r32i, binding=1) uniform iimage2D uCounter;
// imageAtomicAdd(uCounter, ivec2(pixel), 1);
```

### 4.3 格式支持

| 格式 | GLSL 类型 | 用途 |
|------|----------|------|
| GL_RGBA32F | rgba32f | 高精度颜色输出 |
| GL_RGBA16F | rgba16f | 半精度颜色（节省带宽） |
| GL_R32F | r32f | 深度/密度 |
| GL_R32I | r32i | 整数计数器（原子操作） |
| GL_RGBA8 | rgba8 | LDR 颜色 |

### 4.4 内存屏障（Memory Barrier）

Compute Shader 写入 image2D 后，必须通过内存屏障确保可见性：

```cpp
// Compute Shader 写入 image2D 后
glDispatchCompute(gx, gy, 1);

// 使 image 写入对后续着色器可见
glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

// 如果后续用 texture() 读取（而非 imageLoad）：
glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);

// 如果后续用 glBlitFramebuffer 或 FBO 读取：
glMemoryBarrier(GL_FRAMEBUFFER_BARRIER_BIT);
```

**GLSL 内部屏障**（工作组内）：
```glsl
// 工作组内线程同步
barrier();

// 共享内存可见性
memoryBarrierShared();

// 图像内存可见性（工作组内）
memoryBarrierImage();

// 所有内存类型（最强，最慢）
memoryBarrier();
```

---

## 5. 渐进式渲染策略（Tile-Based）

### 5.1 问题背景

体绘制的 Compute Shader 每帧需要处理 1280×720 = 921,600 个像素，每像素约 200 步，总计约 1.8 亿次纹理采样。在低端 GPU 或高质量设置下，单帧可能耗时 > 100ms，导致交互延迟。

### 5.2 Tile 分割策略

将图像划分为固定大小的 tile，每帧只更新部分 tile：

```
1280×720 图像，tile = 80×80 像素（= 10×16×4×4 工作组）

  ┌─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┐
  │  0  │  1  │  2  │  3  │  4  │  5  │  6  │  7  │  8  │  9  │ 10  │ 11  │ 12  │ 13  │ 14  │ 15  │
  ├─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┼─────┤
  │ 16  │ 17  │ ... │
  ...
  总 tile 数 = 16 × 9 = 144

每帧更新 4 个 tile → 完整更新需 36 帧（~0.6秒 @ 60 FPS）
```

### 5.3 循环 tile 更新

```cpp
// 每帧更新 tilesPerFrame 个 tile
for (int t = 0; t < tilesPerFrame; ++t) {
    int tileIdx = (tileY * tilesX + tileX);
    int tx = tileIdx % tilesX;
    int ty = tileIdx / tilesX;

    // 设置 tile 偏移
    glUniform2i(uTileOffset, tx * TILE_W, ty * TILE_H);
    glDispatchCompute(groupsPerTileX, groupsPerTileY, 1);

    // 推进到下一个 tile（循环）
    tileX++; if (tileX >= tilesX) { tileX = 0; tileY++; }
    if (tileY >= tilesY) tileY = 0;
}
glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
```

### 5.4 渐进式 vs 全帧更新的权衡

| 策略 | 单帧延迟 | 完整图像延迟 | 交互体验 |
|------|---------|------------|---------|
| 全帧更新 | 高（N ms） | N ms | 旋转时卡顿 |
| 渐进式（4 tile/帧）| 低（N/36 ms）| N/4 × 36 帧 | 流畅旋转，轻微模糊更新 |
| 渐进式（16 tile/帧）| 中等 | N/4 × 9 帧 | 较好平衡 |

**实践策略**：相机移动时增加 tilesPerFrame（牺牲质量保流畅），静止时减小（慢慢提升质量）。

---

## 6. 性能剖析方法（GPU 时间戳查询）

### 6.1 GL_TIMESTAMP 查询

```cpp
// 创建查询对象
GLuint queries[2];
glGenQueries(2, queries);

// 帧开始
glQueryCounter(queries[0], GL_TIMESTAMP);

// ... 渲染调用 ...
glDispatchCompute(gx, gy, 1);
glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
// ... blit ...

// 帧结束
glQueryCounter(queries[1], GL_TIMESTAMP);

// 读取（延迟一帧避免 GPU 流水线停顿）
GLint available = 0;
glGetQueryObjectiv(queries[1], GL_QUERY_RESULT_AVAILABLE, &available);
if (available) {
    GLuint64 t0, t1;
    glGetQueryObjectui64v(queries[0], GL_QUERY_RESULT, &t0);
    glGetQueryObjectui64v(queries[1], GL_QUERY_RESULT, &t1);
    double ms = double(t1 - t0) / 1e6;  // 纳秒 → 毫秒
}
```

### 6.2 细粒度计时（多个时间点）

```cpp
// 可以创建更多查询对象，测量各阶段
GLuint queries[4];
glGenQueries(4, queries);

glQueryCounter(queries[0], GL_TIMESTAMP); // 开始
glDispatchCompute(...);                   // CS 执行
glQueryCounter(queries[1], GL_TIMESTAMP); // CS 结束
glMemoryBarrier(...);
glDrawArrays(GL_TRIANGLES, 0, 3);         // Blit
glQueryCounter(queries[2], GL_TIMESTAMP); // Blit 结束

// 读取后分析：
// CS time = queries[1] - queries[0]
// Blit time = queries[2] - queries[1]
```

### 6.3 GL_TIME_ELAPSED 查询（另一种方式）

```cpp
GLuint query;
glGenQueries(1, &query);

glBeginQuery(GL_TIME_ELAPSED, query);
// ... 要测量的 GL 调用 ...
glEndQuery(GL_TIME_ELAPSED);

GLuint64 elapsed;
glGetQueryObjectui64v(query, GL_QUERY_RESULT, &elapsed);
double ms = double(elapsed) / 1e6;
```

---

## 7. Compute 渲染管线图

```mermaid
flowchart TD
    A[CPU: 设置 Uniform\n相机矩阵 / 步长 / 分辨率] --> B[glBindImageTexture\n绑定 RGBA32F image2D]
    B --> C[glDispatchCompute\ngroupsX × groupsY × 1]
    C --> D{每个 Invocation}
    D --> E[从 GlobalInvocationID\n计算像素坐标]
    E --> F[NDC 反投影\n重建 Ray Direction]
    F --> G[Ray-AABB 相交\n计算 tEnter / tExit]
    G --> H[Ray March 循环\n每步采样 volume + TF]
    H --> I[前向合成\naccum color & alpha]
    I --> J{alpha > 0.99?}
    J -- 是 --> K[imageStore\n写入像素结果]
    J -- 否 --> H
    K --> L[glMemoryBarrier\nSHADER_IMAGE_ACCESS]
    L --> M[Blit Pass\n全屏三角形 + texture()]
    M --> N[屏幕 Framebuffer]

    style D fill:#e8f4f8
    style H fill:#fff3cd
    style K fill:#d4edda
```

---

## 8. Compute Shader 体绘制的优势

### 8.1 无需几何体

Fragment Shader 路径需要绘制背面立方体来获取光线入射点。Compute Shader 可以直接从相机参数计算光线：

```glsl
// 反投影（Compute Shader）
vec2 ndc = (vec2(pixel) + 0.5) / vec2(resolution) * 2.0 - 1.0;
vec4 clipPos  = vec4(ndc, -1.0, 1.0);
vec4 viewPos  = invProj * clipPos;
viewPos /= viewPos.w;
vec4 worldDir = invView * vec4(viewPos.xyz, 0.0);
vec3 rayDir   = normalize(worldDir.xyz);
```

这更简洁，也避免了几何体光栅化的开销。

### 8.2 任意输出格式

Compute Shader 可以将结果写入：
- `image2D`（本模块）
- `SSBO`（Shader Storage Buffer Object）
- `GL_ATOMIC_COUNTER_BUFFER`
- 多个 image（多通道同时写入）

### 8.3 数据复用（适合后续处理）

若需要在体绘制后进行后处理（FXAA、DoF、TAA），Compute 的输出 image2D 可以直接作为下一个 pass 的输入，无需往返 CPU。

---

## 9. 常见问题

### Q1：Compute Shader 比 Fragment Shader 快吗？

**不一定**。对于简单的 ray casting，Fragment Shader 已经很高效，硬件光栅化的并行调度经过多年优化。Compute Shader 的优势在于灵活性和可扩展性，而不一定是原始性能。

实测中，两者在简单场景下帧率相近（±10%）。Compute Shader 的优势在于引入 Shared Memory 后，能做 Fragment Shader 做不到的优化。

### Q2：glMemoryBarrier 是否会造成 GPU 停顿？

是的，但现代 GPU 会尽量重叠屏障前后的工作。仅在**需要跨着色器阶段共享数据**时才需要屏障。同一个 Compute Shader 内部不需要显式屏障（由驱动保证）。

### Q3：Progressive Rendering 的 tile 更新顺序

循环扫描（raster order）是最简单的顺序，但在相机移动时可能出现"画面从上到下更新"的扫描线效果。可以使用 **Hilbert 曲线顺序** 或 **随机顺序** 使更新更均匀分布。

---

## 10. 练习题

**练习 1**：在 Compute Shader 中实现 **Shared Memory 梯度缓存**：每个工作组在开始 ray march 前，预取当前采样层周围 10×10 个体素的密度到 Shared Memory，用于快速计算 Sobel 梯度（用于 Phong 光照）。

**练习 2**：实现 **自适应渐进式渲染**：检测相机移动速度（帧间 view matrix 差值），高速移动时 `tilesPerFrame = 32`（降质保流畅），静止 500ms 后逐渐减少到 `tilesPerFrame = 1`（全质量更新每帧一个 tile）。

**练习 3**：添加 **GPU 直方图统计**：在 Compute Shader 中，每个 invocation 将命中的密度值（归一化到 [0,255] 的整数）用 `imageAtomicAdd` 累加到一个 `r32i` 的 1D image 中。最终在 ImGui 中绘制密度直方图。

**练习 4**：比较 **8×8、16×16、32×32** 工作组在你的 GPU 上的实际性能（用 GL_TIMESTAMP 测量）。解释为什么不同 GPU 的最优工作组大小可能不同（提示：考虑 Warp 大小、SM 容量、寄存器数量）。

**练习 5**：实现 **Temporal Anti-Aliasing（TAA）**：在 Compute Shader 中，每帧对光线方向加入亚像素抖动（Halton 序列），然后将新帧与历史帧 `historyTex` 混合（`result = 0.1 * current + 0.9 * history`）。使用两个 image2D 交替作为当前/历史帧。

---

## 参考资料

- OpenGL 4.5 Specification, Chapter 19 (Compute Shaders)
- OpenGL Superbible 7th Edition, Chapter 12
- NVIDIA Parallel Forall: "CUDA Best Practices Guide"（Shared Memory 模式通用于 GLSL Compute）
- Takeshige (2015), "The Basics of GPU Voxel Raymarching", GDC Vault
- Morgan McGuire, "Compute Shader Checklist", Graphics Codex 2023

---

## 7. 实现架构

### 7.1 文件结构

```
module12_compute_shader/
├── CMakeLists.txt
├── include/
│   └── compute_renderer.h    # ComputeRenderer：CS程序、image2D、渐进瓦片状态
├── shaders/
│   ├── raycast.comp          # Compute Shader 光线投射
│   ├── blit.vert             # 全屏三角形（无 VBO，gl_VertexID 生成）
│   ├── blit.frag             # 从 image2D 读取并输出
│   ├── frag_raycast.vert     # Fragment Shader 路径：包围盒顶点
│   └── frag_raycast.frag     # Fragment Shader 路径：标准 DVR
├── src/
│   └── main.cpp              # 双路径切换、工作组大小选择、GPU 时间戳对比
└── README.md
```

### 7.2 ComputeRenderer 结构

```cpp
struct ComputeRenderer {
    GLuint csProgram   = 0;   // Compute Shader 程序
    GLuint outputImage = 0;   // GL_RGBA32F image2D 输出纹理
    GLuint blitProgram = 0;   // Blit 程序（显示 image2D）

    int    tileX = 0, tileY = 0;    // 渐进渲染：当前瓦片坐标
    int    tileSize = 64;            // 每次渲染的瓦片大小
    bool   progressive = false;      // 是否启用渐进模式

    // 初始化 CS 程序和 image2D 纹理（fbW×fbH）
    void init(int fbW, int fbH, const char* csPath);

    // 执行一次 CS dispatch（全图或一个瓦片）
    void dispatch(int fbW, int fbH, int workgroupSizeX, int workgroupSizeY,
                  GLuint volumeTex, GLuint tfTex,
                  glm::vec3 cameraPos, glm::mat4 invView);

    // 将 image2D 结果 Blit 到当前帧缓冲
    void blit(int fbW, int fbH);
};
```

### 7.3 Compute Shader 路径 vs Fragment Shader 路径对比

| 特性 | Fragment Shader | Compute Shader |
|------|-----------------|----------------|
| 线程映射 | 每个像素对应一个 Fragment | 每个 invocation 对应一个像素（手动映射） |
| 输出方式 | fragColor → FBO | imageStore → image2D |
| 调度单位 | Draw call + 光栅化 | glDispatchCompute(w/gx, h/gy, 1) |
| 共享内存 | 不可用 | 可用（shared 关键字） |
| 负载均衡 | GPU 自动 | 手动（工作组大小影响占用率） |
| 瓦片渲染 | 需要 Scissor 测试 | 只 dispatch 瓦片范围即可 |
| 早期退出 | discard | return（无栅格化开销）|

---

## 8. 关键代码解析

### 8.1 Compute Shader：像素坐标到光线

```glsl
// raycast.comp
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;
layout(rgba32f, binding = 0) uniform image2D uOutput;

uniform sampler3D uVolume;
uniform sampler1D uTF;
uniform vec3  uCameraPos;
uniform mat4  uInvViewProj;  // 从 NDC 反投影到世界空间的矩阵
uniform int   uSteps;

void main() {
    // 当前 invocation 对应的像素坐标
    ivec2 pixelCoord = ivec2(gl_GlobalInvocationID.xy);
    ivec2 imageSize  = imageSize(uOutput);

    // 越界检查（图像尺寸可能不是工作组大小的整数倍）
    if (pixelCoord.x >= imageSize.x || pixelCoord.y >= imageSize.y)
        return;

    // NDC 坐标（[-1,1]²）
    vec2 ndc = (vec2(pixelCoord) + 0.5) / vec2(imageSize) * 2.0 - 1.0;

    // 从 NDC 反投影到世界空间光线方向
    vec4 nearH = uInvViewProj * vec4(ndc, -1.0, 1.0);
    vec4 farH  = uInvViewProj * vec4(ndc,  1.0, 1.0);
    vec3 nearW = nearH.xyz / nearH.w;
    vec3 farW  = farH.xyz  / farH.w;
    vec3 rayDir = normalize(farW - nearW);

    // 后续：AABB 相交 + 步进 + Over 合成（同 dvr.frag）
    vec4 color = rayCast(uCameraPos, rayDir, uSteps);

    // 写入 image2D（不是 fragColor！）
    imageStore(uOutput, pixelCoord, color);
}
```

### 8.2 glMemoryBarrier 的必要性

```cpp
// Dispatch CS 后，写入 image2D
glDispatchCompute(ceilDiv(fbW, 16), ceilDiv(fbH, 16), 1);

// ⚠️ 必须加内存屏障！
// 告诉 GPU：后续的纹理读取（Blit Shader）必须等 CS 写完
glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

// 然后才能读取 image2D 并显示
renderBlit();
```

**为什么必须加？**：GPU 的写缓冲（write cache）和读缓冲可能不一致。CS 写入 image2D 后，Blit Shader 从同一 image2D 读取，如果没有屏障，读操作可能读到旧数据或未定义值。

### 8.3 渐进式瓦片调度

```cpp
void ComputeRenderer::dispatch(/* ... */) {
    if (progressive) {
        // 每帧只渲染一个瓦片
        int tilesX = ceilDiv(fbW, tileSize);
        int tilesY = ceilDiv(fbH, tileSize);

        int x0 = tileX * tileSize;
        int y0 = tileY * tileSize;
        int w  = std::min(tileSize, fbW - x0);
        int h  = std::min(tileSize, fbH - y0);

        glUniform2i(locOffset, x0, y0);  // 告诉 CS 从哪个像素开始
        glDispatchCompute(ceilDiv(w, 16), ceilDiv(h, 16), 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

        // 推进到下一个瓦片
        if (++tileX >= tilesX) { tileX = 0; ++tileY; }
        if (tileY >= tilesY)   { tileX = 0; tileY = 0; }
    } else {
        // 全图一次 dispatch
        glDispatchCompute(ceilDiv(fbW, 16), ceilDiv(fbH, 16), 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    }
}
```

---

## 9. 调用时序图

```mermaid
sequenceDiagram
    participant Main as main.cpp
    participant CR as ComputeRenderer
    participant GL as OpenGL/GPU
    participant CS as raycast.comp
    participant Blit as blit.frag

    Main->>CR: init(fbW, fbH, "shaders/raycast.comp")
    CR->>GL: glCreateProgram + glAttachShader(CS) + glLinkProgram
    CR->>GL: glCreateTextures(GL_TEXTURE_2D) → outputImage
    CR->>GL: glTextureStorage2D(GL_RGBA32F, fbW, fbH)

    loop 每帧（CS 模式）
        Main->>GL: glBindTextureUnit(0, volumeTex)
        Main->>GL: glBindTextureUnit(1, tfTex)
        Main->>CR: dispatch(fbW, fbH, 16, 16, ...)
        CR->>GL: glBindImageTexture(0, outputImage, GL_RGBA32F, GL_WRITE_ONLY)
        CR->>GL: glUseProgram(csProgram)
        CR->>GL: glUniform* (camera, volume, TF)
        CR->>GL: glDispatchCompute(fbW/16, fbH/16, 1)
        GL->>CS: 执行 16×16 工作组
        CS->>CS: gl_GlobalInvocationID → 像素坐标
        CS->>CS: NDC → 光线方向（uInvViewProj）
        CS->>CS: Ray Cast 步进
        CS->>GL: imageStore(uOutput, pixelCoord, color)
        CR->>GL: glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT)

        Main->>CR: blit(fbW, fbH)
        CR->>GL: glBindTextureUnit(0, outputImage)
        CR->>GL: glUseProgram(blitProgram)
        CR->>GL: glDrawArrays(GL_TRIANGLES, 0, 3)  [全屏三角形]
        GL->>Blit: 执行
        Blit->>GL: texelFetch(uOutput, coord) → fragColor
    end
```

---

## 10. 工作组大小与 GPU 占用率

### 10.1 NVIDIA GPU Warp 模型

- 1 个 Warp = 32 个线程（同步执行同一指令）
- 工作组内的线程按 Warp 分组执行
- 最佳实践：工作组大小应是 32 的倍数

| 工作组大小 | 总线程数 | Warp数 | 适用场景 |
|-----------|---------|--------|----------|
| 8×8 | 64 | 2 | 小 SM，内存受限 |
| 16×16 | 256 | 8 | **推荐默认** |
| 32×8 | 256 | 8 | 水平方向连续内存访问 |
| 32×32 | 1024 | 32 | 寄存器充足时最高占用率 |

### 10.2 占用率计算（以 RTX 3070 为例）

- 每个 SM 最大 1536 个线程
- 工作组大小 16×16=256 线程：每 SM 可同时跑 6 个工作组（1536/256=6）
- 注册文件限制：如果 CS 使用 40 个寄存器，每线程 40 个 × 256 × 6 = 61440，超过 SM 限制（65536），降到 5 个工作组

---

## 11. 常见坑

**坑1：图像尺寸不是工作组大小的整数倍**

症状：屏幕边缘出现黑色条带（越界 invocation 写入 image2D 边界外）。原因：`glDispatchCompute(fbW/16, fbH/16, 1)` 使用整数除法，如果 fbW 不是 16 的倍数，最后一行/列的像素没有对应 invocation。
修复：使用向上取整 `ceilDiv(fbW, 16)` 并在 CS 中加越界检查。

**坑2：image2D 绑定单元与着色器声明不一致**

症状：`glDispatchCompute` 后 image2D 内容为 0 或随机值。原因：`glBindImageTexture(unit, ...)` 中的 unit 必须和 GLSL 中 `layout(rgba32f, binding=X)` 的 X 一致。
修复：用常量定义绑定点：`constexpr int IMAGE_UNIT = 0;`，两处都引用此常量。

**坑3：内存屏障类型选错**

症状：偶尔出现画面撕裂（image2D 部分区域还未完成）。原因：`GL_TEXTURE_FETCH_BARRIER_BIT` 保护纹理采样（sampler）读取，但 CS 写入的是 image2D，应使用 `GL_SHADER_IMAGE_ACCESS_BARRIER_BIT`。
修复：区分两种屏障用途；如果不确定，可以用 `GL_ALL_BARRIER_BITS`（性能较低但安全）。

**坑4：Compute Shader 程序创建流程不同**

症状：CS 程序链接失败，报错找不到 vertex/fragment stage。原因：Compute Shader 程序只有一个 stage，不能附加 vertex/fragment shader，否则链接失败。
修复：CS 程序只 attach 一个 GL_COMPUTE_SHADER；普通程序只 attach vert+frag，不能混用。

**坑5：image2D 格式与 GLSL 类型不匹配**

症状：CS 运行成功但 Blit 显示全黑。原因：`glTextureStorage2D(GL_RGBA32F)` 的格式必须和 GLSL 中 `layout(rgba32f, ...)` 声明完全一致。若声明为 `rgba16f` 但纹理是 `GL_RGBA32F`，结果未定义。
修复：保持 C++ 端（`GL_RGBA32F`）和 GLSL 端（`layout(rgba32f, ...)`）格式一致。

**坑6：渐进渲染时相机移动后未重置瓦片**

症状：相机移动后，新视角的图像和旧视角混合，出现"鬼影"。原因：渐进模式下，相机变化时应将 tileX/tileY 重置为 0，从头重新渲染，而不是继续渐进。
修复：检测相机/参数变化，如有变化立即重置瓦片计数器并清空 image2D。

**坑7：工作组大小超出 GL_MAX_COMPUTE_WORK_GROUP_SIZE**

症状：`glDispatchCompute` 后驱动报 GL_INVALID_VALUE。原因：OpenGL 规范保证每维至少 1024，但实际大小因驱动而异，且 XYZ 三维的乘积不能超过 `GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS`。
修复：程序启动时查询 `glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 0/1/2, &max)`，据此限制用户可选的工作组大小。

**坑8：Blit 使用 texture() 而不是 texelFetch()**

症状：Blit 后图像模糊或有双线性插值的痕迹。原因：`texture(sampler, uv)` 会做双线性插值，当 uv 精度不够时会引入轻微模糊。对于 1:1 像素对应的 Blit，应使用整数坐标的 `texelFetch(sampler, ivec2(coord), 0)`。
修复：在 blit.frag 中使用 `texelFetch(uOutput, ivec2(gl_FragCoord.xy), 0)`。

---

## 12. 练习题

### 练习 1：工作组大小性能对比

在 ImGui 中添加工作组大小选择（4×4, 8×8, 16×16, 32×32），使用 GL_TIME_ELAPSED 查询每种大小的 GPU 耗时，绘制性能对比柱状图。

### 练习 2：共享内存优化

在 CS 中添加共享内存缓存，预先加载当前工作组覆盖的体数据区域到共享内存，减少全局纹理访问次数。注意：体数据的 3D 分布与 2D 工作组的关系复杂，需要仔细设计。

### 练习 3：CS 与 FS 精度对比

编写自动化测试：将 CS 和 FS 的输出各自读取到 CPU（glReadPixels），计算逐像素的 RMSE。理论上两种路径应给出完全相同的结果，如果有差异，分析原因（浮点运算顺序？插值精度？）。

### 练习 4：渐进渲染用户体验

优化渐进渲染：
- 相机停止移动后才开始渐进渲染（检测相机静止时间）
- 渐进过程中显示进度百分比
- 首帧使用低质量快速渲染（步数=64），完成后切换高质量（步数=256）

### 练习 5：多 CS dispatch 管线

设计一个两阶段 CS 管线：
1. 第一个 CS（downsample）：以 1/4 分辨率快速渲染体数据
2. 第二个 CS（upsample）：使用双线性插值将结果上采样到全分辨率
3. 对比质量损失和性能提升

---

## 13. 延伸阅读

| 资料 | 说明 |
|------|------|
| OpenGL 4.5 Spec §19 | Compute Shaders 完整规范 |
| NVIDIA GPU Architecture Whitepaper | Warp、SM、占用率详细说明 |
| Hadwiger et al. (2018) *Interactive Large-Scale Volume Visualization* | 大规模体数据的 CS 渲染技术 |
| Fatahalian et al. *Understanding the Efficiency of GPU Algorithms for Matrix-Matrix Multiplication* | Roofline 模型应用 |
| AMD GCN Shader Programming Guide | AMD GPU Wavefront 模型（对应 NVIDIA Warp）|
| Vulkan Compute Shader Tutorial | CS 概念在 Vulkan 中的对比，有助理解差异 |
| CUDA C Programming Guide §3 | NVIDIA GPU 线程模型（与 OpenGL CS 相似） |

