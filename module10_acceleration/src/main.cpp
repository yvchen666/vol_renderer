// module10_acceleration/src/main.cpp
// Demonstrates Empty Space Skipping + Early Ray Termination in volume rendering.
// Two modes selectable via ImGui: accelerated and unaccelerated.
//
// Controls:
//   LMB drag  – orbit camera
//   Scroll    – zoom
//   ImGui panel – toggle acceleration, adjust step size / TF threshold

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "minmax_volume.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <stdexcept>
#include <algorithm>

// ---------------------------------------------------------------------------
// Utility
// ---------------------------------------------------------------------------
static std::string readFile(const char* path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error(std::string("Cannot open: ") + path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("Shader compile error:\n") + log);
    }
    return sh;
}

static GLuint linkProgram(GLuint vert, GLuint frag) {
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vert);
    glAttachShader(prog, frag);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("Program link error:\n") + log);
    }
    glDeleteShader(vert);
    glDeleteShader(frag);
    return prog;
}

// ---------------------------------------------------------------------------
// Procedural volume: sphere + noise
// ---------------------------------------------------------------------------
static std::vector<float> generateVolume(int W, int H, int D) {
    std::vector<float> data(W * H * D, 0.0f);
    for (int z = 0; z < D; ++z) {
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                float nx = (x + 0.5f) / W - 0.5f;
                float ny = (y + 0.5f) / H - 0.5f;
                float nz = (z + 0.5f) / D - 0.5f;
                float r  = sqrtf(nx*nx + ny*ny + nz*nz);

                float val = 0.0f;
                // Outer shell
                if (r < 0.48f && r > 0.35f) val = 0.8f + 0.2f * sinf(nz * 30.0f);
                // Inner sphere
                if (r < 0.18f) val = 0.9f;
                // Thin bone-like ring
                float rxy = sqrtf(nx*nx + ny*ny);
                if (fabsf(rxy - 0.3f) < 0.02f && fabsf(nz) < 0.05f) val = 1.0f;

                data[z * W * H + y * W + x] = std::clamp(val, 0.0f, 1.0f);
            }
        }
    }
    return data;
}

// ---------------------------------------------------------------------------
// Upload volume to GL_TEXTURE_3D
// ---------------------------------------------------------------------------
static GLuint uploadVolumeTexture(const std::vector<float>& data, int W, int H, int D) {
    GLuint tex = 0;
    glCreateTextures(GL_TEXTURE_3D, 1, &tex);
    glTextureStorage3D(tex, 1, GL_R32F, W, H, D);
    glTextureSubImage3D(tex, 0, 0, 0, 0, W, H, D, GL_RED, GL_FLOAT, data.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
}

// ---------------------------------------------------------------------------
// Transfer function: bone preset
// ---------------------------------------------------------------------------
static GLuint buildTFTexture() {
    const int N = 256;
    std::vector<glm::vec4> tf(N, glm::vec4(0.0f));

    for (int i = 0; i < N; ++i) {
        float t = i / float(N - 1);
        glm::vec4 c(0.0f);
        if (t > 0.1f && t < 0.4f) {
            float a = (t - 0.1f) / 0.3f;
            c = glm::vec4(0.9f, 0.6f, 0.4f, a * 0.3f); // soft tissue
        }
        if (t >= 0.6f) {
            float a = (t - 0.6f) / 0.4f;
            c = glm::vec4(1.0f, 1.0f, 0.9f, a * 0.9f); // bone
        }
        tf[i] = c;
    }

    GLuint tex = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &tex);
    glTextureStorage2D(tex, 1, GL_RGBA32F, N, 1);
    glTextureSubImage2D(tex, 0, 0, 0, N, 1, GL_RGBA, GL_FLOAT, tf.data());
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return tex;
}

