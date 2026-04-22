// module11_dicom_loader/src/main.cpp
// Demonstrates loading DICOM series or falling back to Shepp-Logan phantom.
// Renders with a bone/soft-tissue transfer function.
// ImGui shows DICOM metadata and windowing controls.
//
// Usage:
//   ./module11_dicom_loader [dicom_directory]
// If no directory given, uses Shepp-Logan phantom.

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "dicom_loader.h"
#include "shepp_logan.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Shader utilities
// ---------------------------------------------------------------------------
static std::string readFile(const char* path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error(std::string("Cannot open: ") + path);
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}
static GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048]; glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("Shader error:\n") + log);
    }
    return sh;
}
static GLuint linkProgram(GLuint v, GLuint f) {
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048]; glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("Link error:\n") + log);
    }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

// ---------------------------------------------------------------------------
// Transfer function presets
// ---------------------------------------------------------------------------
enum TFPreset { TF_BONE, TF_SOFT_TISSUE, TF_HEAD_CT, TF_PRESET_COUNT };
static const char* kTFPresetNames[] = {"Bone", "Soft Tissue", "Head CT"};

static GLuint buildTF(TFPreset preset) {
    const int N = 256;
    std::vector<glm::vec4> tf(N, glm::vec4(0.0f));
    for (int i = 0; i < N; ++i) {
        float t = i / float(N-1);
        switch (preset) {
        case TF_BONE:
            if (t > 0.55f) {
                float a = (t - 0.55f) / 0.45f;
                tf[i] = glm::vec4(1.0f, 1.0f, 0.9f, a * 0.95f);
            }
            break;
        case TF_SOFT_TISSUE:
            if (t > 0.25f && t < 0.55f) {
                float a = (t - 0.25f) / 0.3f;
                tf[i] = glm::vec4(0.9f, 0.5f, 0.4f, a * 0.4f);
            }
            break;
        case TF_HEAD_CT:
            // Soft tissue
            if (t > 0.2f && t < 0.5f) {
                float a = (t - 0.2f) / 0.3f;
                tf[i] += glm::vec4(0.85f * a, 0.45f * a, 0.35f * a, a * 0.3f);
            }
            // Bone
            if (t > 0.55f) {
                float a = std::min(1.0f, (t - 0.55f) / 0.25f);
                tf[i] += glm::vec4(a, a, 0.9f * a, a * 0.8f);
            }
            break;
        default: break;
        }
        tf[i] = glm::clamp(tf[i], glm::vec4(0.0f), glm::vec4(1.0f));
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
// Cube VAO
// ---------------------------------------------------------------------------
static GLuint createCubeVAO(GLuint& vbo, GLuint& ebo) {
    float verts[] = {
        0,0,0, 1,0,0, 1,1,0, 0,1,0,
        0,0,1, 1,0,1, 1,1,1, 0,1,1,
    };
    unsigned int idx[] = {
        0,2,1, 0,3,2, 4,5,6, 4,6,7,
        0,1,5, 0,5,4, 2,3,7, 2,7,6,
        0,4,7, 0,7,3, 1,2,6, 1,6,5,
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
    float yaw=30.f, pitch=20.f, dist=2.5f;
    glm::vec3 target{0.5f};
    glm::mat4 view() const {
        float y=glm::radians(yaw), p=glm::radians(pitch);
        glm::vec3 pos = target + dist*glm::vec3(cosf(p)*sinf(y),sinf(p),cosf(p)*cosf(y));
        return glm::lookAt(pos, target, glm::vec3(0,1,0));
    }
    glm::vec3 position() const {
        float y=glm::radians(yaw), p=glm::radians(pitch);
        return target + dist*glm::vec3(cosf(p)*sinf(y),sinf(p),cosf(p)*cosf(y));
    }
};

static OrbitCamera g_cam;
static bool g_mouseDown=false;
static double g_lastX=0, g_lastY=0;
static void mouseBtnCb(GLFWwindow*,int btn,int act,int){
    if(btn==GLFW_MOUSE_BUTTON_LEFT) g_mouseDown=(act==GLFW_PRESS); }
static void cursorCb(GLFWwindow*,double x,double y){
    if(g_mouseDown && !ImGui::GetIO().WantCaptureMouse){
        g_cam.yaw  -=float(x-g_lastX)*0.5f;
        g_cam.pitch+=float(y-g_lastY)*0.5f;
        g_cam.pitch=std::clamp(g_cam.pitch,-85.f,85.f);
    }
    g_lastX=x; g_lastY=y;
}
static void scrollCb(GLFWwindow*,double,double dy){
    if(!ImGui::GetIO().WantCaptureMouse)
        g_cam.dist=std::max(1.0f,g_cam.dist-float(dy)*0.2f); }

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char** argv) {
    if (!glfwInit()) { fprintf(stderr,"GLFW init failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* win = glfwCreateWindow(1280, 720, "Module 11 – DICOM Loader", nullptr, nullptr);
    if (!win) { fprintf(stderr,"Window creation failed\n"); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);

    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) {
        fprintf(stderr,"GLAD load failed\n"); return 1; }

    glfwSetMouseButtonCallback(win, mouseBtnCb);
    glfwSetCursorPosCallback(win, cursorCb);
    glfwSetScrollCallback(win, scrollCb);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(win, true);
    ImGui_ImplOpenGL3_Init("#version 450");

    // Build shader
    std::string vsrc = readFile("shaders/dicom.vert");
    std::string fsrc = readFile("shaders/dicom.frag");
    GLuint prog = linkProgram(
        compileShader(GL_VERTEX_SHADER,   vsrc.c_str()),
        compileShader(GL_FRAGMENT_SHADER, fsrc.c_str()));

    // ---- Load volume ----
    VolumeData vol;
    bool usedPhantom = false;
    std::string statusMsg;

    if (argc >= 2) {
        DicomSeries series;
        if (series.loadDirectory(argv[1]) && !series.slices.empty()) {
            vol = series.toVolumeData(-1000.0f, 3000.0f);
            statusMsg = "Loaded " + std::to_string(series.slices.size()) + " DICOM slices from: " + argv[1];
        } else {
            statusMsg = "DICOM load failed, using Shepp-Logan phantom.";
            usedPhantom = true;
        }
    } else {
        usedPhantom = true;
        statusMsg = "No DICOM directory provided — using Shepp-Logan phantom.";
    }

    if (usedPhantom) {
        const int N = 128;
        auto phantomData = generateSheppLogan(N);
        vol.width    = N; vol.height   = N; vol.depth    = N;
        vol.spacingX = 1.0f; vol.spacingY = 1.0f; vol.spacingZ = 1.0f;
        vol.data     = std::move(phantomData);
        vol.patientName = "Shepp-Logan Phantom";
        vol.studyDate   = "1974-01-01";
        vol.modality    = "CT (simulated)";
        vol.seriesDesc  = "Classic head phantom";
    }

    GLuint volTex = vol.uploadTexture();

    // Voxel aspect ratio correction
    float maxSpacing = std::max({vol.spacingX, vol.spacingY, vol.spacingZ});
    glm::vec3 voxelScale(
        maxSpacing / vol.spacingX,
        maxSpacing / vol.spacingY,
        maxSpacing / vol.spacingZ);
    // Normalize so max is 1
    float ms = std::max({voxelScale.x, voxelScale.y, voxelScale.z});
    voxelScale /= ms;

    // Transfer function
    int tfPresetIdx = 2; // Head CT default
    GLuint tfTex = buildTF(static_cast<TFPreset>(tfPresetIdx));

    // Cube VAO
    GLuint vbo, ebo;
    GLuint vao = createCubeVAO(vbo, ebo);

    float stepSize = 0.004f;
    float huMin = -1000.0f, huMax = 3000.0f;

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);

    double prevTime = glfwGetTime();
    int frameCount = 0;
    float fps = 0.0f;
    double accTime = 0.0;

    while (!glfwWindowShouldClose(win)) {
        glfwPollEvents();

        double now = glfwGetTime();
        accTime += now - prevTime;
        prevTime = now;
        frameCount++;
        if (accTime >= 0.5) {
            fps = float(frameCount) / float(accTime);
            frameCount = 0; accTime = 0;
        }

        int fbW, fbH;
        glfwGetFramebufferSize(win, &fbW, &fbH);
        glViewport(0, 0, fbW, fbH);
        glClearColor(0.05f, 0.05f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        float aspect = float(fbW) / float(fbH ? fbH : 1);
        glm::mat4 proj  = glm::perspective(glm::radians(45.0f), aspect, 0.01f, 100.0f);
        glm::mat4 view  = g_cam.view();
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(-0.5f));
        glm::mat4 mvp   = proj * view * model;
        glm::vec4 camOS = glm::inverse(model) * glm::vec4(g_cam.position(), 1.0f);

        glUseProgram(prog);
        glUniformMatrix4fv(glGetUniformLocation(prog,"uMVP"),   1,GL_FALSE,glm::value_ptr(mvp));
        glUniformMatrix4fv(glGetUniformLocation(prog,"uModel"), 1,GL_FALSE,glm::value_ptr(model));
        glUniform3fv(glGetUniformLocation(prog,"uCamPos"),      1,glm::value_ptr(glm::vec3(camOS)));
        glUniform1f(glGetUniformLocation(prog,"uStepSize"),     stepSize);
        glUniform3fv(glGetUniformLocation(prog,"uVoxelScale"),  1,glm::value_ptr(voxelScale));
        glUniform1i(glGetUniformLocation(prog,"uVolume"), 0);
        glUniform1i(glGetUniformLocation(prog,"uTF"),     1);
        glBindTextureUnit(0, volTex);
        glBindTextureUnit(1, tfTex);

        glBindVertexArray(vao);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, nullptr);
        glDisable(GL_BLEND);

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(10,10), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(400, 380), ImGuiCond_Always);
        ImGui::Begin("DICOM Loader");
        ImGui::Text("FPS: %.1f", fps);
        ImGui::Separator();

        // Metadata
        ImGui::TextColored(ImVec4(0.4f,1.0f,0.4f,1.0f), "Patient:  %s", vol.patientName.c_str());
        ImGui::Text("Date:     %s", vol.studyDate.c_str());
        ImGui::Text("Modality: %s", vol.modality.c_str());
        ImGui::Text("Series:   %s", vol.seriesDesc.c_str());
        ImGui::Separator();
        ImGui::Text("Volume:   %d x %d x %d", vol.width, vol.height, vol.depth);
        ImGui::Text("Spacing:  %.2f x %.2f x %.2f mm",
                    vol.spacingX, vol.spacingY, vol.spacingZ);
        ImGui::Separator();

        // Transfer function preset
        int prevPreset = tfPresetIdx;
        ImGui::Combo("TF Preset", &tfPresetIdx, kTFPresetNames, TF_PRESET_COUNT);
        if (tfPresetIdx != prevPreset) {
            glDeleteTextures(1, &tfTex);
            tfTex = buildTF(static_cast<TFPreset>(tfPresetIdx));
        }

        ImGui::SliderFloat("Step Size", &stepSize, 0.001f, 0.015f, "%.4f");

        if (usedPhantom) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(1,0.8f,0.2f,1), "Using Shepp-Logan Phantom");
            ImGui::TextWrapped("Pass a DICOM directory as the first\n"
                               "command-line argument to load real CT data.");
        }

        ImGui::Separator();
        ImGui::TextWrapped("Status: %s", statusMsg.c_str());
        ImGui::End();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(win);
    }

    glDeleteProgram(prog);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteTextures(1, &volTex);
    glDeleteTextures(1, &tfTex);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
