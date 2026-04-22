# Module 11 — DICOM 文件加载与医学图像体绘制

## 概述

DICOM（Digital Imaging and Communications in Medicine）是医学影像的国际标准格式，用于 CT、MRI、PET、超声等所有医学成像设备。本模块实现一个轻量级 DICOM 解析器（不依赖 DCMTK 等重型库），并通过体绘制渲染真实 CT 数据或 Shepp-Logan 头颅模型。

---

## 1. 为什么医学影像使用 DICOM

### 1.1 历史背景

1985 年以前，各医疗设备厂商使用私有格式，导致数据无法互通。ACR（美国放射学院）与 NEMA（国家电气制造商协会）联合制定了 ACR-NEMA 标准，1993 年演进为 DICOM 3.0，成为全球医学影像的通用语言。

### 1.2 DICOM 的核心价值

```
传统问题：
  Siemens CT → 私有格式 A → 只能 Siemens 工作站读取
  GE CT      → 私有格式 B → 只能 GE 工作站读取
  ↓ 跨院数据交换困难

DICOM 解决方案：
  Siemens CT → DICOM → 任何 DICOM 查看器
  GE CT      → DICOM → 任何 DICOM 查看器
  Philips MRI→ DICOM → 任何 DICOM 查看器
```

DICOM 不仅定义文件格式，还定义：
- **网络协议**（DIMSE，基于 TCP/IP）
- **工作流程**（WORKLIST, MPPS）
- **安全规范**（TLS, 数字签名）
- **结构化报告**（SR）
- **图像标注**（Presentation State）

---

## 2. DICOM 文件结构

### 2.1 总体布局

```
DICOM 文件结构：

 偏移 0      128 bytes
┌──────────────────────────────────────────────┐
│  Preamble（前导码，128字节，通常为零填充）      │
│  用途：兼容旧 ACR-NEMA 文件（忽略该区域）      │
├──────────────────────────────────────────────┤
│  DICOM Magic: "DICM"（4字节 ASCII）           │
│  偏移 128: 0x44 0x49 0x43 0x4D                │
├──────────────────────────────────────────────┤
│  File Meta Information（文件元信息）           │
│  Group (0002,xxxx) 的数据元素集合             │
│  包含：传输语法UID、SOP类UID 等               │
├──────────────────────────────────────────────┤
│  Dataset（数据集）                            │
│  所有其他 Group 的数据元素                    │
│  按 (Group, Element) 升序排列                 │
│  包含：患者信息、图像参数、像素数据           │
└──────────────────────────────────────────────┘
```

### 2.2 数据元素格式

每个数据元素由以下部分组成：

```
显式 VR（Explicit Value Representation）：

 字节偏移  大小   含义
 ────────  ────   ────────────────────────────────
    0       2     Group Number（小端 uint16）
    2       2     Element Number（小端 uint16）
    4       2     VR（Value Representation，2 ASCII）
    6       2     Length（如果 VR 是短格式）
    4+8     4     Reserved(2) + Length(4)（长格式 VR）
    ...     N     Value（N = Length 字节）

示例（Tag 0028,0010 = Rows = 512）：
  28 00  ← Group 0x0028（小端）
  10 00  ← Element 0x0010
  55 53  ← VR = "US"（Unsigned Short）
  02 00  ← Length = 2
  00 02  ← Value = 0x0200 = 512
```

**隐式 VR（Implicit VR）**（旧格式）：
```
    0       2     Group Number
    2       2     Element Number
    4       4     Length（无 VR 字段）
    8       N     Value
```

---

## 3. 关键标签表

| Tag (组, 元素) | VR | 含义 | 示例值 |
|---------------|----|------|--------|
| (0008,0020) | DA | Study Date | "20231115" |
| (0008,0060) | CS | Modality | "CT" |
| (0008,103E) | LO | Series Description | "CHEST_HR" |
| (0010,0010) | PN | Patient Name | "SMITH^JOHN" |
| (0010,0020) | LO | Patient ID | "P12345" |
| (0018,0050) | DS | Slice Thickness (mm) | "1.5" |
| (0018,0088) | DS | Spacing Between Slices | "1.5" |
| (0020,0013) | IS | Instance Number | "45" |
| (0020,1041) | DS | Slice Location | "-23.5" |
| (0028,0010) | US | Rows | 512 |
| (0028,0011) | US | Columns | 512 |
| (0028,0030) | DS | Pixel Spacing | "0.703125\\0.703125" |
| (0028,0100) | US | Bits Allocated | 16 |
| (0028,0101) | US | Bits Stored | 12 |
| (0028,1052) | DS | Rescale Intercept | "-1024" |
| (0028,1053) | DS | Rescale Slope | "1" |
| (7FE0,0010) | OW | Pixel Data | [raw bytes] |

