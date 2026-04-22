# Module 07 — Marching Cubes 等值面提取

## 概述

Marching Cubes（行进立方体）是计算机图形学和医学可视化领域最经典的等值面提取算法，由 Lorensen 和 Cline 于 1987 年在 SIGGRAPH 上发表。该算法能从三维标量场（如 CT/MRI 体数据）中提取指定密度值的等值面，生成可直接渲染的三角网格。

本模块实现完整的 CPU 端 Marching Cubes，在 64³ 合成体数据上运行，通过 ImGui 滑条实时调整等值阈值，使用 Phong 光照渲染提取的三角网格。

---

## 目录

1. [算法原理](#算法原理)
2. [体素与立方体配置](#体素与立方体配置)
3. [256 种情况与 15 种基本模式](#256-种情况与-15-种基本模式)
4. [edgeTable 查找表](#edgetable-查找表)
5. [triTable 查找表](#tritTable-查找表)
6. [线性插值顶点定位](#线性插值顶点定位)
7. [法线计算](#法线计算)
8. [拓扑缺陷与歧义面问题](#拓扑缺陷与歧义面问题)
9. [Marching Tetrahedra 对比](#marching-tetrahedra-对比)
10. [算法流程图](#算法流程图)
11. [代码结构](#代码结构)
12. [性能优化](#性能优化)
13. [医学应用](#医学应用)
14. [Phong 光照模型](#phong-光照模型)
15. [扩展：体数据来源](#扩展体数据来源)
16. [练习题](#练习题)
17. [参考文献](#参考文献)

---

## 算法原理

Marching Cubes 的核心思想：将三维标量场划分为均匀网格，每个网格单元（"立方体"）有 8 个顶点。对每个顶点，判断其标量值是否超过给定阈值（isovalue）。根据 8 个顶点的高/低状态，查表找出等值面与立方体 12 条边的交点，连成三角形。

```
输入：
  - 三维标量场 vol[W × H × D]  (每个体素一个浮点值)
  - 等值阈值 isovalue

输出：
  - 三角网格 Mesh { vertices, normals, indices }
```

算法的关键洞察：
- 8 个顶点各有"高于阈值"或"低于阈值"两种状态
- 2⁸ = 256 种可能的顶点状态组合
- 利用对称性，可归纳为 15 种基本拓扑模式
- 对每种模式，预先计算等值面与哪些边相交、如何连成三角形
- 所有信息存储在两张查找表中（edgeTable 和 triTable）

---

## 体素与立方体配置

### 立方体顶点编号约定（Bourke 标准）

```
    7 ────────── 6
   /|           /|
  / |          / |
 4 ────────── 5  |
 |  |         |  |
 |  3 ────────── 2
 | /          | /
 |/           |/
 0 ────────── 1
```

顶点坐标偏移（相对于当前体素 (x,y,z)）：

| 顶点 | dx | dy | dz |
|------|----|----|-----|
|  0   |  0 |  0 |  0  |
|  1   |  1 |  0 |  0  |
|  2   |  1 |  1 |  0  |
|  3   |  0 |  1 |  0  |
|  4   |  0 |  0 |  1  |
|  5   |  1 |  0 |  1  |
|  6   |  1 |  1 |  1  |
|  7   |  0 |  1 |  1  |

### 立方体边编号

12 条边，按照标准编号：

```
         7
    7 ──────── 6
   /|          /|
  / |         / |
11  |       10  |
/   |       /   |
4 ──────── 5    |   ← 边 4
|    6     |    5
|    3─────|────2
|   /      |   /
|  /       |  /
| 3        | 9
|/         |/
0 ──────── 1
```

边的连接关系（起点顶点 → 终点顶点）：
- 边 0: 顶点 0 → 1（底面前）
- 边 1: 顶点 1 → 2（底面右）
- 边 2: 顶点 2 → 3（底面后）
- 边 3: 顶点 3 → 0（底面左）
- 边 4: 顶点 4 → 5（顶面前）
- 边 5: 顶点 5 → 6（顶面右）
- 边 6: 顶点 6 → 7（顶面后）
- 边 7: 顶点 7 → 4（顶面左）
- 边 8: 顶点 0 → 4（垂直左前）
- 边 9: 顶点 1 → 5（垂直右前）
- 边10: 顶点 2 → 6（垂直右后）
- 边11: 顶点 3 → 7（垂直左后）

### 配置索引计算

```cpp
int cubeIndex = 0;
for (int i = 0; i < 8; ++i)
    if (val[i] < isovalue)
        cubeIndex |= (1 << i);
```

顶点 i 的值低于阈值时，对应位为 1。这样 cubeIndex 是 0~255 之间的整数，直接作为查找表索引。

---

## 256 种情况与 15 种基本模式

256 种状态组合看似复杂，但利用**旋转对称性**和**互补对称性**，可归纳为 15 种基本拓扑类型：

```
情况 0:   全部顶点在外 → 无交叉，无三角形
情况 1:   1 个顶点在内 → 1 个三角形（切角）
情况 2:   2 个相邻顶点在内（同边）→ 1 个三角形
情况 3:   2 个对角顶点在内（同面对角线）→ 2 个三角形
情况 4:   2 个对角顶点在内（体对角线）→ 2 个三角形（两种模式）
情况 5:   3 个共面顶点在内 → 1 大三角形 + 1 小三角形
情况 6:   3 个非共面顶点 → 复杂情况
情况 7:   4 个共面顶点在内 → 2 个三角形（矩形截面）
情况 8:   4 个顶点（体对角）→ 中心截面
情况 9:   4 个顶点（L形）→ 复杂
情况 10:  5 个顶点在内 → 互补于情况 5
情况 11:  5 个顶点在内（不同拓扑）
情况 12:  6 个顶点在内 → 互补于情况 3
情况 13:  6 个顶点在内（不同拓扑）
情况 14:  7 个顶点在内 → 互补于情况 1
情况 15:  全部顶点在内 → 无交叉，无三角形（互补于情况 0）
```

互补对称：若将所有顶点状态取反（内变外、外变内），得到的等值面形状相同但法线方向反转。因此 `cubeIndex` 和 `255 - cubeIndex` 对应的三角形数量相同。

---

## edgeTable 查找表

`edgeTable[256]` 是一个 12 位掩码数组：

```cpp
const int edgeTable[256] = {
    0x000,  // 情况 0: 无边相交
    0x109,  // 情况 1（顶点0在内）: 边0,3,8 相交
    ...
};
```

**位含义**：`edgeTable[cubeIndex]` 的第 j 位为 1，表示等值面与第 j 条边相交。

**使用方式**：
```cpp
if (edgeTable[cubeIndex] == 0) continue;  // 完全在内或完全在外
if (edgeTable[cubeIndex] & (1 << 3))      // 边3与等值面相交
{
    // 计算边3的交点
}
```

当 `edgeTable[cubeIndex] == 0x000` 时（全在外或全在内），直接跳过此体素，这是一个重要的**早退出优化**。

---

## triTable 查找表

`triTable[256][16]` 存储每种配置下的三角形连接关系：

```cpp
const int triTable[256][16] = {
    {-1, -1, -1, ...},          // 情况 0: 无三角形
    { 0,  8,  3, -1, ...},      // 情况 1: 一个三角形，顶点在边0、8、3上
    ...
};
```

- 每 3 个连续整数表示一个三角形（3 个边索引）
- `-1` 表示列表结束
- 最多 5 个三角形（15 个整数），故数组宽度为 16（含结束符）

**读取示例**：
```cpp
for (int i = 0; triTable[cubeIndex][i] != -1; i += 3) {
    int e0 = triTable[cubeIndex][i+0];
    int e1 = triTable[cubeIndex][i+1];
    int e2 = triTable[cubeIndex][i+2];
    // 用 edgeVtx[e0], edgeVtx[e1], edgeVtx[e2] 构成一个三角形
}
```

---

## 线性插值顶点定位

等值面与某条边的交点不一定在边的中点，而是精确地在等值面穿过的位置。使用线性插值：

```cpp
glm::vec3 interpVertex(glm::vec3 p1, glm::vec3 p2,
                        float v1, float v2, float iso)
{
    if (fabs(iso - v1) < 1e-6) return p1;
    if (fabs(iso - v2) < 1e-6) return p2;
    if (fabs(v1 - v2)  < 1e-6) return p1;
    float t = (iso - v1) / (v2 - v1);
    return p1 + t * (p2 - p1);
}
```

参数 `t` 表示交点在 `p1→p2` 方向上的比例位置：
- `t=0`: 交点在 p1
- `t=1`: 交点在 p2
- `t=0.5`: 交点在边的中点

**物理意义**：若 `v1 = 0.2`，`v2 = 0.6`，`iso = 0.4`，则 `t = (0.4-0.2)/(0.6-0.2) = 0.5`，交点在边的中点。

---

## 法线计算

有两种常用方法计算顶点法线：

### 方法一：面法线（简单但不连续）

```cpp
glm::vec3 faceNormal(glm::vec3 v0, glm::vec3 v1, glm::vec3 v2) {
    return glm::normalize(glm::cross(v1-v0, v2-v0));
}
```

缺点：相邻三角形法线不连续，渲染结果出现明显的分面感。

### 方法二：梯度法线（本模块使用）

使用体数据的局部梯度作为法线估计。梯度用中心差分近似：

```cpp
glm::vec3 gradient(const std::vector<float>& vol, int W, int H, int D,
                   int x, int y, int z)
{
    float gx = sample(x+1,y,z) - sample(x-1,y,z);
    float gy = sample(x,y+1,z) - sample(x,y-1,z);
    float gz = sample(x,y,z+1) - sample(x,y,z-1);
    return glm::vec3(gx, gy, gz);
}
```

边上的顶点法线通过对两端点梯度进行插值得到：

```cpp
glm::vec3 vertexNormal = interpolate(
    gradient(vol, x_a, y_a, z_a),
    gradient(vol, x_b, y_b, z_b),
    val_a, val_b, isovalue
);
```

**优点**：与等值面位置的插值一致，产生平滑的着色效果，是医学可视化的标准做法。

**注意**：梯度方向指向值增大的方向，等值面外侧通常值更低，因此法线需要取反（代码中有 `-normalize(n)`）。

---

## 拓扑缺陷与歧义面问题

Marching Cubes 存在一个已知的拓扑缺陷：**歧义面（Ambiguous Faces）**。

### 问题描述

当一个立方体面的四个顶点有两个对角顶点在等值面内、另两个对角顶点在外时，存在两种连接方式：

```
A ─── B        A ─── B
│╲ ╱ │        │ ╲ ╱ │
│ ╳   │   或   │  ╳  │
│╱ ╲ │        │ ╱ ╲ │
D ─── C        D ─── C

A,C在内(×)    B,D在内(×)
```

如果相邻两个立方体对同一个面选择了不一致的连接方式，会导致：
- 网格出现**孔洞**（holes）
- 拓扑不正确的表面

### 解决方案

1. **Marching Cubes 33**（Chernyaev, 1995）：增加查找表以处理所有歧义情况，保证拓扑一致性
2. **Asymptotic Decider**：通过鞍点检测决定唯一的分割方式
3. **Marching Tetrahedra**：将立方体分割为四面体，天然消除歧义

---

## Marching Tetrahedra 对比

将每个立方体分割为 6 个（或 5 个）四面体，每个四面体只有 4 个顶点，2⁴=16 种配置，无歧义面：

| 特性 | Marching Cubes | Marching Tetrahedra |
|------|----------------|---------------------|
| 查找表大小 | 256 种 | 16 种 |
| 歧义面 | 存在 | 不存在 |
| 三角形数量 | 较少 | 较多（约多 40%）|
| 网格质量 | 较好 | 三角形更均匀 |
| 实现复杂度 | 中等 | 较低 |
| 常用场景 | 医学可视化 | 物理模拟、FEM |

---

## 算法流程图

```mermaid
flowchart TD
    A[输入: 体数据 vol\[W×H×D\], isovalue] --> B[遍历所有体素 x,y,z]
    B --> C[采样立方体 8 个顶点的标量值]
    C --> D[计算 cubeIndex\n每个低于阈值的顶点对应位置 1]
    D --> E{edgeTable\[cubeIndex\] == 0?}
    E -- 是 --> F[跳过此体素]
    F --> B
    E -- 否 --> G[对每条相交的边\n线性插值计算交点坐标]
    G --> H[对每条相交的边\n插值计算梯度法线]
    H --> I[查 triTable\[cubeIndex\]\n获取三角形连接关系]
    I --> J[对每个三角形顶点\n查找或创建顶点索引]
    J --> K[添加到 Mesh.vertices,\nMesh.normals, Mesh.indices]
    K --> B
    B --> L{所有体素遍历完?}
    L -- 否 --> B
    L -- 是 --> M[Mesh.upload 上传 GPU]
    M --> N[glDrawElements 渲染]
```

---

## 代码结构

```
module07_marching_cubes/
├── CMakeLists.txt
├── README.md
├── include/
│   └── marching_cubes.h     # Mesh 结构体 + marchingCubes 声明
├── src/
│   ├── main.cpp             # GLFW 窗口 + ImGui + 渲染循环
│   └── marching_cubes.cpp   # edgeTable, triTable, 算法实现, Mesh GPU 方法
└── shaders/
    ├── mesh.vert             # 顶点着色器（MVP 变换）
    └── mesh.frag             # 片元着色器（Blinn-Phong 光照）
```

### 关键数据结构

```cpp
struct Mesh {
    std::vector<glm::vec3> vertices;  // CPU 端顶点坐标
    std::vector<glm::vec3> normals;   // CPU 端顶点法线
    std::vector<uint32_t>  indices;   // 三角形索引

    GLuint vao = 0;  // Vertex Array Object
    GLuint vbo = 0;  // 顶点位置缓冲
    GLuint nbo = 0;  // 顶点法线缓冲
    GLuint ebo = 0;  // 索引缓冲

    void upload();           // 上传到 GPU
    void draw() const;       // 调用 glDrawElements
    void clear();            // 释放 CPU + GPU 资源
    size_t triangleCount();  // 返回三角形数量
};
```

### 顶点去重策略

本实现使用 `std::unordered_map<EdgeKey, uint32_t>` 对边进行去重，键为 `(x, y, z, edgeIndex)`：

- 同一条边（被相邻体素共享）只会生成一个顶点
- 避免了冗余顶点，减少内存使用和绘制调用开销
- 使得相邻三角形共享顶点，法线插值更平滑

---

## 性能优化

### 优化一：跳过空体素（Early Exit）

```cpp
if (edgeTable[cubeIndex] == 0) continue;
```

对于全在等值面内或全在外的体素，`edgeTable` 为 0，直接跳过。在稀疏体数据中（如医学 CT），大部分空气体素可被快速跳过。

### 优化二：层级加速结构

**八叉树预处理**：预先构建每个节点的最小/最大值范围。遍历时若节点 `[min, max]` 不跨越 isovalue，直接跳过整个节点。

```
八叉树节点: min=0.02, max=0.08, isovalue=0.35 → 跳过（全在外）
八叉树节点: min=0.40, max=0.95, isovalue=0.35 → 跳过（全在内）
八叉树节点: min=0.25, max=0.50, isovalue=0.35 → 需要细分检查
```

加速比通常为 5x~20x，取决于等值面覆盖率。

### 优化三：并行 Marching Cubes

现代 CPU 有多核，可以按 z 层并行处理：

```cpp
#include <omp.h>

#pragma omp parallel for schedule(dynamic)
for (int z = 0; z < D-1; ++z) {
    std::vector<glm::vec3> local_verts;
    std::vector<uint32_t>  local_idx;
    // 处理 z 层所有体素...

    #pragma omp critical
    {
        // 合并到全局 Mesh（需要偏移索引）
    }
}
```

注意：并行版本需要放弃简单的 `unordered_map` 去重，改用原子操作或分层合并策略。

### 优化四：GPU Marching Cubes（Compute Shader）

利用 OpenGL Compute Shader 或 CUDA 在 GPU 上并行运行 MC：

1. **Pass 1**：每个 thread 处理一个体素，统计三角形数量
2. **前缀和**：确定每个体素的三角形写入偏移量（parallel prefix sum）
3. **Pass 2**：每个 thread 写入实际三角形数据

GPU MC 在 128³ 体数据上通常比 CPU 快 50x~200x。详见 Module 12（Compute Shader）。

### 优化五：等值面缓存

若体数据不变，只改变 isovalue，可以：
- 预先存储每个体素的 cubeIndex（只需重新查表，不需重新采样）
- 仅重新计算交点坐标（插值 t 值改变）

---

## 医学应用

### 骨骼重建

CT 扫描中骨骼 HU 值（Hounsfield Unit）约为 +400 ~ +1900，软组织约为 -100 ~ +100，空气约为 -1000。

将 HU 值归一化后，选择合适的 isovalue（约 0.3~0.5 对应骨骼阈值）即可提取骨骼等值面：

```
典型 CT 窗口设置（骨骼）:
  Window Center: +400 HU
  Window Width:  1500 HU
  → 映射范围: [-350, +1150] HU → [0, 1]
  → 皮质骨 isovalue ≈ 0.65
```

骨骼三维重建用于：
- 手术规划（术前虚拟手术）
- 3D 打印骨骼模型
- 骨折诊断与分析

### 器官三维重建

MRI 软组织成像可提取：
- 脑部灰质/白质界面（用于神经外科导航）
- 心脏心肌（心脏 MRI）
- 肝脏、肾脏等器官轮廓

### 肺部 CT 分析

利用 MC 提取肺野边界（空气 isovalue），用于：
- 肺结节检测与定量
- 新冠肺炎玻璃样变评估
- 肺功能计算（体积测量）

---

## Phong 光照模型

本模块使用 Blinn-Phong 光照模型渲染等值面：

### 顶点着色器

```glsl
gl_Position = uMVP * vec4(aPos, 1.0);
vFragPos    = (uModel * vec4(aPos, 1.0)).xyz;
vNormal     = normalize(uNormal * aNormal);
```

注意 `uNormal = transpose(inverse(uModel))` 保证非均匀缩放下法线方向正确。

### 片元着色器

```glsl
vec3 N = normalize(vNormal);
vec3 L = normalize(uLightPos - vFragPos);
vec3 V = normalize(uViewPos  - vFragPos);
vec3 H = normalize(L + V);  // 半向量

float diff = max(abs(dot(N, L)), 0.0);   // 两面光照（abs）
float spec = pow(max(dot(N, H), 0.0), 64.0);

vec3 color = ambient + diff*uMeshColor + spec*vec3(1.0);
```

使用 `abs(dot(N, L))` 而非 `max(dot, 0)` 实现**两面渲染**，因为等值面内侧法线指向内部，若不取绝对值会完全变黑。

### 边缘光（Rim Light）

```glsl
float rim = 1.0 - max(dot(N, V), 0.0);
rim = pow(rim, 3.0) * 0.3;
color += rim * vec3(0.4, 0.6, 1.0);
```

为等值面边缘添加蓝色轮廓光，使等值面轮廓更清晰，这在医学可视化中常用于突出解剖结构边界。

---

## 扩展：体数据来源

本模块使用合成高斯球数据：

```cpp
auto gauss = [&](float cx, float cy, float cz, float r) {
    for each voxel:
        float d2 = distance^2 to (cx, cy, cz);
        vol[voxel] += exp(-d2 / r^2);
};
```

实际应用中，体数据来自：
1. **DICOM 文件**（医学影像标准格式）—— 见 Module 11
2. **NIfTI 格式**（神经影像分析）
3. **原始二进制文件**（.raw）：直接按宽×高×深读取
4. **HDF5 格式**（大规模科学数据）

---

## 练习题

### 练习 1：实现面法线渲染模式

在 ImGui 中添加复选框，切换"面法线"和"梯度法线"两种模式。
- 面法线：`cross(v1-v0, v2-v0)` 归一化
- 梯度法线：本模块当前实现
- 对比两种模式的视觉效果

**提示**：需要在 Mesh 结构体中添加 `useFaceNormals` 模式，或在 marchingCubes 增加参数。

### 练习 2：添加网格线（Wireframe）模式

使用 `glPolygonMode(GL_FRONT_AND_BACK, GL_LINE)` 切换到线框渲染，显示三角形网格结构。
- ImGui 复选框控制
- 思考：等值面平滑区域三角形密度是否均匀？

**提示**：线框模式下深度偏移（`glPolygonOffset`）可避免 Z-fighting。

### 练习 3：多等值面提取

修改代码，同时提取两个等值面（如 isovalue=0.3 和 isovalue=0.6），分别用不同颜色渲染：
- 外层等值面：半透明蓝色（需要开启混合：`glEnable(GL_BLEND)`）
- 内层等值面：不透明红色

**提示**：先渲染不透明物体，后渲染半透明物体，并开启背面剔除。

### 练习 4：性能测量

在 ImGui 中显示 MC 重建耗时（使用 `std::chrono`）：
```cpp
auto t0 = std::chrono::high_resolution_clock::now();
mesh = marchingCubes(vol, W, H, D, isovalue);
auto t1 = std::chrono::high_resolution_clock::now();
float ms = std::chrono::duration<float, std::milli>(t1-t0).count();
```

然后比较不同体数据尺寸（32³、64³、128³）的重建时间，分析算法复杂度是否符合 O(N³)。

### 练习 5：实现等值面平滑

标准 MC 产生的网格可能较粗糙，实现 Laplacian 平滑：

```
for each vertex v:
    v_new = (1-λ) * v + λ * average(neighbors)
```

注意：需要先建立顶点邻接关系（从 indices 推导出相邻顶点列表）。平滑可能使等值面偏离原始值，是精度与平滑度之间的权衡。

---

## 参考文献

1. Lorensen, W.E. & Cline, H.E. (1987). "Marching Cubes: A High Resolution 3D Surface Construction Algorithm." *SIGGRAPH '87 Computer Graphics*, 21(4), 163-169.
2. Bourke, P. (1994). "Polygonising a Scalar Field." http://paulbourke.net/geometry/polygonise/
3. Chernyaev, E.V. (1995). "Marching Cubes 33: Construction of Topologically Correct Isosurfaces." CERN Technical Report.
4. Nielson, G.M. & Hamann, B. (1991). "The Asymptotic Decider: Resolving the Ambiguity in Marching Cubes." *IEEE Visualization '91*, 83-91.
5. Lewiner, T. et al. (2003). "Efficient Implementation of Marching Cubes Cases with Topological Guarantees." *Journal of Graphics Tools*, 8(2), 1-15.
6. Kindlmann, G. (2003). "Superquadric Tensor Glyphs." *IEEE VGTC Symposium on Visualization*.

---

*Module 07 完。下一模块：Module 08 — MPR 多平面重建查看器*
