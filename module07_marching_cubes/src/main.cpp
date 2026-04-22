// module07_marching_cubes — main.cpp
// Extracts an isosurface from a synthetic 64^3 volume using Marching Cubes
// and renders it with Phong shading. ImGui provides an isovalue slider.

#define GLAD_GL_IMPLEMENTATION
#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "marching_cubes.h"

#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <stdexcept>

// ─────────────────────────────────────────────────────────────────────────────
// Shader helpers
// ─────────────────────────────────────────────────────────────────────────────
static GLuint compileShader(GLenum type, const char* path)
{
    std::ifstream f(path);
    if (!f.is_open()) {
        fprintf(stderr, "Cannot open shader: %s\n", path);
        return 0;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string src = ss.str();
    const char* c = src.c_str();

    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &c, nullptr);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, 1024, nullptr, log);
        fprintf(stderr, "Shader compile error (%s):\n%s\n", path, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint createProgram(const char* vert, const char* frag)
{
    GLuint vs = compileShader(GL_VERTEX_SHADER,   vert);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, frag);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, 1024, nullptr, log);
        fprintf(stderr, "Program link error:\n%s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

// ─────────────────────────────────────────────────────────────────────────────
// Synthetic volume: combination of Gaussian blobs (simulates "objects")
// ─────────────────────────────────────────────────────────────────────────────
static std::vector<float> buildTestVolume(int W, int H, int D)
{
    std::vector<float> vol(W * H * D, 0.f);

    auto gauss = [&](float cx, float cy, float cz, float r) {
        for (int z = 0; z < D; ++z)
        for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float nx = (float)x / (W-1) - cx;
            float ny = (float)y / (H-1) - cy;
            float nz = (float)z / (D-1) - cz;
            float d2 = nx*nx + ny*ny + nz*nz;
            vol[x + W*(y + H*z)] += std::exp(-d2 / (r*r));
        }
    };

    gauss(0.5f, 0.5f, 0.5f, 0.25f);
    gauss(0.3f, 0.3f, 0.3f, 0.15f);
    gauss(0.7f, 0.6f, 0.4f, 0.18f);
    gauss(0.2f, 0.7f, 0.6f, 0.12f);

    // Normalize to [0,1]
    float maxv = 0.f;
    for (float v : vol) maxv = std::max(maxv, v);
    if (maxv > 0) for (float& v : vol) v /= maxv;
    return vol;
}

// ─────────────────────────────────────────────────────────────────────────────
// Camera state
// ─────────────────────────────────────────────────────────────────────────────
static float g_yaw   = 30.f;
static float g_pitch = 20.f;
static float g_dist  = 150.f;
static bool  g_dragging = false;
static double g_lastX = 0, g_lastY = 0;

static void mouseButtonCB(GLFWwindow* w, int btn, int action, int /*mods*/)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    if (btn == GLFW_MOUSE_BUTTON_LEFT) {
        g_dragging = (action == GLFW_PRESS);
        glfwGetCursorPos(w, &g_lastX, &g_lastY);
    }
}
static void cursorPosCB(GLFWwindow* /*w*/, double x, double y)
{
    if (!g_dragging) return;
    g_yaw   += (float)(x - g_lastX) * 0.4f;
    g_pitch -= (float)(y - g_lastY) * 0.4f;
    g_pitch = glm::clamp(g_pitch, -89.f, 89.f);
    g_lastX = x; g_lastY = y;
}
static void scrollCB(GLFWwindow* /*w*/, double /*dx*/, double dy)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    g_dist -= (float)dy * 5.f;
    g_dist = glm::clamp(g_dist, 30.f, 400.f);
}

// ─────────────────────────────────────────────────────────────────────────────
// main
// ─────────────────────────────────────────────────────────────────────────────
int main()
{
    if (!glfwInit()) { fprintf(stderr, "glfwInit failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);

    GLFWwindow* window = glfwCreateWindow(1280, 720,
        "Module 07 — Marching Cubes", nullptr, nullptr);
    if (!window) { fprintf(stderr, "glfwCreateWindow failed\n"); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) {
        fprintf(stderr, "gladLoadGL failed\n"); return 1;
    }

    glfwSetMouseButtonCallback(window, mouseButtonCB);
    glfwSetCursorPosCallback(window, cursorPosCB);
    glfwSetScrollCallback(window, scrollCB);

    // ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // Shader
    GLuint prog = createProgram("shaders/mesh.vert", "shaders/mesh.frag");

    // Volume
    const int VW = 64, VH = 64, VD = 64;
    std::vector<float> vol = buildTestVolume(VW, VH, VD);

    float isovalue = 0.35f;
    Mesh mesh = marchingCubes(vol, VW, VH, VD, isovalue);
    mesh.upload();

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_MULTISAMPLE);

    // Center of volume in world space
    glm::vec3 center((VW-1)*0.5f, (VH-1)*0.5f, (VD-1)*0.5f);

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // ── UI ──────────────────────────────────────────────────────────────
        ImGui::SetNextWindowPos(ImVec2(10,10), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(280,150), ImGuiCond_Once);
        ImGui::Begin("Marching Cubes Controls");

        bool rebuild = false;
        if (ImGui::SliderFloat("Isovalue", &isovalue, 0.01f, 0.99f))
            rebuild = true;

        ImGui::Separator();
        ImGui::Text("Triangles : %zu", mesh.triangleCount());
        ImGui::Text("Vertices  : %zu", mesh.vertices.size());
        ImGui::Text("Drag to rotate | Scroll to zoom");
        ImGui::End();

        if (rebuild) {
            mesh.clear();
            mesh = marchingCubes(vol, VW, VH, VD, isovalue);
            mesh.upload();
        }

        // ── Render ──────────────────────────────────────────────────────────
        int fbW, fbH;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        glViewport(0, 0, fbW, fbH);
        glClearColor(0.12f, 0.12f, 0.15f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        float aspect = (fbH > 0) ? (float)fbW / (float)fbH : 1.f;
        glm::mat4 proj = glm::perspective(glm::radians(45.f), aspect, 0.1f, 1000.f);

        float yawR   = glm::radians(g_yaw);
        float pitchR = glm::radians(g_pitch);
        glm::vec3 eye = center + glm::vec3(
            g_dist * std::cos(pitchR) * std::sin(yawR),
            g_dist * std::sin(pitchR),
            g_dist * std::cos(pitchR) * std::cos(yawR));
        glm::mat4 view = glm::lookAt(eye, center, glm::vec3(0,1,0));
        glm::mat4 model = glm::mat4(1.f);
        glm::mat4 mvp   = proj * view * model;
        glm::mat3 normalMatrix = glm::mat3(glm::transpose(glm::inverse(model)));

        glUseProgram(prog);
        glUniformMatrix4fv(glGetUniformLocation(prog, "uMVP"),    1, GL_FALSE, glm::value_ptr(mvp));
        glUniformMatrix4fv(glGetUniformLocation(prog, "uModel"),  1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix3fv(glGetUniformLocation(prog, "uNormal"), 1, GL_FALSE, glm::value_ptr(normalMatrix));
        glUniform3fv(glGetUniformLocation(prog, "uLightPos"), 1, glm::value_ptr(eye));
        glUniform3fv(glGetUniformLocation(prog, "uViewPos"),  1, glm::value_ptr(eye));
        glUniform3f(glGetUniformLocation(prog, "uMeshColor"), 0.7f, 0.85f, 1.0f);

        mesh.draw();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    mesh.clear();
    glDeleteProgram(prog);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
