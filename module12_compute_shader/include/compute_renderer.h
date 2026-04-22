#pragma once
#include <glad/gl.h>
#include <glm/glm.hpp>
#include <string>

// ---------------------------------------------------------------------------
// Simple orbit camera (same across modules)
// ---------------------------------------------------------------------------
struct OrbitCamera {
    float yaw   = 30.0f;
    float pitch = 20.0f;
    float dist  = 2.5f;
    glm::vec3 target{0.5f};

    glm::mat4 view() const;
    glm::mat4 proj(float aspect) const;
    glm::vec3 position() const;
};

// ---------------------------------------------------------------------------
// ComputeRenderer: ray casts the volume via a compute shader,
// writes RGBA result to an image2D, then blits to screen.
// ---------------------------------------------------------------------------
struct ComputeRenderer {
    GLuint computeProgram = 0;   // CS that writes to outputTex
    GLuint blitProgram    = 0;   // VS+FS that draws a fullscreen quad
    GLuint outputTex      = 0;   // GL_RGBA32F image2D
    GLuint blitVAO        = 0;   // empty VAO for fullscreen triangle

    int width  = 0;
    int height = 0;

    // Tile-based progressive rendering state
    int tileX = 0, tileY = 0;   // current tile position (in tiles)
    int tilesPerFrame = 4;       // how many tiles to update per frame

    void init(int w, int h);
    void render(GLuint volTex, GLuint tfTex,
                const OrbitCamera& cam,
                float stepSize,
                int workgroupSize);
    void resize(int w, int h);
    ~ComputeRenderer();

private:
    void createOutputTexture(int w, int h);
    void destroyOutputTexture();
};
