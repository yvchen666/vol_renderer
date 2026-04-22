// module02_ray_casting — main.cpp
// 目标：用 Ray Casting 渲染 64³ 球体，实现轨道相机旋转观察三维轮廓。

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "camera.h"

#include <cstdio>
#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>

// ─── 工具函数 ─────────────────────────────────────────────────────────────────
static std::string readFile(const std::string& path)
{
    std::ifstream f(path);
    if (!f.is_open()) {
        fprintf(stderr, "[ERROR] Cannot open: %s\n", path.c_str());
        return "";
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static GLuint compileShader(GLenum type, const std::string& src)
{
    GLuint s = glCreateShader(type);
    const char* c = src.c_str();
    glShaderSource(s, 1, &c, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        fprintf(stderr, "[ERROR] Shader compile:\n%s\n", log);
    }
    return s;
}

static GLuint linkProgram(const std::string& vs, const std::string& fs)
{
    GLuint v = compileShader(GL_VERTEX_SHADER,   vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        fprintf(stderr, "[ERROR] Link:\n%s\n", log);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

// ─── 生成球体密度场（与 module01 相同）────────────────────────────────────────
static std::vector<float> generateSphereDensity(int size)
{
    std::vector<float> data(size * size * size);
    glm::vec3 center(0.5f);
    float invSize = 1.0f / float(size);
    for (int z = 0; z < size; ++z)
    for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
        glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invSize;
        float dist    = glm::length(pos - center);
        float density = 1.0f - glm::clamp(dist / 0.5f, 0.0f, 1.0f);
        data[z * size * size + y * size + x] = density;
    }
    return data;
}

// ─── 上传 3D 纹理 ─────────────────────────────────────────────────────────────
static GLuint uploadVolume(const std::vector<float>& data, int w, int h, int d)
{
    GLuint tex;
    glCreateTextures(GL_TEXTURE_3D, 1, &tex);
    glTextureStorage3D(tex, 1, GL_R32F, w, h, d);
    glTextureSubImage3D(tex, 0, 0, 0, 0, w, h, d, GL_RED, GL_FLOAT, data.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
}

// ─── 包围盒 Cube（顶点 + 索引）────────────────────────────────────────────────
// 8 个顶点，坐标范围 [0,1]³，即体纹理坐标
// 同时作为体纹理坐标（在着色器中以 vPos 传递）
static const float CUBE_VERTS[] = {
    0,0,0,  1,0,0,  1,1,0,  0,1,0,  // 前面 (z=0)
    0,0,1,  1,0,1,  1,1,1,  0,1,1,  // 后面 (z=1)
};
static const unsigned int CUBE_INDICES[] = {
    0,1,2, 2,3,0,  // 前
    4,5,6, 6,7,4,  // 后
    0,4,7, 7,3,0,  // 左
    1,5,6, 6,2,1,  // 右
    3,7,6, 6,2,3,  // 上
    0,4,5, 5,1,0,  // 下
};

// ─── 全局状态（回调需要访问）─────────────────────────────────────────────────
static OrbitCamera g_camera;
static bool        g_mouseDown = false;
static double      g_lastX = 0, g_lastY = 0;

static void mouseButtonCallback(GLFWwindow*, int button, int action, int)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        g_mouseDown = (action == GLFW_PRESS);
        if (g_mouseDown) {
            // 记录按下时的位置
        }
    }
}

static void cursorPosCallback(GLFWwindow* w, double x, double y)
{
    if (ImGui::GetIO().WantCaptureMouse) { g_lastX = x; g_lastY = y; return; }
    if (g_mouseDown) {
        float dx = float(x - g_lastX);
        float dy = float(y - g_lastY);
        g_camera.processMouseDelta(dx, -dy);  // Y 轴反转符合直觉
    }
    g_lastX = x;
    g_lastY = y;
}

static void scrollCallback(GLFWwindow*, double, double dy)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    g_camera.processScroll(float(dy));
}

static void errorCallback(int code, const char* msg)
{
    fprintf(stderr, "[GLFW Error %d] %s\n", code, msg);
}

// ─── main ─────────────────────────────────────────────────────────────────────
int main()
{
    glfwSetErrorCallback(errorCallback);
    if (!glfwInit()) { fprintf(stderr, "[ERROR] glfwInit\n"); return 1; }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(900, 700, "Module02 - Ray Casting", nullptr, nullptr);
    if (!window) { fprintf(stderr, "[ERROR] glfwCreateWindow\n"); glfwTerminate(); return 1; }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetMouseButtonCallback(window, mouseButtonCallback);
    glfwSetCursorPosCallback(window, cursorPosCallback);
    glfwSetScrollCallback(window, scrollCallback);

    if (!gladLoadGL(glfwGetProcAddress)) { fprintf(stderr, "[ERROR] gladLoadGL\n"); return 1; }
    printf("[INFO] OpenGL %s\n", glGetString(GL_VERSION));

    // ── ImGui ─────────────────────────────────────────────────────────────────
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // ── 着色器 ────────────────────────────────────────────────────────────────
    GLuint prog = linkProgram(
        readFile("shaders/raycast.vert"),
        readFile("shaders/raycast.frag")
    );
    GLint locMVP       = glGetUniformLocation(prog, "uMVP");
    GLint locVolume    = glGetUniformLocation(prog, "uVolume");
    GLint locCameraPos = glGetUniformLocation(prog, "uCameraPos");

    // ── 3D 纹理 ───────────────────────────────────────────────────────────────
    constexpr int VOL_SIZE = 64;
    auto density = generateSphereDensity(VOL_SIZE);
    GLuint volumeTex = uploadVolume(density, VOL_SIZE, VOL_SIZE, VOL_SIZE);

    // ── 包围盒 VAO/VBO/EBO ────────────────────────────────────────────────────
    GLuint vao, vbo, ebo;
    glCreateVertexArrays(1, &vao);
    glCreateBuffers(1, &vbo);
    glCreateBuffers(1, &ebo);

    glNamedBufferStorage(vbo, sizeof(CUBE_VERTS),   CUBE_VERTS,   0);
    glNamedBufferStorage(ebo, sizeof(CUBE_INDICES), CUBE_INDICES, 0);

    glVertexArrayVertexBuffer(vao, 0, vbo, 0, 3 * sizeof(float));
    glVertexArrayElementBuffer(vao, ebo);

    // attribute 0：位置，vec3
    glEnableVertexArrayAttrib(vao, 0);
    glVertexArrayAttribFormat(vao, 0, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(vao, 0, 0);

    // ── 渲染状态 ──────────────────────────────────────────────────────────────
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);  // 剔除背面，只渲染正面（出射点）

    double prevTime  = glfwGetTime();
    int    frameCount = 0;
    double fps = 0.0;

    // ── 主循环 ────────────────────────────────────────────────────────────────
    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        // FPS
        double now = glfwGetTime();
        ++frameCount;
        if (now - prevTime >= 1.0) {
            fps = frameCount / (now - prevTime);
            frameCount = 0;
            prevTime = now;
            char title[64];
            snprintf(title, sizeof(title), "Module02 - Ray Casting  [%.1f FPS]", fps);
            glfwSetWindowTitle(window, title);
        }

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::Begin("Ray Casting Controls");
        ImGui::Text("Left drag: rotate | Scroll: zoom");
        ImGui::Separator();
        ImGui::Text("Camera yaw=%.1f  pitch=%.1f  r=%.2f",
            g_camera.yaw, g_camera.pitch, g_camera.radius);
        ImGui::Text("FPS: %.1f", fps);
        ImGui::End();

        ImGui::Render();

        // 绘制
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.05f, 0.05f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        float aspect = float(w) / float(h);
        glm::mat4 model = glm::mat4(1.0f);  // 包围盒已在 [0,1]³
        glm::mat4 mvp   = g_camera.proj(aspect) * g_camera.view() * model;
        glm::vec3 camPos = g_camera.position();

        glUseProgram(prog);
        glUniformMatrix4fv(locMVP, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniform3fv(locCameraPos, 1, glm::value_ptr(camPos));

        glBindTextureUnit(0, volumeTex);
        glUniform1i(locVolume, 0);

        glBindVertexArray(vao);
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, nullptr);

        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    // 清理
    glDeleteTextures(1, &volumeTex);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteProgram(prog);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