### 3.1 Tag 编码规则

- **Group** 为偶数：标准 DICOM 属性
- **Group** 为奇数：私有（厂商自定义）属性
- Group 0x0002：文件元信息（总是显式 VR LE）
- Group 0x0004：目录记录（DICOMDIR）
- Group 0x0008：标识信息
- Group 0x0010：患者信息
- Group 0x0018：采集参数
- Group 0x0020：关系信息
- Group 0x0028：图像参数
- Group 0x7FE0：像素数据

---

## 4. Value Representation（VR）解码

VR 告知数据的类型和编码方式：

| VR | 名称 | 描述 | 示例 |
|----|------|------|------|
| AE | Application Entity | 最多16字符，设备名 | "MY_SCANNER" |
| AS | Age String | "nnnW/M/Y" | "045Y" |
| CS | Code String | 最多16字符，大写，不含空格 | "CT" |
| DA | Date | "YYYYMMDD" | "20231115" |
| DS | Decimal String | 最多16字符的浮点数字符串 | "1.5" |
| IS | Integer String | 最多12字符的整数字符串 | "45" |
| LO | Long String | 最多64字符 | "CHEST_HR" |
| OB | Other Byte | 未解释的字节流 | [binary] |
| OW | Other Word | 未解释的16位字流 | [binary] |
| PN | Person Name | "姓^名^中间名^前缀^后缀" | "SMITH^JOHN" |
| SH | Short String | 最多16字符 | "HIGH_RES" |
| SQ | Sequence | 嵌套数据集序列 | [nested items] |
| SS | Signed Short | 2字节有符号整数 | int16_t |
| UI | Unique Identifier | UID（最多64字符） | "1.2.840...." |
| UL | Unsigned Long | 4字节无符号整数 | uint32_t |
| US | Unsigned Short | 2字节无符号整数 | uint16_t |

### 4.1 DS（Decimal String）解析注意事项

```cpp
// DS 可能含有前导/尾随空格（需要 trim）
// DS 可能是多值（用 '\' 分隔）
// 例：PixelSpacing = "0.703125\0.703125"

std::string dsValue = "0.703125\\0.703125";
size_t sep = dsValue.find('\\');
float row_spacing = std::stof(dsValue.substr(0, sep));
float col_spacing = std::stof(dsValue.substr(sep + 1));
```

### 4.2 PN（Person Name）格式

```
格式：Family^Given^Middle^Prefix^Suffix
示例：SMITH^JOHN^A^DR^JR

理想化名字：WANG^XIAOMING
日文名字（汉字^假名^罗马字）：山田^やまだ^Yamada
```

---

## 5. Hounsfield Unit（HU）定义

### 5.1 物理定义

CT 扫描测量 X 射线衰减系数 μ。HU 将其归一化到以水为参考的相对刻度：

```
HU = (μ_tissue - μ_water) / μ_water × 1000

其中：
  μ_water ≈ 0.020 cm⁻¹（水在典型 CT 能量下）
  μ_air   ≈ 0.000 cm⁻¹
```

### 5.2 存储像素到 HU 的转换

DICOM 存储的是缩放后的整数值，需通过 Rescale 参数转换：

```
HU = StoredPixel × RescaleSlope + RescaleIntercept

典型值：
  RescaleSlope     = 1.0
  RescaleIntercept = -1024.0

示例：
  StoredPixel = 424 → HU = 424 × 1.0 + (-1024) = -600
  StoredPixel = 1024 → HU = 1024 - 1024 = 0（水）
```

### 5.3 组织密度对照表

