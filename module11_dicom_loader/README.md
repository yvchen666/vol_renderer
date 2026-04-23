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

---

## 7. 实现架构

### 7.1 文件结构

```
module11_dicom_loader/
├── CMakeLists.txt
├── include/
│   ├── dicom_loader.h    # DicomSlice, VolumeData, DicomSeries
│   └── shepp_logan.h     # generateSheppLogan(int N)
├── src/
│   ├── dicom_loader.cpp  # DICOM 标签解析、HU 转换、切片排序
│   ├── shepp_logan.cpp   # 10 椭球体叠加生成 Phantom
│   └── main.cpp          # DVR 显示，命令行加载 DICOM 或自动 Phantom
├── shaders/
│   ├── dicom.vert
│   └── dicom.frag        # TF 查表 + Over 合成
└── README.md
```

### 7.2 关键类说明

**DicomSlice**：表示单张 DICOM 文件（通常是一张 2D 图像）：
- 存储关键元数据（Rows, Cols, PixelSpacing, SliceLocation, RescaleSlope/Intercept）
- 原始像素数据 `std::vector<int16_t>`（存储值，需通过 toHU() 转换）

**DicomSeries**：管理一个序列（通常是一个 CT 检查的所有切片）：
- `loadDirectory(dir)`：扫描目录中所有 .dcm 文件，排序后加载
- `toVolumeData(huMin, huMax)`：转换为归一化 [0,1] 的 3D 体数据

**VolumeData**：3D 体数据容器：
- 存储归一化密度数组，含体素间距（spacingX/Y/Z，毫米单位）
- `uploadTexture()`：上传为 GL_R32F 3D 纹理，考虑各向异性间距

### 7.3 Shepp-Logan Phantom 参数表

经典 Shepp-Logan 头颅 Phantom 由 10 个椭球体叠加定义：

| 椭球体 | 中心 (x,y,z) | 半径 (a,b,c) | 衰减值 | 描述 |
|--------|-------------|-------------|--------|------|
| 1 | (0, 0, 0) | (0.69, 0.92, 0.81) | 2.0 | 头骨外廓 |
| 2 | (0, 0, 0) | (0.6624, 0.874, 0.78) | -0.98 | 颅内空气 |
| 3 | (-0.22, 0, -0.25) | (0.41, 0.16, 0.21) | -0.02 | 脑室 |
| 4 | (0.22, 0, -0.25) | (0.31, 0.11, 0.22) | -0.02 | 脑室 |
| 5 | (0, 0.35, -0.25) | (0.21, 0.25, 0.41) | 0.02 | 组织 |
| 6 | (0, 0.1, -0.25) | (0.046, 0.046, 0.05) | 0.02 | 脑结构 |
| 7 | (-0.08, -0.65, -0.25) | (0.046, 0.023, 0.05) | 0.01 | 细小结构 |
| 8 | (0.06, -0.65, -0.25) | (0.046, 0.023, 0.05) | 0.01 | 细小结构 |
| 9 | (0.06, -0.105, -0.625) | (0.056, 0.04, 0.1) | 0.02 | 颅底 |
| 10 | (0, 0.1, 0.625) | (0.056, 0.056, 0.1) | -0.02 | 颅顶 |

**椭球体方程**：`(x-cx)²/a² + (y-cy)²/b² + (z-cz)²/c² ≤ 1` 时该点为内部，累加衰减值。

---

## 8. 关键代码解析

### 8.1 DICOM Tag 解析

```cpp
// 读取一个 Data Element：(group, element, VR, length, value)
bool readDataElement(FILE* fp, uint16_t& group, uint16_t& elem,
                     std::vector<uint8_t>& value) {
    // 读取 Tag（4字节：group 2字节 + element 2字节，Little Endian）
    if (fread(&group, 2, 1, fp) != 1) return false;
    if (fread(&elem,  2, 1, fp) != 1) return false;

    char vr[3] = {0};
    uint32_t length = 0;

    // 判断显式 VR：读取 2 字节，检查是否为可见 ASCII 字符
    fread(vr, 2, 1, fp);
    if (isalpha(vr[0]) && isalpha(vr[1])) {
        // 显式 VR
        std::string vrStr(vr, 2);
        if (vrStr == "OB" || vrStr == "OW" || vrStr == "SQ" ||
            vrStr == "UN" || vrStr == "UT" || vrStr == "UC") {
            uint16_t reserved; fread(&reserved, 2, 1, fp);  // 跳过保留字节
            fread(&length, 4, 1, fp);                         // 4字节长度
        } else {
            uint16_t len16; fread(&len16, 2, 1, fp);
            length = len16;
        }
    } else {
        // 隐式 VR：2字节 VR 实际上是长度的低16位
        uint16_t len_lo = *(uint16_t*)vr;
        uint16_t len_hi; fread(&len_hi, 2, 1, fp);
        length = (uint32_t)len_hi << 16 | len_lo;
    }

    value.resize(length);
    fread(value.data(), 1, length, fp);
    return true;
}
```

