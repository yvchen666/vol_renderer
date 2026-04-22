// module08_mpr_viewer — main.cpp
// Multi-Planar Reconstruction viewer: Axial / Coronal / Sagittal + 3-D DVR
// Four-viewport layout, crosshairs, window/level, ImGui controls.

#define GLAD_GL_IMPLEMENTATION
#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "mpr.h"

#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>

// ─────────────────────────────────────────────────────────────────────────────
// Shader helpers
// ─────────────────────────────────────────────────────────────────────────────
static GLuint compileShader(GLenum type, const char* path)
{
    std::ifstream f(path);
    if (!f.is_open()) { fprintf(stderr, "Cannot open: %s\n", path); return 0; }
    std::ostringstream ss; ss << f.rdbuf();
    std::string src = ss.str(); const char* c = src.c_str();
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &c, nullptr);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(s, 1024, nullptr, log);
        fprintf(stderr, "Shader error (%s):\n%s\n", path, log);
        glDeleteShader(s); return 0;
    }
    return s;
}

static GLuint createProgram(const char* vert, const char* frag)
{
    GLuint vs = compileShader(GL_VERTEX_SHADER,   vert);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, frag);
    GLuint p  = glCreateProgram();
    glAttachShader(p, vs); glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[1024]; glGetProgramInfoLog(p,1024,nullptr,log);
               fprintf(stderr,"Link error:\n%s\n",log); }
    glDeleteShader(vs); glDeleteShader(fs);
    return p;
}

// ─────────────────────────────────────────────────────────────────────────────
// MPRView implementation
// ─────────────────────────────────────────────────────────────────────────────
glm::mat4 MPRView::sliceTransform() const
{
    // We send a unit quad (corners at ±1 in two axes) to the vertex shader.
    // The slice shader uses this matrix to compute texture coords per pixel.
    // Matrix column-major:
    //   X-axis = horizontal direction in tex space
    //   Y-axis = vertical direction in tex space
    //   Z-axis = normal direction (fixed = slice axis)
    //   W      = origin + slicePos along normal

    // All maps unit clip quad → 3-D tex coord [0,1]^3
    switch (plane) {
        case Plane::Axial:
            // quad XY → texS(x), texT(y), const Z=slicePos
            return glm::mat4(
                0.5f, 0.f,  0.f,  0.f,   // col0: maps clip-x → +x in tex
                0.f,  0.5f, 0.f,  0.f,   // col1: maps clip-y → +y in tex
                0.f,  0.f,  0.f,  0.f,   // col2: not used
                0.5f, 0.5f, slicePos, 1.f // col3: centre offset
            );
        case Plane::Coronal:
            // quad XY → texS(x), const Y=slicePos, texT(z)
            return glm::mat4(
                0.5f, 0.f,  0.f,  0.f,
                0.f,  0.f,  0.5f, 0.f,
                0.f,  0.f,  0.f,  0.f,
                0.5f, slicePos, 0.5f, 1.f
            );
        case Plane::Sagittal:
        default:
            // quad XY → const X=slicePos, texS(x), texT(z)
            return glm::mat4(
                0.f,  0.5f, 0.f,  0.f,
                0.f,  0.f,  0.5f, 0.f,
                0.f,  0.f,  0.f,  0.f,
                slicePos, 0.5f, 0.5f, 1.f
            );
    }
}