| 组织 | HU 范围 | 颜色（典型显示） |
|------|---------|----------------|
| 空气 | -1000 | 黑色 |
| 肺 | -700 ~ -500 | 深灰 |
| 脂肪 | -120 ~ -80 | 深灰 |
| 水 | 0 ± 10 | 灰色 |
| 软组织 | +20 ~ +80 | 灰色 |
| 肌肉 | +40 ~ +60 | 中灰 |
| 增强血管 | +100 ~ +300 | 亮灰 |
| 松质骨 | +100 ~ +400 | 亮白 |
| 皮质骨 | +400 ~ +1000 | 白色 |
| 金属植入物 | +1000 ~ +3000 | 极亮白（伪影） |

### 5.4 窗宽/窗位（Window/Level）

CT 图像通常使用 **窗宽（Window Width）** 和 **窗位（Window Center/Level）** 来映射 HU 到显示灰度：

```
显示灰度 = (HU - (WL - WW/2)) / WW

常用预设：
  脑窗：WW=80,  WL=40    → 显示 0~80 HU
  肺窗：WW=1500, WL=-600  → 显示 -1350~150 HU
  骨窗：WW=2000, WL=300   → 显示 -700~1300 HU
```

---

## 6. Shepp-Logan Phantom 数学模型

### 6.1 原始 2D 模型

Shepp-Logan Phantom 由 10 个叠加的椭圆组成（在 3D 中为椭球）：

```
对每个体素 (x, y, z)，计算所有包含该点的椭球密度之和：

density(x,y,z) = Σᵢ ρᵢ × [inside ellipsoid i]

椭球判断：
  令 x' = cos(θ)·(x-cx) + sin(θ)·(y-cy)
     y' = -sin(θ)·(x-cx) + cos(θ)·(y-cy)
     z' = z - cz

  inside = ((x'/a)² + (y'/b)² + (z'/c)² ≤ 1)
```

### 6.2 10 个椭球参数

| # | cx | cy | cz | a | b | c | θ° | ρ | 代表 |
|---|----|----|-----|-----|------|------|-----|------|------|
| 0 | 0 | 0 | 0 | 0.69 | 0.92 | 0.9 | 0 | +2.00 | 颅骨外壳 |
| 1 | 0 | -0.0184 | 0 | 0.6624 | 0.874 | 0.88 | 0 | -0.98 | 大脑 |
| 2 | 0.22 | 0 | 0 | 0.11 | 0.31 | 0.21 | -18 | -0.02 | 右眼眶 |
| 3 | -0.22 | 0 | 0 | 0.16 | 0.41 | 0.22 | +18 | -0.02 | 左眼眶 |
| 4 | 0 | 0.35 | 0 | 0.21 | 0.25 | 0.35 | 0 | +0.01 | 脑室 |
| 5-9 | 各处 | | | 小 | | | | 0.01 | 小细节 |

### 6.3 密度叠加规则

负的 ρ 值表示"从外部椭球中挖去"，模拟低密度区域：
```
颅骨外壳（ρ=+2.0）
  - 大脑区域（ρ=-0.98）→ 净密度 ≈ 1.02（脑组织）
    - 脑室（ρ=+0.01）→ 净密度 ≈ 1.03（脑室壁）
```

---

## 7. DICOM 解析流程图

```mermaid
flowchart TD
    A[打开 .dcm 文件] --> B{偏移128处\n= 'DICM'?}
    B -- 是 --> C[有 Meta Header\n跳过 128+4 字节]
    B -- 否 --> D[尝试隐式 VR 解析\n从偏移 0 开始]
    C --> E[读取 Group 0002\n确定传输语法]
    E --> F{传输语法是\n显式 VR LE?}
    F -- 是 --> G[显式 VR 解析模式]
    F -- 否 --> H[隐式 VR 解析模式]
    D --> H
    G --> I[循环读取数据元素]
    H --> I
    I --> J{Tag == 0028,0010?}
    J -- 是 --> K[记录 Rows]
    J -- 否 --> L{Tag == 7FE0,0010?}
    L -- 是 --> M[读取像素数据\n停止解析]
    L -- 否 --> N[记录其他元数据标签]
    K --> I
    N --> I
    M --> O[应用 Rescale:\nHU = Stored × Slope + Intercept]
    O --> P[归一化到 0-1:\nt = clamp\nHU-huMin / huMax-huMin]
    P --> Q[上传到 GL_TEXTURE_3D]
```

---

## 8. 注意事项

### 8.1 隐式 vs 显式 VR