### 8.2 关键 Tag 提取

```cpp
// 常用 Tag 值提取辅助函数
float parseDS(const std::vector<uint8_t>& v) {
    // DS (Decimal String)：ASCII 字符串表示的浮点数
    std::string s(v.begin(), v.end());
    return std::stof(s);
}

int16_t parseInt16(const std::vector<uint8_t>& v) {
    // SS (Signed Short)：2字节有符号整数，Little Endian
    return *(int16_t*)v.data();
}

// Tag 分发
if (group == 0x0028 && elem == 0x0010)  // Rows
    slice.rows = parseInt16(value);
else if (group == 0x0028 && elem == 0x0011)  // Columns
    slice.cols = parseInt16(value);
else if (group == 0x0028 && elem == 0x1052)  // Rescale Intercept
    slice.rescaleIntercept = parseDS(value);
```

### 8.3 Shepp-Logan Phantom 生成

```cpp
std::vector<float> generateSheppLogan(int N) {
    std::vector<float> data(N*N*N, 0.0f);
    
    // 10 个椭球体参数 {cx, cy, cz, a, b, c, attenuation}
    static const float ellipsoids[][7] = {
        { 0,     0,     0,     0.6900f, 0.9200f, 0.8100f,  2.00f },
        { 0,     0,     0,     0.6624f, 0.8740f, 0.7800f, -0.98f },
        // ... 10个
    };
    
    for (int z = 0; z < N; ++z)
    for (int y = 0; y < N; ++y)
    for (int x = 0; x < N; ++x) {
        // 归一化坐标 [-1, 1]
        float nx = (float)x/(N-1)*2-1;
        float ny = (float)y/(N-1)*2-1;
        float nz = (float)z/(N-1)*2-1;
        
        float val = 0.0f;
        for (auto& e : ellipsoids) {
            float dx = nx - e[0], dy = ny - e[1], dz = nz - e[2];
            // 椭球方程：内部返回 ≤ 1
            if (dx*dx/(e[3]*e[3]) + dy*dy/(e[4]*e[4]) + dz*dz/(e[5]*e[5]) <= 1.0f)
                val += e[6];
        }
        data[z*N*N + y*N + x] = val;
    }
    
    // 归一化到 [0,1]
    float minV = *std::min_element(data.begin(), data.end());
    float maxV = *std::max_element(data.begin(), data.end());
    for (auto& v : data) v = (v - minV) / (maxV - minV);
    return data;
}
```

---

## 9. 调用时序图

```mermaid
sequenceDiagram
    participant Main as main.cpp
    participant DS as DicomSeries
    participant SL as SheppLogan
    participant GL as OpenGL

    alt 提供了 DICOM 目录
        Main->>DS: loadDirectory(argv[1])
        DS->>DS: 扫描 .dcm 文件，排序
        loop 每个 .dcm 文件
            DS->>DS: DicomSlice::load(path)
            DS->>DS: 解析 Preamble + Tag 序列
            DS->>DS: 提取 Rows, Cols, PixelSpacing 等
            DS->>DS: 读取 PixelData
        end
        DS->>Main: toVolumeData(huMin, huMax)
        DS->>DS: HU 归一化，切片组装为 3D 数组
    else 无 DICOM 数据
        Main->>SL: generateSheppLogan(N)
        SL->>SL: 10 椭球体叠加计算
        SL->>Main: 归一化 float 数组
    end

    Main->>GL: glCreateTextures(GL_TEXTURE_3D)
    Main->>GL: glTextureStorage3D(GL_R32F)
    Main->>GL: glTextureSubImage3D

    loop 每帧渲染
        Main->>GL: 绑定纹理，设置 uniform
        Main->>GL: DrawArrays → DVR
        Main->>GL: ImGui 显示元数据
    end
```

---

## 10. 常见坑

**坑1：字节序问题（Little Endian vs Big Endian）**

症状：像素值全错，图像显示为噪声。原因：DICOM 标准默认使用 Little Endian（除了极少数旧格式），但某些早期 DICOM 文件或特定传输语法使用 Big Endian（Transfer Syntax UID = 1.2.840.10008.1.2.2）。
修复：检查 Transfer Syntax UID（Tag 0002,0010），如果是 Big Endian，逐字节交换 int16 数组。

**坑2：隐式 VR 检测失败**

