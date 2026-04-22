#pragma once
#include <vector>
#include <cstdint>
#include <glad/gl.h>
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────────────────────
// Mesh — GPU-ready triangle mesh produced by Marching Cubes
// ─────────────────────────────────────────────────────────────────────────────
struct Mesh {
    std::vector<glm::vec3> vertices;
    std::vector<glm::vec3> normals;
    std::vector<uint32_t>  indices;

    GLuint vao = 0;
    GLuint vbo = 0;   // vertex positions
    GLuint nbo = 0;   // vertex normals
    GLuint ebo = 0;   // index buffer

    // Upload CPU data to GPU buffers. Recreates buffers if already exist.
    void upload();

    // Draw with currently bound shader (assumes vao is bound via this call).
    void draw() const;

    // Free CPU and GPU resources.
    void clear();

    bool empty() const { return indices.empty(); }
    size_t triangleCount() const { return indices.size() / 3; }
};

// ─────────────────────────────────────────────────────────────────────────────
// marchingCubes — extract isosurface from a scalar volume
//
//   vol      : flat array of scalars, row-major order [x + W*(y + H*z)]
//   W,H,D    : volume dimensions in voxels
//   isovalue : threshold value in [0,1]
//
// Returns a Mesh with interleaved vertex/normal data and an index buffer.
// CPU-only; call mesh.upload() afterwards to push to GPU.
// ─────────────────────────────────────────────────────────────────────────────
Mesh marchingCubes(const std::vector<float>& vol,
                   int W, int H, int D,
                   float isovalue);

// Lookup tables (defined in marching_cubes.cpp)
extern const int edgeTable[256];
extern const int triTable[256][16];
