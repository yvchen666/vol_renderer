// module06_gradient_shading — main.cpp
// 目标：梯度计算与高级着色——CPU预计算梯度 vs 实时梯度，含调试视图。

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "camera.h"
#include "gradient_volume.h"

#include <cstdio>
#include <cmath>
#include <vector>
#include <array>
#include <string>
#include <fstream>
#include <sstream>
#include <algorithm>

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
        fprintf(stderr, "[GLSL] %s\n", log);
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
        fprintf(stderr, "[Link] %s\n", log);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

// ─── 生成体数据（多球体，模拟骨骼+软组织）───────────────────────────────────
static std::vector<float> generateVolume(int size)
{
    std::vector<float> data(size * size * size, 0.0f);
    float invS = 1.0f / float(size);

    struct Sphere { glm::vec3 center; float radius; float density; };
    std::vector<Sphere> spheres = {
        { {0.5f, 0.5f, 0.5f}, 0.18f, 1.0f },
        { {0.3f, 0.4f, 0.45f}, 0.10f, 0.9f },
        { {0.7f, 0.4f, 0.45f}, 0.10f, 0.9f },
        { {0.5f, 0.25f, 0.35f}, 0.08f, 0.85f },
        { {0.5f, 0.75f, 0.65f}, 0.08f, 0.85f },
        { {0.2f, 0.6f, 0.5f},  0.06f, 0.7f },
        { {0.8f, 0.6f, 0.5f},  0.06f, 0.7f },
        { {0.35f, 0.65f, 0.3f}, 0.05f, 0.6f },
        { {0.65f, 0.35f, 0.7f}, 0.05f, 0.6f },
    };

    for (int z = 0; z < size; ++z)
    for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
        glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invS;
        float maxVal = 0.0f;
        for (auto& sp : spheres) {
            float dist = glm::length(pos - sp.center);
            float v    = sp.density * glm::clamp(1.0f - dist / sp.radius, 0.0f, 1.0f);
            maxVal = std::max(maxVal, v);
        }
        data[z * size * size + y * size + x] = maxVal;
    }
    return data;
}

// ─── 上传 3D 密度纹理 ─────────────────────────────────────────────────────────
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

// ─── 骨骼 TF（同 module05）────────────────────────────────────────────────────
static GLuint createBoneTF()
{
    std::array<glm::u8vec4, 256> table;
    table.fill(glm::u8vec4(0));
    for (int i = 0; i < 256; ++i) {
        float t = i / 255.0f;
        if (t < 0.25f) {
            table[i] = glm::u8vec4(0, 0, 0, 0);
        } else if (t < 0.55f) {
            float tt = (t - 0.25f) / 0.3f;
            uint8_t a = uint8_t(tt * 25);
            table[i] = glm::u8vec4(200, 120, 100, a);
        } else {
            float tt = (t - 0.55f) / 0.45f;
            uint8_t a = uint8_t(std::min(255.0f, tt * tt * 220.0f));
            table[i] = glm::u8vec4(255, 252, 235, a);
        }
    }
    GLuint tex;
    glCreateTextures(GL_TEXTURE_1D, 1, &tex);
    glTextureStorage1D(tex, 1, GL_RGBA8, 256);
    glTextureSubImage1D(tex, 0, 0, 256, GL_RGBA, GL_UNSIGNED_BYTE, table.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    return tex;
}

// ─── 包围盒几何 ───────────────────────────────────────────────────────────────
static const float CUBE_VERTS[] = {
    0,0,0,  1,0,0,  1,1,0,  0,1,0,
    0,0,1,  1,0,1,  1,1,1,  0,1,1,
};
static const unsigned int CUBE_INDICES[] = {
    0,1,2, 2,3,0,
    4,5,6, 6,7,4,
    0,4,7, 7,3,0,
    1,5,6, 6,2,1,
    3,7,6, 6,2,3,
    0,4,5, 5,1,0,
};

// ─── 全局状态 ─────────────────────────────────────────────────────────────────
static OrbitCamera g_camera;
static bool        g_mouseDown = false;
static double      g_lastX = 0, g_lastY = 0;

static void mouseButtonCallback(GLFWwindow*, int button, int action, int)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    if (button == GLFW_MOUSE_BUTTON_LEFT)
        g_mouseDown = (action == GLFW_PRESS);
}