glm::vec3 MPRView::crosshairColor() const
{
    switch (plane) {
        case Plane::Axial:    return glm::vec3(1.0f, 0.9f, 0.0f); // yellow
        case Plane::Coronal:  return glm::vec3(0.3f, 1.0f, 0.3f); // green
        case Plane::Sagittal: return glm::vec3(0.3f, 0.7f, 1.0f); // blue
        default: return glm::vec3(1.f);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Synthetic volume (same as module07 but 64³)
// ─────────────────────────────────────────────────────────────────────────────
static std::vector<float> buildVolume(int W, int H, int D)
{
    std::vector<float> vol(W*H*D, 0.f);
    auto gauss = [&](float cx, float cy, float cz, float r){
        for (int z=0;z<D;++z)
        for (int y=0;y<H;++y)
        for (int x=0;x<W;++x){
            float nx=(float)x/(W-1)-cx, ny=(float)y/(H-1)-cy, nz=(float)z/(D-1)-cz;
            float d2=nx*nx+ny*ny+nz*nz;
            vol[x+W*(y+H*z)] += std::exp(-d2/(r*r));
        }
    };
    gauss(0.5f,0.5f,0.5f,0.25f);
    gauss(0.3f,0.4f,0.3f,0.15f);
    gauss(0.7f,0.6f,0.6f,0.18f);
    gauss(0.25f,0.7f,0.7f,0.12f);
    gauss(0.6f,0.3f,0.7f,0.13f);

    // Add layered structure to make MPR interesting
    for (int z=0;z<D;++z)
    for (int y=0;y<H;++y)
    for (int x=0;x<W;++x){
        float ny=(float)y/(H-1);
        vol[x+W*(y+H*z)] += 0.2f * std::sin(ny * 3.14159f * 4.f);
    }

    float maxv=0.f; for (float v:vol) maxv=std::max(maxv,v);
    if (maxv>0) for (float& v:vol) v/=maxv;
    return vol;
}

// Upload a float volume as a GL_R32F 3D texture
static GLuint uploadVolume3D(const std::vector<float>& vol, int W, int H, int D)
{
    GLuint tex;
    glCreateTextures(GL_TEXTURE_3D, 1, &tex);
    glTextureStorage3D(tex, 1, GL_R32F, W, H, D);
    glTextureSubImage3D(tex, 0, 0,0,0, W,H,D, GL_RED, GL_FLOAT, vol.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_BORDER);
    return tex;
}

// ─────────────────────────────────────────────────────────────────────────────
// Quad geometry (fullscreen / fullviewport quad)
// ─────────────────────────────────────────────────────────────────────────────
static GLuint g_quadVAO = 0, g_quadVBO = 0;
static void initQuad()
{
    float verts[] = {
        -1.f,-1.f,  1.f,-1.f,  1.f, 1.f,
        -1.f,-1.f,  1.f, 1.f, -1.f, 1.f
    };
    glGenVertexArrays(1, &g_quadVAO);
    glGenBuffers(1, &g_quadVBO);
    glBindVertexArray(g_quadVAO);
    glBindBuffer(GL_ARRAY_BUFFER, g_quadVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);
}

// ─────────────────────────────────────────────────────────────────────────────
// Crosshair line geometry
// Two crossing line segments; uploaded as two vec2 endpoints per draw call
// ─────────────────────────────────────────────────────────────────────────────
static GLuint g_lineVAO = 0, g_lineVBO = 0;
static void initLine()
{
    glGenVertexArrays(1, &g_lineVAO);
    glGenBuffers(1, &g_lineVBO);
    glBindVertexArray(g_lineVAO);
    glBindBuffer(GL_ARRAY_BUFFER, g_lineVBO);
    glBufferData(GL_ARRAY_BUFFER, 4 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);
}

static void drawLine(float x0, float y0, float x1, float y1)
{
    float data[] = {x0, y0, x1, y1};
    glBindBuffer(GL_ARRAY_BUFFER, g_lineVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(data), data);
    glBindVertexArray(g_lineVAO);
    glDrawArrays(GL_LINES, 0, 2);
    glBindVertexArray(0);
}

// ─────────────────────────────────────────────────────────────────────────────
// DVR (simple ray-cast) for the 3-D view
// We reuse the 3D texture and render a simple MIP-style DVR
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
// main
// ─────────────────────────────────────────────────────────────────────────────
int main()
{
    if (!glfwInit()) { fprintf(stderr,"glfwInit failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(1280, 720,
        "Module 08 — MPR Viewer", nullptr, nullptr);
    if (!window) { fprintf(stderr,"glfwCreateWindow failed\n"); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) {
        fprintf(stderr,"gladLoadGL failed\n"); return 1;
    }

    // ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // Shaders
    GLuint sliceProg     = createProgram("shaders/slice2d.vert", "shaders/slice2d.frag");
    GLuint crosshairProg = createProgram("shaders/crosshair.vert", "shaders/crosshair.frag");
    GLuint dvrProg       = createProgram("shaders/slice2d.vert",   "shaders/dvr_simple.frag");

    // Volume
    const int VW=64, VH=64, VD=64;
    auto vol = buildVolume(VW, VH, VD);
    GLuint volTex = uploadVolume3D(vol, VW, VH, VD);

    initQuad();
    initLine();

    // MPR views
    MPRView axial,  coronal, sagittal;
    axial.plane    = MPRView::Plane::Axial;
    coronal.plane  = MPRView::Plane::Coronal;
    sagittal.plane = MPRView::Plane::Sagittal;

    float wCenter = 0.5f, wWidth = 1.0f;

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // ── ImGui controls ──────────────────────────────────────────────────
        ImGui::SetNextWindowPos(ImVec2(10,10), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(300, 200), ImGuiCond_Once);
        ImGui::Begin("MPR Viewer Controls");
        ImGui::Text("Slice Positions");
        ImGui::SliderFloat("Axial Z",    &axial.slicePos,    0.01f, 0.99f);
        ImGui::SliderFloat("Coronal Y",  &coronal.slicePos,  0.01f, 0.99f);
        ImGui::SliderFloat("Sagittal X", &sagittal.slicePos, 0.01f, 0.99f);
        ImGui::Separator();
        ImGui::Text("Window / Level");
        ImGui::SliderFloat("Center", &wCenter, 0.f, 1.f);
        ImGui::SliderFloat("Width",  &wWidth,  0.01f, 2.f);
        ImGui::End();

        // Propagate W/L to all views
        axial.windowCenter    = coronal.windowCenter    = sagittal.windowCenter    = wCenter;
        axial.windowWidth     = coronal.windowWidth     = sagittal.windowWidth     = wWidth;

        // ── Render ──────────────────────────────────────────────────────────
        int fbW, fbH;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        glClearColor(0.05f,0.05f,0.05f,1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);

        int hW = fbW/2, hH = fbH/2; // half size of each viewport

        // Bind volume texture to unit 0
        glBindTextureUnit(0, volTex);

        // Helper lambda: draw one MPR 2-D slice into the current viewport
        auto drawSlice = [&](const MPRView& view)
        {
            glUseProgram(sliceProg);
            glm::mat4 tf = view.sliceTransform();
            glUniformMatrix4fv(glGetUniformLocation(sliceProg,"uSliceMat"), 1, GL_FALSE, glm::value_ptr(tf));
            glUniform1i(glGetUniformLocation(sliceProg,"uVolume"), 0);
            glUniform1f(glGetUniformLocation(sliceProg,"uWCenter"), view.windowCenter);
            glUniform1f(glGetUniformLocation(sliceProg,"uWWidth"),  view.windowWidth);
            glBindVertexArray(g_quadVAO);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            glBindVertexArray(0);
        };

        // Helper: draw crosshairs for a given view
        // In each view, we show the slice position of the OTHER two views
        // as horizontal/vertical lines in normalised device coordinates [-1,1]
        auto drawCrosshairs = [&](MPRView::Plane plane,
                                   float h_pos, glm::vec3 h_col,  // horizontal line
                                   float v_pos, glm::vec3 v_col)  // vertical line
        {
            (void)plane;
            glUseProgram(crosshairProg);
            glLineWidth(1.5f);

            // Horizontal line: y = h_pos * 2 - 1
            float hy = h_pos * 2.f - 1.f;
            glUniform3fv(glGetUniformLocation(crosshairProg,"uColor"), 1, glm::value_ptr(h_col));
            drawLine(-1.f, hy, 1.f, hy);

            // Vertical line: x = v_pos * 2 - 1
            float vx = v_pos * 2.f - 1.f;
            glUniform3fv(glGetUniformLocation(crosshairProg,"uColor"), 1, glm::value_ptr(v_col));
            drawLine(vx, -1.f, vx, 1.f);
        };

        // DVR helper (top-right viewport)
        auto drawDVR = [&]()
        {
            glUseProgram(dvrProg);
            glUniform1i(glGetUniformLocation(dvrProg,"uVolume"),  0);
            glUniform1f(glGetUniformLocation(dvrProg,"uWCenter"), wCenter);
            glUniform1f(glGetUniformLocation(dvrProg,"uWWidth"),  wWidth);
            // Encode DVR mode: pass special slice mat (identity => 3-D pass)
            glm::mat4 id = glm::mat4(1.f);
            glUniformMatrix4fv(glGetUniformLocation(dvrProg,"uSliceMat"), 1, GL_FALSE, glm::value_ptr(id));
            glBindVertexArray(g_quadVAO);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            glBindVertexArray(0);
        };

        // ── Viewport 0: top-left = Axial ────────────────────────────────────
        glViewport(0, hH, hW, hH);
        drawSlice(axial);
        drawCrosshairs(MPRView::Plane::Axial,
                       coronal.slicePos,  coronal.crosshairColor(),
                       sagittal.slicePos, sagittal.crosshairColor());

        // ── Viewport 1: top-right = DVR ─────────────────────────────────────
        glViewport(hW, hH, fbW - hW, hH);
        drawDVR();

        // ── Viewport 2: bottom-left = Coronal ───────────────────────────────
        glViewport(0, 0, hW, hH);
        drawSlice(coronal);
        drawCrosshairs(MPRView::Plane::Coronal,
                       axial.slicePos,    axial.crosshairColor(),
                       sagittal.slicePos, sagittal.crosshairColor());

        // ── Viewport 3: bottom-right = Sagittal ─────────────────────────────
        glViewport(hW, 0, fbW - hW, hH);
        drawSlice(sagittal);
        drawCrosshairs(MPRView::Plane::Sagittal,
                       axial.slicePos,   axial.crosshairColor(),
                       coronal.slicePos, coronal.crosshairColor());

        // Restore full viewport for ImGui
        glViewport(0, 0, fbW, fbH);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    glDeleteTextures(1, &volTex);
    glDeleteVertexArrays(1, &g_quadVAO);
    glDeleteBuffers(1, &g_quadVBO);
    glDeleteVertexArrays(1, &g_lineVAO);
    glDeleteBuffers(1, &g_lineVBO);
    glDeleteProgram(sliceProg);
    glDeleteProgram(crosshairProg);
    glDeleteProgram(dvrProg);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
