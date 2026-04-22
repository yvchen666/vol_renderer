#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <glad/gl.h>

// ---------------------------------------------------------------------------
// A single DICOM slice (one .dcm file = one 2D image)
// ---------------------------------------------------------------------------
struct DicomSlice {
    int   rows      = 0;
    int   cols      = 0;
    float sliceLocation   = 0.0f;   // Tag (0020,1041) Instance Number or SliceLoc
    float pixelSpacingX   = 1.0f;   // Tag (0028,0030) PixelSpacing[col]
    float pixelSpacingY   = 1.0f;   // Tag (0028,0030) PixelSpacing[row]
    float sliceThickness  = 1.0f;   // Tag (0018,0050)
    float rescaleIntercept = -1024.0f; // Tag (0028,1052)
    float rescaleSlope    = 1.0f;   // Tag (0028,1053)

    std::string patientName;  // Tag (0010,0010)
    std::string studyDate;    // Tag (0008,0020)
    std::string modality;     // Tag (0008,0060)
    std::string seriesDesc;   // Tag (0008,103E)

    // Raw pixel data (stored pixels, before rescale)
    std::vector<int16_t> pixelData;

    // Convert to Hounsfield Units
    float toHU(int16_t stored) const {
        return float(stored) * rescaleSlope + rescaleIntercept;
    }

    bool load(const std::string& path);
};

// ---------------------------------------------------------------------------
// A volume assembled from multiple DICOM slices
// ---------------------------------------------------------------------------
struct VolumeData {
    int   width   = 0;
    int   height  = 0;
    int   depth   = 0;
    float spacingX = 1.0f;  // mm per voxel in X
    float spacingY = 1.0f;  // mm per voxel in Y
    float spacingZ = 1.0f;  // mm per voxel in Z (slice thickness)
    std::vector<float> data; // normalized [0,1]

    std::string patientName;
    std::string studyDate;
    std::string modality;
    std::string seriesDesc;

    // Upload to GPU and return texture ID
    GLuint uploadTexture() const;
};

// ---------------------------------------------------------------------------
// DICOM Series: load and sort a directory of .dcm files
// ---------------------------------------------------------------------------
struct DicomSeries {
    std::vector<DicomSlice> slices;

    // Returns true if at least one slice was successfully loaded
    bool loadDirectory(const std::string& dir);

    // Assemble slices into a 3D volume; HU mapped to [0,1] via window/level
    VolumeData toVolumeData(float huMin = -1000.0f, float huMax = 3000.0f) const;
};
