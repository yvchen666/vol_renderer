// module09_tf_editor — main.cpp
// Interactive Transfer Function editor with real-time DVR update.
// Left: DVR rendering | Right: TF editor panel (histogram + draggable control points)

#define GLAD_GL_IMPLEMENTATION
#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "tf_editor.h"

#include <cstdio>
#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <array>

// ─────────────────────────────────────────────────────────────────────────────
// Shader helpers
// ─────────────────────────────────────────────────────────────────────────────
static GLuint compileShader(GLenum type, const char* path)
{
    std::ifstream f(path);
    if (!f.is_open()) { fprintf(stderr,"Cannot open: %s\n", path); return 0; }
    std::ostringstream ss; ss << f.rdbuf();
    std::string src = ss.str(); const char* c = src.c_str();
    GLuint s = glCreateShader(type);
    glShaderSource(s,1,&c,nullptr);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok){
        char log[1024]; glGetShaderInfoLog(s,1024,nullptr,log);
        fprintf(stderr,"Shader error (%s):\n%s\n",path,log);
        glDeleteShader(s); return 0;
    }
    return s;
}

static GLuint createProgram(const char* vert, const char* frag)
{
    GLuint vs=compileShader(GL_VERTEX_SHADER,vert);
    GLuint fs=compileShader(GL_FRAGMENT_SHADER,frag);
    GLuint p=glCreateProgram();
    glAttachShader(p,vs); glAttachShader(p,fs);
    glLinkProgram(p);
    GLint ok; glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if (!ok){ char log[1024]; glGetProgramInfoLog(p,1024,nullptr,log);
              fprintf(stderr,"Link error:\n%s\n",log); }
    glDeleteShader(vs); glDeleteShader(fs);
    return p;
}

// ─────────────────────────────────────────────────────────────────────────────
// Synthetic volume
// ─────────────────────────────────────────────────────────────────────────────
static std::vector<float> buildVolume(int W, int H, int D)
{
    std::vector<float> vol(W*H*D, 0.f);
    auto gauss = [&](float cx,float cy,float cz,float r){
        for(int z=0;z<D;++z)for(int y=0;y<H;++y)for(int x=0;x<W;++x){
            float nx=(float)x/(W-1)-cx,ny=(float)y/(H-1)-cy,nz=(float)z/(D-1)-cz;
            vol[x+W*(y+H*z)]+=std::exp(-(nx*nx+ny*ny+nz*nz)/(r*r));
        }
    };
    gauss(0.5f,0.5f,0.5f,0.28f);
    gauss(0.3f,0.4f,0.3f,0.14f);
    gauss(0.7f,0.6f,0.6f,0.17f);
    gauss(0.25f,0.7f,0.7f,0.11f);
    gauss(0.6f,0.3f,0.7f,0.13f);
    // Layered ring structure for visual richness
    for(int z=0;z<D;++z)for(int y=0;y<H;++y)for(int x=0;x<W;++x){
        float nx=(float)x/(W-1)-0.5f, ny=(float)y/(H-1)-0.5f;
        float r=std::sqrt(nx*nx+ny*ny);
        vol[x+W*(y+H*z)]+=0.15f*std::exp(-std::pow((r-0.35f)/0.05f,2.f));
    }
    float mv=0.f; for(float v:vol) mv=std::max(mv,v);
    if(mv>0) for(float& v:vol) v/=mv;
    return vol;
}