症状：解析半途崩溃，或错误跳过了关键 Tag。原因：隐式 VR 中没有 2 字节的 VR 字段，两字节都是长度的一部分；如果错误地把隐式 VR 当显式处理，长度字段偏移 2 字节，导致后续全部错位。
修复：通过 Transfer Syntax UID 判断是否显式 VR。默认传输语法（1.2.840.10008.1.2）是隐式 VR Little Endian。

**坑3：压缩像素数据（JPEG/RLE）**

症状：PixelData 读取后像素值完全不对，尺寸也不匹配。原因：DICOM 支持多种像素数据压缩（JPEG Baseline、JPEG-LS、RLE）。本模块只支持未压缩格式。
修复：检查 Tag (0002,0010) Transfer Syntax UID。如果不是 1.2.840.10008.1.2.x（无压缩系列），给出错误提示，建议使用 dcmtk 解压。

**坑4：Pixel Data 奇数长度 Padding**

症状：PixelData 长度比 rows×cols×2 大 1 字节，导致最后一个像素被截断。原因：DICOM 规定所有 Data Element 的 Value Length 必须为偶数，奇数长度时补 0 字节。
修复：读取 pixelData 时使用 `min(value.size(), (size_t)rows*cols*2)` 而不是假设 `value.size() == rows*cols*2`。

**坑5：多帧 DICOM（Multi-frame）**

症状：预期是多个文件但实际整个序列在一个文件中，loadDirectory 只找到一个文件。原因：某些 CT 设备输出多帧 DICOM（Tag 0028,0008 Number of Frames），一个文件包含所有切片。
修复：检查 Number of Frames，如果 > 1，在 DicomSlice::load() 中提取所有帧为独立切片。

**坑6：Instance Number vs Slice Location 排序**

症状：重建的 3D 体数据层次顺序错乱。原因：切片排序有两种依据：Tag (0020,0013) Instance Number（序号，可能不连续）和 Tag (0020,1041) Slice Location（毫米位置，最可靠）。
修复：优先使用 Slice Location 排序；如果没有该 Tag，退而使用 Instance Number；最后才按文件名字母顺序。

**坑7：缺少 DICOM 前缀验证**

症状：程序尝试解析普通 JPEG/PNG 文件（可能与 .dcm 文件混在同一目录），导致崩溃。原因：没有验证文件头的 DICOM Magic "DICM"（偏移 128 处）。
修复：文件开头读 132 字节，检查 bytes[128..131] == "DICM"，否则跳过该文件。

**坑8：HU 范围外的裁剪**

症状：CT 骨骼（>1000 HU）在归一化后全部被裁剪为 1.0，失去内部结构。原因：toVolumeData 的 huMax 默认值不够大，或者裁剪公式错误。
修复：根据实际数据调整 huMin/huMax 范围；医学数据通常 [-1024, 3072]，覆盖所有临床 HU 值。

---

## 11. 练习题

### 练习 1：真实 DICOM 目录加载

如果已有测试 DICOM 数据（可从 The Cancer Imaging Archive 下载免费数据集），实现完整的 loadDirectory 功能，验证本模块能正确加载并显示真实 CT 数据。观察与 Shepp-Logan Phantom 的视觉差异。

### 练习 2：患者信息面板

从 DicomSeries 中提取并在 ImGui 中显示患者信息：PatientName、StudyDate、Modality、SeriesDescription、体素间距、数据尺寸。

### 练习 3：多帧 DICOM 支持

修改 DicomSlice::load() 支持多帧 DICOM（Number of Frames > 1），确保单个多帧文件和多个单帧文件都能正确处理。

### 练习 4：HU 值直方图

计算加载后体数据的 HU 值分布直方图，在 ImGui 中使用 PlotHistogram 显示。直方图有助于选择合适的 Window/Level 设置。

### 练习 5：导出 PNG 切片

在轴位视图中，按下 S 键将当前切片导出为 PNG 文件（使用 stb_image_write.h），文件名包含切片位置和患者 ID。

---

## 12. 延伸阅读

| 资料 | 说明 |
|------|------|
| DICOM Standard Part 5 | Data Structures and Encoding（标签、VR、传输语法） |
| DICOM Standard Part 6 | Data Dictionary（完整Tag列表，7000+条目） |
| [dcmtk](https://dicom.offis.de/dcmtk.php.en) | 工业级 DICOM 工具包（C++） |
| [orthanc](https://www.orthanc-server.com/) | 开源 DICOM 服务器，含 REST API |
| [TCIA](https://www.cancerimagingarchive.net/) | The Cancer Imaging Archive，免费 DICOM 数据集 |
| Shepp & Logan (1974) *The Fourier Reconstruction of a Head Section* | Phantom 原始论文 |
| Hounsfield G.N. (1980) Nobel Lecture | CT 发明人诺贝尔奖演讲，HU 值历史 |

