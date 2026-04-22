// module03_transfer_function — main.cpp
// 目标：在 Ray Casting 基础上加传递函数，实现带颜色分类的体绘制（DVR）。

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "camera.h"
#include "transfer_function.h"

#include <cstdio>
#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <algorithm>

// ─── 工具函数 ─────────────────────────────────────────────────────────────────
static std::string readFile(const std::string& path)
{
    std::ifstream f(path);
    if (!f.is_open()) { fprintf(stderr, "[ERROR] Cannot open: %s\n", path.c_str()); return ""; }
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}

static GLuint compileShader(GLenum type, const std::string& src)
{
    GLuint s = glCreateShader(type);
    const char* c = src.c_str();
    glShaderSource(s, 1, &c, nullptr);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof(log), nullptr, log); fprintf(stderr, "[GLSL] %s\n", log); }
    return s;
}

static GLuint linkProgram(const std::string& vs, const std::string& fs)
{
    GLuint v = compileShader(GL_VERTEX_SHADER,   vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(p, sizeof(log), nullptr, log); fprintf(stderr, "[Link] %s\n", log); }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

// ─── TransferFunction 实现 ────────────────────────────────────────────────────
void TransferFunction::setPreset(int preset)
{
    table.fill(glm::vec4(0.0f));

    if (preset == 0) {
        // 骨骼预设：高密度区（0.6-1.0）映射为白色，高不透明度
        for (int i = 0; i < 256; ++i) {
            float t = i / 255.0f;
            if (t < 0.3f) {
                // 低密度（空气/软组织边界）：完全透明
                table[i] = glm::vec4(0.0f);
            } else if (t < 0.6f) {
                // 中密度（软组织）：轻微灰色，低透明度
                float alpha = (t - 0.3f) / 0.3f * 0.05f;
                table[i] = glm::vec4(0.7f, 0.5f, 0.4f, alpha);
            } else {
                // 高密度（骨骼）：白色，高不透明度
                float tt    = (t - 0.6f) / 0.4f;
                float alpha = tt * tt * 0.8f;
                table[i] = glm::vec4(1.0f, 1.0f, 0.9f, alpha);
            }
        }
    } else if (preset == 1) {
        // 软组织预设：中密度区（0.3-0.7）映射为红色，半透明
        for (int i = 0; i < 256; ++i) {
            float t = i / 255.0f;
            if (t < 0.2f) {
                table[i] = glm::vec4(0.0f);
            } else if (t < 0.7f) {
                float tt    = (t - 0.2f) / 0.5f;
                float alpha = tt * 0.4f;
                // 深红 → 亮红 渐变
                glm::vec3 col = glm::mix(glm::vec3(0.4f, 0.0f, 0.0f),
                                         glm::vec3(1.0f, 0.4f, 0.3f), tt);
                table[i] = glm::vec4(col, alpha);
            } else {
                // 高密度：黄白色，较高不透明度
                float tt    = (t - 0.7f) / 0.3f;
                float alpha = 0.4f + tt * 0.5f;
                table[i] = glm::vec4(1.0f, 0.95f, 0.8f, alpha);
            }
        }
    } else {
        // 彩虹全显（preset 2）：密度 -> 色相，适合调试
        for (int i = 0; i < 256; ++i) {
            float t = i / 255.0f;
            // HSV: H = t * 240（蓝→绿→黄→红）, S=1, V=1
            float h = t * 4.0f;
            float r = glm::clamp(std::abs(h - 2.0f) - 1.0f, 0.0f, 1.0f);
            float g = glm::clamp(2.0f - std::abs(h - 2.0f), 0.0f, 1.0f);
            float b = glm::clamp(2.0f - std::abs(h - 4.0f), 0.0f, 1.0f);
            float alpha = t * 0.6f + 0.05f;
            table[i] = glm::vec4(r, g, b, alpha);
        }
    }
}

void TransferFunction::upload()
{
    if (texID) glDeleteTextures(1, &texID);

    // 将 float RGBA 表转换为 uint8 RGBA（GL_RGBA8）
    std::vector<uint8_t> bytes(256 * 4);
    for (int i = 0; i < 256; ++i) {
        bytes[i * 4 + 0] = uint8_t(glm::clamp(table[i].r, 0.0f, 1.0f) * 255.0f);
        bytes[i * 4 + 1] = uint8_t(glm::clamp(table[i].g, 0.0f, 1.0f) * 255.0f);
        bytes[i * 4 + 2] = uint8_t(glm::clamp(table[i].b, 0.0f, 1.0f) * 255.0f);
        bytes[i * 4 + 3] = uint8_t(glm::clamp(table[i].a, 0.0f, 1.0f) * 255.0f);
    }

    // 用 GL_TEXTURE_2D（height=1）实现 1D 查找表
    glCreateTextures(GL_TEXTURE_2D, 1, &texID);
    glTextureStorage2D(texID, 1, GL_RGBA8, 256, 1);
    glTextureSubImage2D(texID, 0, 0, 0, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, bytes.data());
    glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void TransferFunction::bind(int unit) const
{
    glBindTextureUnit(unit, texID);
}

TransferFunction::~TransferFunction()
{
    if (texID) glDeleteTextures(1, &texID);
}

// ─── 球体密度场 ───────────────────────────────────────────────────────────────
static std::vector<float> generateSphereDensity(int size)
{
    std::vector<float> data(size * size * size);
    glm::vec3 center(0.5f);
    float invSize = 1.0f / float(size);
    for (int z = 0; z < size; ++z)
    for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
        glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invSize;
        float d = glm::length(pos - center);
        data[z*size*size + y*size + x] = 1.0f - glm::clamp(d / 0.5f, 0.0f, 1.0f);
    }
    return data;
}

// ─── 上传 3D 纹理 ─────────────────────────────────────────────────────────────
static GLuint uploadVolume(const std::vector<float>& data, int w, int h, int d)
{
    GLuint tex;
    glCreateTextures(GL_TEXTURE_3D, 1, &tex);
    glTextureStorage3D(tex, 1, GL_R32F, w, h, d);
    glTextureSubImage3D(tex, 0, 0,0,0, w,h,d, GL_RED, GL_FLOAT, data.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
}

// ─── 包围盒几何 ───────────────────────────────────────────────────────────────
static const float CUBE_VERTS[] = {
    0,0,0, 1,0,0, 1,1,0, 0,1,0,
    0,0,1, 1,0,1, 1,1,1, 0,1,1,
};
static const unsigned int CUBE_INDICES[] = {
    0,1,2, 2,3,0,
    4,5,6, 6,7,4,
    0,4,7, 7,3,0,
    1,5,6, 6,2,1,
    3,7,6, 6,2,3,
    0,4,5, 5,1,0,
};

// ─── 全局相机状态 ─────────────────────────────────────────────────────────────
static OrbitCamera g_camera;
static bool        g_mouseDown = false;
static double      g_lastX = 0, g_lastY = 0;

static void mouseButtonCB(GLFWwindow*, int btn, int act, int)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    if (btn == GLFW_MOUSE_BUTTON_LEFT) g_mouseDown = (act == GLFW_PRESS);
}
static void cursorPosCB(GLFWwindow*, double x, double y)
{
    if (ImGui::GetIO().WantCaptureMouse) { g_lastX=x; g_lastY=y; return; }
    if (g_mouseDown) g_camera.processMouseDelta(float(x-g_lastX), float(-(y-g_lastY)));
    g_lastX=x; g_lastY=y;
}
static void scrollCB(GLFWwindow*, double, double dy)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    g_camera.processScroll(float(dy));
}
static void errorCB(int c, const char* m) { fprintf(stderr,"[GLFW %d] %s\n",c,m); }