// Upload volume as GL_R32F 3D texture
static GLuint uploadVolume3D(const std::vector<float>& vol, int W, int H, int D)
{
    GLuint tex;
    glCreateTextures(GL_TEXTURE_3D,1,&tex);
    glTextureStorage3D(tex,1,GL_R32F,W,H,D);
    glTextureSubImage3D(tex,0,0,0,0,W,H,D,GL_RED,GL_FLOAT,vol.data());
    glTextureParameteri(tex,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTextureParameteri(tex,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
    return tex;
}

// Upload TF LUT as GL_RGBA32F 1D texture
static GLuint uploadTF1D(const std::array<glm::vec4,256>& lut, GLuint existing=0)
{
    GLuint tex = existing;
    if (!tex) {
        glCreateTextures(GL_TEXTURE_1D,1,&tex);
        glTextureStorage1D(tex,1,GL_RGBA32F,256);
        glTextureParameteri(tex,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTextureParameteri(tex,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTextureParameteri(tex,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    }
    glTextureSubImage1D(tex,0,0,256,GL_RGBA,GL_FLOAT,lut.data());
    return tex;
}

// ─────────────────────────────────────────────────────────────────────────────
// Quad
// ─────────────────────────────────────────────────────────────────────────────
static GLuint g_quadVAO=0, g_quadVBO=0;
static void initQuad()
{
    float v[]={-1,-1, 1,-1, 1,1, -1,-1, 1,1, -1,1};
    glGenVertexArrays(1,&g_quadVAO); glGenBuffers(1,&g_quadVBO);
    glBindVertexArray(g_quadVAO);
    glBindBuffer(GL_ARRAY_BUFFER,g_quadVBO);
    glBufferData(GL_ARRAY_BUFFER,sizeof(v),v,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,nullptr);
    glBindVertexArray(0);
}

// ─────────────────────────────────────────────────────────────────────────────
// main
// ─────────────────────────────────────────────────────────────────────────────
int main()
{
    if (!glfwInit()){fprintf(stderr,"glfwInit failed\n");return 1;}
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,5);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(1280, 720,
        "Module 09 — Transfer Function Editor", nullptr, nullptr);
    if (!window){fprintf(stderr,"glfwCreateWindow failed\n");glfwTerminate();return 1;}
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)){
        fprintf(stderr,"gladLoadGL failed\n"); return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 450");
    ImGui::StyleColorsDark();

    // Shaders
    GLuint dvrProg = createProgram("shaders/dvr.vert", "shaders/dvr.frag");

    // Volume + TF
    const int VW=64,VH=64,VD=64;
    auto vol = buildVolume(VW,VH,VD);
    GLuint volTex = uploadVolume3D(vol, VW, VH, VD);

    TFEditor tfEditor;
    tfEditor.computeHistogram(vol);
    auto lut = tfEditor.bake();
    GLuint tfTex = uploadTF1D(lut);

    initQuad();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Camera orbit for DVR
    float g_yaw=30.f, g_pitch=20.f;
    bool g_dragging=false;
    double g_lastX=0,g_lastY=0;

    glfwSetWindowUserPointer(window, nullptr);

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        // Simple mouse orbit (only when not over ImGui)
        {
            double mx,my;
            glfwGetCursorPos(window,&mx,&my);
            bool lmb = glfwGetMouseButton(window,GLFW_MOUSE_BUTTON_LEFT)==GLFW_PRESS;
            if (!ImGui::GetIO().WantCaptureMouse) {
                if (lmb && !g_dragging){
                    g_dragging=true; g_lastX=mx; g_lastY=my;
                }
            }
            if (!lmb) g_dragging=false;
            if (g_dragging){
                g_yaw   += (float)(mx-g_lastX)*0.4f;
                g_pitch -= (float)(my-g_lastY)*0.4f;
                g_pitch = glm::clamp(g_pitch,-89.f,89.f);
                g_lastX=mx; g_lastY=my;
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        int fbW,fbH;
        glfwGetFramebufferSize(window,&fbW,&fbH);

        // ── Right panel: TF editor (fixed 380px wide) ────────────────────
        const float panelW = 400.f;
        ImGui::SetNextWindowPos(ImVec2((float)fbW - panelW, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(panelW, (float)fbH), ImGuiCond_Always);
        ImGui::Begin("Transfer Function Editor",
                     nullptr,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse);

        bool tfChanged = tfEditor.renderUI();
        if (tfChanged) {
            lut = tfEditor.bake();
            uploadTF1D(lut, tfTex);
        }

        ImGui::End();

        // ── Left viewport: DVR ───────────────────────────────────────────
        int dvrW = std::max(1, (int)(fbW - (int)panelW));
        glViewport(0, 0, dvrW, fbH);
        glClearColor(0.06f,0.06f,0.08f,1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);

        glBindTextureUnit(0, volTex);
        glBindTextureUnit(1, tfTex);

        // Build rotation matrix for DVR
        float yawR   = glm::radians(g_yaw);
        float pitchR = glm::radians(g_pitch);
        glm::mat4 rot = glm::rotate(glm::mat4(1.f), yawR,   glm::vec3(0,1,0));
        rot            = glm::rotate(rot,             pitchR, glm::vec3(1,0,0));
        glm::mat4 inv  = glm::inverse(rot);

        glUseProgram(dvrProg);
        glUniform1i(glGetUniformLocation(dvrProg,"uVolume"), 0);
        glUniform1i(glGetUniformLocation(dvrProg,"uTF"),     1);
        glUniformMatrix4fv(glGetUniformLocation(dvrProg,"uInvRot"), 1, GL_FALSE, glm::value_ptr(inv));
        float aspect = (fbH > 0) ? (float)dvrW/(float)fbH : 1.f;
        glUniform1f(glGetUniformLocation(dvrProg,"uAspect"), aspect);

        glBindVertexArray(g_quadVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);

        // Restore full viewport for ImGui
        glViewport(0, 0, fbW, fbH);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    glDeleteTextures(1,&volTex);
    glDeleteTextures(1,&tfTex);
    glDeleteVertexArrays(1,&g_quadVAO);
    glDeleteBuffers(1,&g_quadVBO);
    glDeleteProgram(dvrProg);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
