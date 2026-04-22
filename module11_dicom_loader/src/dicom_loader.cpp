// dicom_loader.cpp — lightweight DICOM parser (no external library)
// Supports:
//   - Explicit VR Little Endian (most modern DICOM)
//   - Implicit VR Little Endian (older scanners)
//   - Key tags only: geometry, patient info, pixel data
//
// Does NOT support:
//   - JPEG/JPEG2000 compressed pixel data
//   - Big Endian transfer syntax
//   - Sequences (nested datasets)

#include "dicom_loader.h"
#include <glad/gl.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <cstdio>
#include <cmath>

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Low-level binary reading helpers
// ---------------------------------------------------------------------------
static uint16_t readU16(const uint8_t* p) {
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}
static uint32_t readU32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// ---------------------------------------------------------------------------
// DICOM tag = (group, element)
// ---------------------------------------------------------------------------
struct Tag {
    uint16_t group;
    uint16_t element;
    bool operator<(const Tag& o) const {
        if (group != o.group) return group < o.group;
        return element < o.element;
    }
    bool operator==(const Tag& o) const {
        return group == o.group && element == o.element;
    }
};

// ---------------------------------------------------------------------------
// DICOM element parsed from dataset
// ---------------------------------------------------------------------------
struct Element {
    Tag      tag;
    char     vr[3]; // null-terminated 2-char VR string
    uint32_t length;
    std::vector<uint8_t> value;

    std::string asString() const {
        return std::string(reinterpret_cast<const char*>(value.data()),
                           std::min((size_t)length, value.size()));
    }
    float asFloat() const {
        std::string s = asString();
        // DS (Decimal String) may be "1.5\\2.0" — take first value
        size_t sl = s.find('\\');
        if (sl != std::string::npos) s = s.substr(0, sl);
        try { return std::stof(s); } catch (...) { return 0.0f; }
    }
    float asFloat2() const {
        std::string s = asString();
        // DS with two values "rowSpacing\\colSpacing"
        size_t sl = s.find('\\');
        if (sl == std::string::npos) return asFloat();
        try { return std::stof(s.substr(sl + 1)); } catch (...) { return 0.0f; }
    }
    int16_t asI16(size_t offset = 0) const {
        if (offset + 2 > value.size()) return 0;
        int16_t v;
        memcpy(&v, value.data() + offset, 2);
        return v;
    }
    uint16_t asU16(size_t offset = 0) const {
        if (offset + 2 > value.size()) return 0;
        return readU16(value.data() + offset);
    }
};