// ─── main ─────────────────────────────────────────────────────────────────────
int main()
{
    glfwSetErrorCallback(errorCB);
    if (!glfwInit()) { fprintf(stderr,"[ERROR] glfwInit\n"); return 1; }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(900, 700, "Module03 - Transfer Function", nullptr, nullptr);
    if (!window) { fprintf(stderr,"[ERROR] glfwCreateWindow\n"); glfwTerminate(); return 1; }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetMouseButtonCallback(window, mouseButtonCB);
    glfwSetCursorPosCallback(window, cursorPosCB);
    glfwSetScrollCallback(window, scrollCB);

    if (!gladLoadGL(glfwGetProcAddress)) { fprintf(stderr,"[ERROR] gladLoadGL\n"); return 1; }
    printf("[INFO] OpenGL %s\n", glGetString(GL_VERSION));

    // ── ImGui ─────────────────────────────────────────────────────────────────
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // ── 着色器 ────────────────────────────────────────────────────────────────
    GLuint prog = linkProgram(readFile("shaders/dvr.vert"), readFile("shaders/dvr.frag"));
    GLint locMVP    = glGetUniformLocation(prog, "uMVP");
    GLint locVol    = glGetUniformLocation(prog, "uVolume");
    GLint locTF     = glGetUniformLocation(prog, "uTF");
    GLint locCamPos = glGetUniformLocation(prog, "uCameraPos");

    // ── 体数据 ────────────────────────────────────────────────────────────────
    constexpr int VOL_SIZE = 64;
    GLuint volumeTex = uploadVolume(generateSphereDensity(VOL_SIZE), VOL_SIZE, VOL_SIZE, VOL_SIZE);

    // ── 传递函数 ──────────────────────────────────────────────────────────────
    TransferFunction tf;
    int currentPreset = 0;
    tf.setPreset(currentPreset);
    tf.upload();

    // ── 包围盒几何 ────────────────────────────────────────────────────────────
    GLuint vao, vbo, ebo;
    glCreateVertexArrays(1, &vao);
    glCreateBuffers(1, &vbo);
    glCreateBuffers(1, &ebo);
    glNamedBufferStorage(vbo, sizeof(CUBE_VERTS),   CUBE_VERTS,   0);
    glNamedBufferStorage(ebo, sizeof(CUBE_INDICES), CUBE_INDICES, 0);
    glVertexArrayVertexBuffer(vao, 0, vbo, 0, 3 * sizeof(float));
    glVertexArrayElementBuffer(vao, ebo);
    glEnableVertexArrayAttrib(vao, 0);
    glVertexArrayAttribFormat(vao, 0, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(vao, 0, 0);

    // ── 渲染状态 ──────────────────────────────────────────────────────────────
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    // 开启混合（体渲染输出带 alpha）
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const char* presetNames[] = { "Bone (骨骼)", "Soft Tissue (软组织)", "Rainbow (彩虹)" };
    double prevTime  = glfwGetTime();
    int    frameCount = 0;
    double fps = 0.0;

    // ── 主循环 ────────────────────────────────────────────────────────────────
    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        double now = glfwGetTime();
        ++frameCount;
        if (now - prevTime >= 1.0) {
            fps = frameCount / (now - prevTime);
            frameCount = 0; prevTime = now;
            char title[80];
            snprintf(title, sizeof(title), "Module03 - Transfer Function  [%.1f FPS]", fps);
            glfwSetWindowTitle(window, title);
        }

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::Begin("DVR Controls");
        ImGui::Text("Left drag: rotate | Scroll: zoom");
        ImGui::Separator();

        int prevSel = currentPreset;
        ImGui::Text("Transfer Function Preset:");
        for (int i = 0; i < 3; ++i) {
            if (ImGui::RadioButton(presetNames[i], currentPreset == i))
                currentPreset = i;
        }
        if (currentPreset != prevSel) {
            tf.setPreset(currentPreset);
            tf.upload();
        }

        ImGui::Separator();
        // TF 预览：绘制颜色条
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float barW = 200.0f, barH = 20.0f;
        for (int i = 0; i < 200; ++i) {
            int idx = int(i / 200.0f * 255.0f);
            glm::vec4 c = tf.table[idx];
            ImU32 col = IM_COL32(
                int(c.r*255), int(c.g*255), int(c.b*255), 255);
            draw->AddRectFilled(
                ImVec2(p.x + i, p.y),
                ImVec2(p.x + i + 1, p.y + barH),
                col);
        }
        ImGui::Dummy(ImVec2(barW, barH));
        ImGui::Text("Density 0 → 1");

        ImGui::Separator();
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
        glm::mat4 mvp = g_camera.proj(aspect) * g_camera.view();
        glm::vec3 camPos = g_camera.position();

        glUseProgram(prog);
        glUniformMatrix4fv(locMVP, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniform3fv(locCamPos, 1, glm::value_ptr(camPos));

        glBindTextureUnit(0, volumeTex);
        glUniform1i(locVol, 0);

        tf.bind(1);
        glUniform1i(locTF, 1);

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