```
如何判断是否为显式 VR：
1. 检查 Meta Header 中的 Transfer Syntax UID (0002,0010)：
   - "1.2.840.10008.1.2"     → 隐式 VR Little Endian（默认）
   - "1.2.840.10008.1.2.1"   → 显式 VR Little Endian（最常见）
   - "1.2.840.10008.1.2.1.99"→ 显式 VR Little Endian Deflated

2. 启发式检测（无 Meta Header 时）：
   读取前 6 字节，检查字节 4-5 是否是已知 VR 字符串
   若是 → 显式 VR
   若否 → 隐式 VR
```

### 8.2 字节序

几乎所有现代 DICOM 文件使用**小端（Little Endian）**。
大端（Big Endian，UID "1.2.840.10008.1.2.2"）已废弃但仍存在于旧设备。

### 8.3 压缩传输语法

```
压缩格式（本模块不支持）：
  - JPEG Baseline (1.2.840.10008.1.2.4.50)
  - JPEG Lossless (1.2.840.10008.1.2.4.70)
  - JPEG 2000 (1.2.840.10008.1.2.4.90)
  - JPEG-LS (1.2.840.10008.1.2.4.80)
  - RLE (1.2.840.10008.1.2.5)

压缩像素数据使用 "Encapsulated Format"：
  Tag (7FE0,0010) 的长度为 0xFFFFFFFF（未定义）
  后跟 Item (FFFE,E000) 序列
  最后是 Sequence Delimiter (FFFE,E0DD)
```

### 8.4 私有标签

Group 为奇数的标签是厂商私有的：
```
(0019,xxxx) — Siemens 私有参数
(0021,xxxx) — GE 私有参数
(2001,xxxx) — Philips 私有参数
```
解析时通常可以跳过私有标签。

### 8.5 像素数据位深度

```
常见配置：
  Bits Allocated (0028,0100) = 16
  Bits Stored    (0028,0101) = 12  (CT 典型，HU 范围 -1024~3071)
  High Bit       (0028,0102) = 11  (最高有效位位置)
  Pixel Representation (0028,0103) = 1  (有符号 = int16_t)

读取注意：
  uint16_t raw = pixelData[i];
  // 12-bit stored in 16-bit: 数值已经对齐到 low bits
  // 通常直接 reinterpret 为 int16_t 即可（Rescale 修正）
```

---

## 9. 多切片系列排序

```cpp
// 正确的排序方式（使用 Image Position Patient，不用 Instance Number）
// Tag (0020,0037) Image Orientation Patient — 确定扫描方向
// Tag (0020,0032) Image Position Patient — 切片的绝对坐标

// 简化版：用 Slice Location (0020,1041) 排序
std::sort(slices.begin(), slices.end(),
    [](const DicomSlice& a, const DicomSlice& b) {
        return a.sliceLocation < b.sliceLocation;
    });
```

---

## 10. 练习题

**练习 1**：扩展 `DicomSlice::load()`，支持读取 `(0020,0037) Image Orientation Patient` 和 `(0020,0032) Image Position Patient`，实现基于空间坐标的精确排序（比 SliceLocation 更可靠）。

**练习 2**：实现 Window/Level 调整——在 ImGui 中添加 "Window Width" 和 "Window Center" 滑块，实时更新传递函数使其只显示指定 HU 范围内的组织。

**练习 3**：添加对 **RLE 压缩像素数据** 的支持。DICOM RLE 是 PackBits 算法的变体，每个 segment 独立编码。参考 DICOM 标准 PS3.5 Annex G。

**练习 4**：实现 **MPR（多平面重建）** 视图——同时显示轴状面（Axial）、冠状面（Coronal）和矢状面（Sagittal）三个切面。提示：使用三个 2D 纹理采样，各自在不同平面上切割 3D 纹理。

**练习 5**：实现 **DICOMDIR** 文件解析——DICOMDIR 是目录记录文件，列出同一存储介质上所有 DICOM 文件的层次结构（Patient → Study → Series → Image）。

---

## 参考资料

- DICOM 标准：https://www.dicomstandard.org/current/
- DICOM PS3.5：数据结构与编码（VR、传输语法）
- DICOM PS3.6：数据字典（所有标准标签）
- Shepp & Logan (1974)，IEEE Trans. Nuclear Science 21(3):21-43
- dcm4che：开源 Java DICOM 库（参考实现）
- OHIF Viewer：基于 Web 的 DICOM 查看器（参考实现）
