// module01_volume_basics — main.cpp
// 目标：生成程序化 64³ 球体密度场 3D 纹理，用切片可视化验证纹理上传与采样。

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "volume.h"

#include <cstdio>
#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>

// ─── 工具：读文件 ─────────────────────────────────────────────────────────────
static std::string readFile(const std::string& path)
{
    std::ifstream f(path);
    if (!f.is_open()) {
        fprintf(stderr, "[ERROR] Cannot open file: %s\n", path.c_str());
        return "";
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// ─── 工具：编译着色器 ─────────────────────────────────────────────────────────
static GLuint compileShader(GLenum type, const std::string& src)
{
    GLuint s = glCreateShader(type);
    const char* c = src.c_str();
    glShaderSource(s, 1, &c, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        fprintf(stderr, "[ERROR] Shader compile:\n%s\n", log);
    }
    return s;
}

// ─── 工具：链接程序 ───────────────────────────────────────────────────────────
static GLuint linkProgram(const std::string& vertSrc, const std::string& fragSrc)
{
    GLuint vs = compileShader(GL_VERTEX_SHADER,   vertSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragSrc);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        fprintf(stderr, "[ERROR] Program link:\n%s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

// ─── VolumeData 实现 ──────────────────────────────────────────────────────────
void VolumeData::upload(const std::vector<float>& data, int w, int h, int d)
{
    width = w; height = h; depth = d;

    if (texID) glDeleteTextures(1, &texID);
    glCreateTextures(GL_TEXTURE_3D, 1, &texID);

    // 分配不可变存储（GL 4.5 DSA）
    glTextureStorage3D(texID, 1, GL_R32F, w, h, d);

    // 上传数据
    glTextureSubImage3D(texID, 0,
        0, 0, 0, w, h, d,
        GL_RED, GL_FLOAT, data.data());

    // 过滤与寻址
    glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(texID, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
}

void VolumeData::bind(int unit) const
{
    glBindTextureUnit(unit, texID);
}

VolumeData::~VolumeData()
{
    if (texID) glDeleteTextures(1, &texID);
}

// ─── 生成程序化球体密度场 ─────────────────────────────────────────────────────
// 球心在 (0.5, 0.5, 0.5)，半径 0.5（归一化体素空间）
// density = 1 - clamp(distance / 0.5, 0, 1)
static std::vector<float> generateSphereDensity(int size)
{
    std::vector<float> data(size * size * size);
    glm::vec3 center(0.5f, 0.5f, 0.5f);
    float invSize = 1.0f / static_cast<float>(size);

    for (int z = 0; z < size; ++z)
    for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x)
    {
        // 体素中心坐标 -> 归一化 [0,1]
        glm::vec3 pos = (glm::vec3(x, y, z) + 0.5f) * invSize;
        float dist = glm::length(pos - center);
        float density = 1.0f - glm::clamp(dist / 0.5f, 0.0f, 1.0f);
        data[z * size * size + y * size + x] = density;
    }
    return data;
}

// ─── GLFW 回调 ────────────────────────────────────────────────────────────────
static void errorCallback(int code, const char* msg)
{
    fprintf(stderr, "[GLFW Error %d] %s\n", code, msg);
}

// ─── main ─────────────────────────────────────────────────────────────────────
int main()
{
    glfwSetErrorCallback(errorCallback);
    if (!glfwInit()) {
        fprintf(stderr, "[ERROR] glfwInit failed\n");
        return 1;
    }

    // OpenGL 4.5 Core Profile
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(800, 800, "Module01 - Volume Basics", nullptr, nullptr);
    if (!window) {
        fprintf(stderr, "[ERROR] glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    // 加载 OpenGL 函数指针
    if (!gladLoadGL(glfwGetProcAddress)) {
        fprintf(stderr, "[ERROR] gladLoadGL failed\n");
        return 1;
    }
    printf("[INFO] OpenGL %s\n", glGetString(GL_VERSION));

    // ── ImGui ─────────────────────────────────────────────────────────────────
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // ── 加载着色器 ────────────────────────────────────────────────────────────
    std::string vertSrc = readFile("shaders/slice.vert");
    std::string fragSrc = readFile("shaders/slice.frag");
    GLuint prog = linkProgram(vertSrc, fragSrc);

    // uniform 位置
    GLint locVolume = glGetUniformLocation(prog, "uVolume");
    GLint locSliceZ = glGetUniformLocation(prog, "uSliceZ");

    // ── 生成并上传 3D 纹理 ────────────────────────────────────────────────────
    constexpr int VOL_SIZE = 64;
    auto densityData = generateSphereDensity(VOL_SIZE);

    VolumeData volume;
    volume.upload(densityData, VOL_SIZE, VOL_SIZE, VOL_SIZE);

    // ── 空 VAO（顶点由着色器内 gl_VertexID 生成）─────────────────────────────
    GLuint vao;
    glCreateVertexArrays(1, &vao);

    // ── 渲染状态 ──────────────────────────────────────────────────────────────
    glDisable(GL_DEPTH_TEST);

    float sliceZ    = 0.5f;
    double prevTime = glfwGetTime();
    int    frameCount = 0;
    double fps = 0.0;

    // ── 主循环 ────────────────────────────────────────────────────────────────
    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        // FPS 计算
        double now = glfwGetTime();
        ++frameCount;
        double elapsed = now - prevTime;
        if (elapsed >= 1.0) {
            fps = frameCount / elapsed;
            frameCount = 0;
            prevTime = now;
            char title[64];
            snprintf(title, sizeof(title), "Module01 - Volume Basics  [%.1f FPS]", fps);
            glfwSetWindowTitle(window, title);
        }

        // ── ImGui 帧 ──────────────────────────────────────────────────────────
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::Begin("Volume Slice Controls");
        ImGui::SliderFloat("Slice Z", &sliceZ, 0.0f, 1.0f, "%.3f");
        ImGui::Separator();
        ImGui::Text("Volume size: %d^3", VOL_SIZE);
        ImGui::Text("FPS: %.1f", fps);
        ImGui::End();

        ImGui::Render();

        // ── 绘制 ──────────────────────────────────────────────────────────────
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        glUseProgram(prog);

        // 绑定 3D 纹理到单元 0
        volume.bind(0);
        glUniform1i(locVolume, 0);
        glUniform1f(locSliceZ, sliceZ);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);  // 全屏四边形 = 2 个三角形 = 6 个顶点

        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    // ── 清理 ──────────────────────────────────────────────────────────────────
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
    // volume 析构自动删除纹理

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