// ---------------------------------------------------------------------------
// Parse a DICOM file into a list of elements
// Handles both explicit and implicit VR, skips meta header if present
// ---------------------------------------------------------------------------
static bool parseDicom(const std::string& path, std::vector<Element>& elements) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    f.seekg(0, std::ios::end);
    size_t fileSize = f.tellg();
    f.seekg(0);

    std::vector<uint8_t> buf(fileSize);
    f.read(reinterpret_cast<char*>(buf.data()), fileSize);
    if (!f) return false;

    size_t pos = 0;

    // Check 128-byte preamble + "DICM" magic
    bool hasMeta = false;
    if (fileSize >= 132) {
        if (buf[128] == 'D' && buf[129] == 'I' && buf[130] == 'C' && buf[131] == 'M') {
            hasMeta = true;
            pos = 132;
        }
    }

    // Determine if transfer syntax is explicit VR
    // Default: explicit VR Little Endian for files with meta header
    bool explicitVR = hasMeta;

    // Known VR strings (2 ASCII uppercase letters)
    auto isKnownVR = [](const char* vr) -> bool {
        static const char* known[] = {
            "AE","AS","AT","CS","DA","DS","DT","FL","FD",
            "IS","LO","LT","OB","OD","OF","OW","PN","SH",
            "SL","SQ","SS","ST","TM","UI","UL","UN","US","UT", nullptr
        };
        for (int i = 0; known[i]; ++i)
            if (memcmp(vr, known[i], 2) == 0) return true;
        return false;
    };

    // Process data elements
    while (pos + 4 <= fileSize) {
        Element e;
        e.tag.group   = readU16(buf.data() + pos);
        e.tag.element = readU16(buf.data() + pos + 2);
        pos += 4;

        // Item / sequence delimiters — skip
        if (e.tag.group == 0xFFFE) {
            uint32_t len = readU32(buf.data() + pos); pos += 4;
            pos += len;
            continue;
        }

        // Stop at pixel data tag for performance (will handle separately)
        bool isPixel = (e.tag.group == 0x7FE0 && e.tag.element == 0x0010);

        if (explicitVR && pos + 2 <= fileSize) {
            memcpy(e.vr, buf.data() + pos, 2);
            e.vr[2] = '\0';
            pos += 2;

            if (!isKnownVR(e.vr)) {
                // Fall back to implicit
                explicitVR = false;
                memcpy(e.vr, "UN", 2);
                e.length = readU32(buf.data() + pos - 2 + 0); // reinterpret
                pos += 2; // read remaining 2 bytes of the 4-byte length
                goto read_implicit;
            }

            // Long-form VR: OB OD OF OW SQ UC UN UR UT
            if (memcmp(e.vr,"OB",2)==0 || memcmp(e.vr,"OD",2)==0 ||
                memcmp(e.vr,"OF",2)==0 || memcmp(e.vr,"OW",2)==0 ||
                memcmp(e.vr,"SQ",2)==0 || memcmp(e.vr,"UC",2)==0 ||
                memcmp(e.vr,"UN",2)==0 || memcmp(e.vr,"UR",2)==0 ||
                memcmp(e.vr,"UT",2)==0) {
                pos += 2; // skip 2 reserved bytes
                if (pos + 4 > fileSize) break;
                e.length = readU32(buf.data() + pos); pos += 4;
            } else {
                if (pos + 2 > fileSize) break;
                e.length = readU16(buf.data() + pos); pos += 2;
            }
        } else {
            read_implicit:
            memcpy(e.vr, "UN", 2); e.vr[2] = '\0';
            if (pos + 4 > fileSize) break;
            e.length = readU32(buf.data() + pos); pos += 4;
        }

        // Undefined length (SQ / pixel data with fragments) — simplified: skip
        if (e.length == 0xFFFFFFFF) {
            // Skip until sequence delimiter
            while (pos + 8 <= fileSize) {
                uint16_t g = readU16(buf.data() + pos);
                uint16_t el= readU16(buf.data() + pos + 2);
                uint32_t l = readU32(buf.data() + pos + 4);
                pos += 8;
                if (g == 0xFFFE && el == 0xE0DD) break; // sequence delimiter
                if (l != 0xFFFFFFFF) pos += l;
            }
            continue;
        }

        if (pos + e.length > fileSize) break;

        if (isPixel) {
            // Copy pixel data
            e.value.assign(buf.data() + pos, buf.data() + pos + e.length);
            pos += e.length;
            elements.push_back(std::move(e));
            break; // stop after pixel data
        } else {
            e.value.assign(buf.data() + pos, buf.data() + pos + e.length);
            pos += e.length;
            elements.push_back(std::move(e));
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Find element by tag
// ---------------------------------------------------------------------------
static const Element* findTag(const std::vector<Element>& elems,
                               uint16_t group, uint16_t element) {
    for (const auto& e : elems)
        if (e.tag.group == group && e.tag.element == element) return &e;
    return nullptr;
}

// ---------------------------------------------------------------------------
// DicomSlice::load
// ---------------------------------------------------------------------------
bool DicomSlice::load(const std::string& path) {
    std::vector<Element> elems;
    if (!parseDicom(path, elems)) return false;

    auto get = [&](uint16_t g, uint16_t el) -> const Element* {
        return findTag(elems, g, el);
    };

    // Rows (0028,0010)
    if (auto* e = get(0x0028, 0x0010)) rows = e->asU16();
    // Cols (0028,0011)
    if (auto* e = get(0x0028, 0x0011)) cols = e->asU16();
    // Pixel Spacing (0028,0030) — DS "rowSpacing\colSpacing"
    if (auto* e = get(0x0028, 0x0030)) {
        pixelSpacingY = e->asFloat();
        pixelSpacingX = e->asFloat2();
    }
    // Slice Thickness (0018,0050)
    if (auto* e = get(0x0018, 0x0050)) sliceThickness = e->asFloat();
    if (sliceThickness <= 0.0f) sliceThickness = 1.0f;
    // Slice Location (0020,1041)
    if (auto* e = get(0x0020, 0x1041)) sliceLocation = e->asFloat();
    // Rescale Intercept (0028,1052)
    if (auto* e = get(0x0028, 0x1052)) rescaleIntercept = e->asFloat();
    // Rescale Slope (0028,1053)
    if (auto* e = get(0x0028, 0x1053)) rescaleSlope = e->asFloat();
    if (rescaleSlope == 0.0f) rescaleSlope = 1.0f;
    // Patient Name (0010,0010)
    if (auto* e = get(0x0010, 0x0010)) patientName = e->asString();
    // Study Date (0008,0020)
    if (auto* e = get(0x0008, 0x0020)) studyDate = e->asString();
    // Modality (0008,0060)
    if (auto* e = get(0x0008, 0x0060)) modality = e->asString();
    // Series Description (0008,103E)
    if (auto* e = get(0x0008, 0x103E)) seriesDesc = e->asString();

    // Pixel Data (7FE0,0010)
    if (auto* e = get(0x7FE0, 0x0010)) {
        size_t nPixels = size_t(rows) * cols;
        pixelData.resize(nPixels, 0);
        size_t copyBytes = std::min(nPixels * 2, (size_t)e->length);
        memcpy(pixelData.data(), e->value.data(), copyBytes);
    } else {
        return false; // no pixel data
    }

    return (rows > 0 && cols > 0 && !pixelData.empty());
}

// ---------------------------------------------------------------------------
// DicomSeries::loadDirectory
// ---------------------------------------------------------------------------
bool DicomSeries::loadDirectory(const std::string& dir) {
    slices.clear();
    if (!fs::exists(dir)) return false;

    for (const auto& entry : fs::directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = entry.path().extension().string();
        // Accept .dcm or no extension
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext != ".dcm" && ext != ".ima" && !ext.empty()) continue;

        DicomSlice sl;
        if (sl.load(entry.path().string())) {
            slices.push_back(std::move(sl));
        }
    }

    if (slices.empty()) return false;

    // Sort by slice location
    std::sort(slices.begin(), slices.end(),
              [](const DicomSlice& a, const DicomSlice& b) {
                  return a.sliceLocation < b.sliceLocation;
              });

    return true;
}

// ---------------------------------------------------------------------------
// DicomSeries::toVolumeData
// ---------------------------------------------------------------------------
VolumeData DicomSeries::toVolumeData(float huMin, float huMax) const {
    if (slices.empty()) return {};

    const DicomSlice& ref = slices.front();
    VolumeData vol;
    vol.width    = ref.cols;
    vol.height   = ref.rows;
    vol.depth    = int(slices.size());
    vol.spacingX = ref.pixelSpacingX;
    vol.spacingY = ref.pixelSpacingY;
    vol.spacingZ = ref.sliceThickness;
    vol.patientName = ref.patientName;
    vol.studyDate   = ref.studyDate;
    vol.modality    = ref.modality;
    vol.seriesDesc  = ref.seriesDesc;

    size_t total = size_t(vol.width) * vol.height * vol.depth;
    vol.data.resize(total, 0.0f);

    float range = huMax - huMin;
    if (range <= 0.0f) range = 1.0f;

    for (int z = 0; z < vol.depth; ++z) {
        const DicomSlice& sl = slices[z];
        int w = std::min(sl.cols, vol.width);
        int h = std::min(sl.rows, vol.height);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int16_t raw = sl.pixelData[y * sl.cols + x];
                float   hu  = sl.toHU(raw);
                float   norm = (hu - huMin) / range;
                norm = std::clamp(norm, 0.0f, 1.0f);
                vol.data[z * vol.width * vol.height + y * vol.width + x] = norm;
            }
        }
    }
    return vol;
}

// ---------------------------------------------------------------------------
// VolumeData::uploadTexture
// ---------------------------------------------------------------------------
GLuint VolumeData::uploadTexture() const {
    if (data.empty()) return 0;
    GLuint tex = 0;
    glCreateTextures(GL_TEXTURE_3D, 1, &tex);
    glTextureStorage3D(tex, 1, GL_R32F, width, height, depth);
    glTextureSubImage3D(tex, 0, 0, 0, 0,
                        width, height, depth,
                        GL_RED, GL_FLOAT, data.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
}