static void cursorPosCallback(GLFWwindow*, double x, double y)
{
    if (ImGui::GetIO().WantCaptureMouse) { g_lastX = x; g_lastY = y; return; }
    if (g_mouseDown)
        g_camera.processMouseDelta(float(x - g_lastX), -float(y - g_lastY));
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

    GLFWwindow* window = glfwCreateWindow(960, 720, "Module06 - Gradient Shading", nullptr, nullptr);
    if (!window) {
        fprintf(stderr, "[ERROR] glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetMouseButtonCallback(window, mouseButtonCallback);
    glfwSetCursorPosCallback(window, cursorPosCallback);
    glfwSetScrollCallback(window, scrollCallback);

    if (!gladLoadGL(glfwGetProcAddress)) {
        fprintf(stderr, "[ERROR] gladLoadGL\n");
        return 1;
    }
    printf("[INFO] OpenGL %s\n", glGetString(GL_VERSION));

    // ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // 着色器（预计算梯度 DVR + 调试视图）
    GLuint progPrecomp = linkProgram(
        readFile("shaders/gradient_precomp.vert"),
        readFile("shaders/gradient_precomp.frag")
    );
    // 调试视图使用相同的 vert，但不同的 frag
    GLuint progDebug = linkProgram(
        readFile("shaders/gradient_precomp.vert"),
        readFile("shaders/gradient_debug.frag")
    );

    // 体数据
    constexpr int VOL_SIZE = 128;
    auto density = generateVolume(VOL_SIZE);
    GLuint volumeTex = uploadVolume(density, VOL_SIZE, VOL_SIZE, VOL_SIZE);

    // TF 纹理
    GLuint tfTex = createBoneTF();

    // 预计算梯度场
    GradientVolume gradVol;
    // spacing = (1,1,1) 表示各向同性体素
    gradVol.compute(density, VOL_SIZE, VOL_SIZE, VOL_SIZE, glm::vec3(1.0f));

    // 包围盒 VAO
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

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    // UI 状态
    // 渲染模式：0=预计算梯度 DVR, 1=实时梯度 DVR, 2=梯度调试视图
    static const char* modeNames[] = {
        "预计算梯度 (查表)",
        "实时梯度 (Shader内)",
        "梯度方向调试视图"
    };
    int   renderMode = 0;
    glm::vec3 lightPos(2.0f, 3.0f, 2.0f);
    bool  lightingOn  = true;
    int   steps       = 256;
    glm::vec3 spacing(1.0f, 1.0f, 1.0f);  // 各向异性修正
    bool  spacingChanged = false;

    double prevTime   = glfwGetTime();
    int    frameCount = 0;
    double fps        = 0.0;

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        double now = glfwGetTime();
        ++frameCount;
        if (now - prevTime >= 1.0) {
            fps = frameCount / (now - prevTime);
            frameCount = 0;
            prevTime = now;
            char title[128];
            snprintf(title, sizeof(title), "Module06 - Gradient Shading  [%.1f FPS]", fps);
            glfwSetWindowTitle(window, title);
        }

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::Begin("梯度着色控制");
        ImGui::Text("左键拖拽旋转 | 滚轮缩放");
        ImGui::Separator();

        ImGui::Text("渲染模式");
        for (int i = 0; i < 3; ++i) {
            if (ImGui::RadioButton(modeNames[i], renderMode == i))
                renderMode = i;
        }
        ImGui::Separator();

        ImGui::Checkbox("体光照 (Blinn-Phong)", &lightingOn);
        ImGui::SliderFloat("光源 X", &lightPos.x, -5.0f, 5.0f);
        ImGui::SliderFloat("光源 Y", &lightPos.y, -5.0f, 5.0f);
        ImGui::SliderFloat("光源 Z", &lightPos.z, -5.0f, 5.0f);
        ImGui::Separator();

        ImGui::SliderInt("步数", &steps, 64, 512);
        ImGui::Separator();

        ImGui::Text("各向异性体素间距 (spacing)");
        spacingChanged  = ImGui::SliderFloat("Spacing X", &spacing.x, 0.5f, 3.0f);
        spacingChanged |= ImGui::SliderFloat("Spacing Y", &spacing.y, 0.5f, 3.0f);
        spacingChanged |= ImGui::SliderFloat("Spacing Z", &spacing.z, 0.5f, 3.0f);
        if (spacingChanged) {
            // 重新计算梯度（含各向异性修正）
            gradVol.compute(density, VOL_SIZE, VOL_SIZE, VOL_SIZE, spacing);
        }
        if (ImGui::Button("重置 Spacing (1,1,1)")) {
            spacing = glm::vec3(1.0f);
            gradVol.compute(density, VOL_SIZE, VOL_SIZE, VOL_SIZE, spacing);
        }
        ImGui::Separator();
        ImGui::Text("FPS: %.1f", fps);
        ImGui::End();

        ImGui::Render();

        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.05f, 0.05f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        float aspect = float(w) / float(h);
        glm::mat4 mvp = g_camera.proj(aspect) * g_camera.view();
        glm::vec3 camPos = g_camera.position();

        // 选择着色器
        GLuint prog = (renderMode == 2) ? progDebug : progPrecomp;
        glUseProgram(prog);

        // 公共 uniform
        glUniformMatrix4fv(glGetUniformLocation(prog, "uMVP"),       1, GL_FALSE, glm::value_ptr(mvp));
        glUniform3fv(glGetUniformLocation(prog, "uCameraPos"),       1, glm::value_ptr(camPos));
        glUniform3fv(glGetUniformLocation(prog, "uLightPos"),        1, glm::value_ptr(lightPos));
        glUniform1i(glGetUniformLocation(prog, "uLighting"),         lightingOn ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog, "uSteps"),            steps);
        glUniform1i(glGetUniformLocation(prog, "uUsePrecomp"),       (renderMode == 0) ? 1 : 0);
        glUniform3fv(glGetUniformLocation(prog, "uSpacing"),         1, glm::value_ptr(spacing));
        glUniform1i(glGetUniformLocation(prog, "uVolume"),           0);
        glUniform1i(glGetUniformLocation(prog, "uTF"),               1);
        glUniform1i(glGetUniformLocation(prog, "uGradient"),         2);

        // 纹理绑定
        glBindTextureUnit(0, volumeTex);
        glBindTextureUnit(1, tfTex);
        gradVol.bind(2);

        glBindVertexArray(vao);
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, nullptr);

        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    glDeleteTextures(1, &volumeTex);
    glDeleteTextures(1, &tfTex);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteProgram(progPrecomp);
    glDeleteProgram(progDebug);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