// ---------------------------------------------------------------------------
// Unit cube geometry (back-face rendering for ray entry)
// ---------------------------------------------------------------------------
static GLuint createCubeVAO(GLuint& vbo, GLuint& ebo) {
    // 8 vertices of a [0,1]^3 cube
    float verts[] = {
        0,0,0,  1,0,0,  1,1,0,  0,1,0,
        0,0,1,  1,0,1,  1,1,1,  0,1,1,
    };
    // 12 triangles (back faces = CW winding when viewed from outside)
    unsigned int idx[] = {
        0,2,1, 0,3,2, // -Z
        4,5,6, 4,6,7, // +Z
        0,1,5, 0,5,4, // -Y
        2,3,7, 2,7,6, // +Y
        0,4,7, 0,7,3, // -X
        1,2,6, 1,6,5, // +X
    };

    glCreateBuffers(1, &vbo);
    glNamedBufferStorage(vbo, sizeof(verts), verts, 0);

    glCreateBuffers(1, &ebo);
    glNamedBufferStorage(ebo, sizeof(idx), idx, 0);

    GLuint vao = 0;
    glCreateVertexArrays(1, &vao);
    glVertexArrayVertexBuffer(vao, 0, vbo, 0, 3 * sizeof(float));
    glVertexArrayElementBuffer(vao, ebo);
    glEnableVertexArrayAttrib(vao, 0);
    glVertexArrayAttribFormat(vao, 0, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(vao, 0, 0);
    return vao;
}

// ---------------------------------------------------------------------------
// Camera
// ---------------------------------------------------------------------------
struct OrbitCamera {
    float yaw   = 30.0f;
    float pitch = 20.0f;
    float dist  = 2.5f;
    glm::vec3 target = glm::vec3(0.5f);

    glm::mat4 view() const {
        float y = glm::radians(yaw);
        float p = glm::radians(pitch);
        glm::vec3 pos = target + dist * glm::vec3(
            cosf(p) * sinf(y),
            sinf(p),
            cosf(p) * cosf(y));
        return glm::lookAt(pos, target, glm::vec3(0,1,0));
    }
    glm::vec3 position() const {
        float y = glm::radians(yaw);
        float p = glm::radians(pitch);
        return target + dist * glm::vec3(
            cosf(p) * sinf(y),
            sinf(p),
            cosf(p) * cosf(y));
    }
};

// ---------------------------------------------------------------------------
// Globals for mouse input
// ---------------------------------------------------------------------------
static OrbitCamera g_cam;
static bool  g_mouseDown = false;
static double g_lastX = 0, g_lastY = 0;

static void mouseBtnCb(GLFWwindow*, int btn, int action, int) {
    if (btn == GLFW_MOUSE_BUTTON_LEFT) g_mouseDown = (action == GLFW_PRESS);
}
static void cursorCb(GLFWwindow*, double x, double y) {
    if (g_mouseDown && !ImGui::GetIO().WantCaptureMouse) {
        g_cam.yaw   -= float(x - g_lastX) * 0.5f;
        g_cam.pitch += float(y - g_lastY) * 0.5f;
        g_cam.pitch  = std::clamp(g_cam.pitch, -85.0f, 85.0f);
    }
    g_lastX = x; g_lastY = y;
}
static void scrollCb(GLFWwindow*, double, double dy) {
    if (!ImGui::GetIO().WantCaptureMouse)
        g_cam.dist = std::max(1.0f, g_cam.dist - float(dy) * 0.2f);
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    if (!glfwInit()) { fprintf(stderr, "GLFW init failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* win = glfwCreateWindow(1280, 720, "Module 10 – Acceleration", nullptr, nullptr);
    if (!win) { fprintf(stderr, "Window creation failed\n"); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(0); // disable vsync for accurate FPS measurement

    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) {
        fprintf(stderr, "GLAD load failed\n"); return 1;
    }

    glfwSetMouseButtonCallback(win, mouseBtnCb);
    glfwSetCursorPosCallback(win, cursorCb);
    glfwSetScrollCallback(win, scrollCb);

    // ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(win, true);
    ImGui_ImplOpenGL3_Init("#version 450");

    // Build shader
    std::string vsrc = readFile("shaders/accel.vert");
    std::string fsrc = readFile("shaders/accel.frag");
    GLuint prog = linkProgram(
        compileShader(GL_VERTEX_SHADER,   vsrc.c_str()),
        compileShader(GL_FRAGMENT_SHADER, fsrc.c_str())
    );

    // Volume data
    const int VOL_W = 128, VOL_H = 128, VOL_D = 128;
    auto volumeData = generateVolume(VOL_W, VOL_H, VOL_D);
    GLuint volTex   = uploadVolumeTexture(volumeData, VOL_W, VOL_H, VOL_D);
    GLuint tfTex    = buildTFTexture();

    // MinMax acceleration structure
    MinMaxVolume minmax;
    minmax.brickSize = 8;
    minmax.build(volumeData, VOL_W, VOL_H, VOL_D);

    // Cube VAO
    GLuint vbo, ebo;
    GLuint vao = createCubeVAO(vbo, ebo);

    // State
    bool  useAccel      = true;
    float stepSize      = 0.005f;
    float tfThreshold   = 0.08f;
    int   brickSize     = 8;
    float brickSizeNorm = float(brickSize) / float(VOL_W);

    // GPU timer queries
    GLuint queries[2];
    glGenQueries(2, queries);
    double gpuTimeMs = 0.0;

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT); // render back faces of the cube

    double prevTime = glfwGetTime();
    int    frameCount = 0;
    float  fps = 0.0f;

    while (!glfwWindowShouldClose(win)) {
        glfwPollEvents();

        double now   = glfwGetTime();
        double delta = now - prevTime;
        prevTime     = now;
        frameCount++;
        static double accTime = 0;
        accTime += delta;
        if (accTime >= 0.5) {
            fps       = float(frameCount) / float(accTime);
            frameCount = 0;
            accTime   = 0;
        }

        // Begin GPU timer
        glQueryCounter(queries[0], GL_TIMESTAMP);

        int fbW, fbH;
        glfwGetFramebufferSize(win, &fbW, &fbH);
        glViewport(0, 0, fbW, fbH);
        glClearColor(0.05f, 0.05f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Camera matrices
        float aspect = float(fbW) / float(fbH ? fbH : 1);
        glm::mat4 proj  = glm::perspective(glm::radians(45.0f), aspect, 0.01f, 100.0f);
        glm::mat4 view  = g_cam.view();
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(-0.5f));
        glm::mat4 mvp   = proj * view * model;

        // Camera pos in object space
        glm::vec4 camOS = glm::inverse(model) * glm::vec4(g_cam.position(), 1.0f);

        glUseProgram(prog);
        glUniformMatrix4fv(glGetUniformLocation(prog, "uMVP"),      1, GL_FALSE, glm::value_ptr(mvp));
        glUniformMatrix4fv(glGetUniformLocation(prog, "uModel"),    1, GL_FALSE, glm::value_ptr(model));
        glUniform3fv(glGetUniformLocation(prog, "uCamPos"),         1, glm::value_ptr(glm::vec3(camOS)));
        glUniform1f(glGetUniformLocation(prog, "uStepSize"),        stepSize);
        glUniform1f(glGetUniformLocation(prog, "uTFMinThreshold"),  tfThreshold);
        glUniform1i(glGetUniformLocation(prog, "uUseAccel"),        useAccel ? 1 : 0);
        glUniform1f(glGetUniformLocation(prog, "uBrickSizeNorm"),   brickSizeNorm);

        glBindTextureUnit(0, volTex);
        glBindTextureUnit(1, tfTex);
        minmax.bind(3);

        glUniform1i(glGetUniformLocation(prog, "uVolume"),    0);
        glUniform1i(glGetUniformLocation(prog, "uTF"),        1);
        glUniform1i(glGetUniformLocation(prog, "uMinMaxTex"), 3);

        glBindVertexArray(vao);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, nullptr);
        glDisable(GL_BLEND);

        glQueryCounter(queries[1], GL_TIMESTAMP);

        // Read GPU time (may lag by one frame)
        GLint available = 0;
        glGetQueryObjectiv(queries[1], GL_QUERY_RESULT_AVAILABLE, &available);
        if (available) {
            GLuint64 t0, t1;
            glGetQueryObjectui64v(queries[0], GL_QUERY_RESULT, &t0);
            glGetQueryObjectui64v(queries[1], GL_QUERY_RESULT, &t1);
            gpuTimeMs = double(t1 - t0) / 1e6;
        }

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(360, 300), ImGuiCond_Always);
        ImGui::Begin("Acceleration Controls");

        ImGui::Text("FPS: %.1f", fps);
        ImGui::Text("GPU frame time: %.2f ms", gpuTimeMs);
        ImGui::Separator();

        ImGui::Checkbox("Enable Acceleration (ESS + ERT)", &useAccel);
        ImGui::SliderFloat("Step Size",         &stepSize,    0.001f, 0.02f,  "%.4f");
        ImGui::SliderFloat("TF Min Threshold",  &tfThreshold, 0.0f,   0.5f,   "%.3f");

        int brickSizeOld = brickSize;
        const char* brickItems[] = {"4", "8", "16"};
        int brickIdx = (brickSize == 4) ? 0 : (brickSize == 8) ? 1 : 2;
        if (ImGui::Combo("Brick Size", &brickIdx, brickItems, 3)) {
            brickSize = (brickIdx == 0) ? 4 : (brickIdx == 1) ? 8 : 16;
        }
        if (brickSize != brickSizeOld) {
            minmax.brickSize = brickSize;
            minmax.build(volumeData, VOL_W, VOL_H, VOL_D);
            brickSizeNorm = float(brickSize) / float(VOL_W);
        }

        ImGui::Separator();
        ImGui::TextWrapped(
            "Empty Space Skipping: rays skip bricks where\n"
            "max density < TF threshold (no contribution).\n\n"
            "Early Ray Termination: ray stops when\n"
            "accumulated alpha > 0.99.\n\n"
            "Both optimizations together can reduce\n"
            "shader invocations by 60-90%%.");
        ImGui::End();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(win);
    }

    // Cleanup
    glDeleteProgram(prog);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteTextures(1, &volTex);
    glDeleteTextures(1, &tfTex);
    glDeleteQueries(2, queries);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
