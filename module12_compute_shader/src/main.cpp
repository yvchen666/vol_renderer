// module12_compute_shader/src/main.cpp
// Demonstrates Compute Shader vs Fragment Shader ray casting.
// Compute path: dispatches CS → outputs to image2D → blit to screen
// Fragment path: traditional back-face cube ray casting
//
// Controls:
//   LMB drag – orbit
//   Scroll   – zoom
//   ImGui    – switch mode, workgroup size, tile count

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "compute_renderer.h"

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
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}
static GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr); glCompileShader(sh);
    GLint ok=0; glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[2048];glGetShaderInfoLog(sh,sizeof(log),nullptr,log);
        throw std::runtime_error(std::string("Shader:\n")+log);}
    return sh;
}
static GLuint linkProgram(GLuint v, GLuint f) {
    GLuint p=glCreateProgram();
    glAttachShader(p,v); glAttachShader(p,f); glLinkProgram(p);
    GLint ok=0; glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){char log[2048];glGetProgramInfoLog(p,sizeof(log),nullptr,log);
        throw std::runtime_error(std::string("Link:\n")+log);}
    glDeleteShader(v); glDeleteShader(f); return p;
}
static GLuint linkComputeProgram(GLuint cs) {
    GLuint p=glCreateProgram();
    glAttachShader(p,cs); glLinkProgram(p);
    GLint ok=0; glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){char log[2048];glGetProgramInfoLog(p,sizeof(log),nullptr,log);
        throw std::runtime_error(std::string("CS Link:\n")+log);}
    glDeleteShader(cs); return p;
}

// ---------------------------------------------------------------------------
// Procedural volume
// ---------------------------------------------------------------------------
static std::vector<float> generateVolume(int W, int H, int D) {
    std::vector<float> data(W*H*D, 0.0f);
    for(int z=0;z<D;++z) for(int y=0;y<H;++y) for(int x=0;x<W;++x){
        float nx=(x+0.5f)/W-0.5f, ny=(y+0.5f)/H-0.5f, nz=(z+0.5f)/D-0.5f;
        float r=sqrtf(nx*nx+ny*ny+nz*nz);
        float v=0.0f;
        if(r<0.45f && r>0.35f) v=0.75f+0.25f*sinf(nz*20.0f+nx*15.0f);
        if(r<0.18f) v=0.9f;
        float rxy=sqrtf(nx*nx+ny*ny);
        if(fabsf(rxy-0.28f)<0.015f && fabsf(nz)<0.04f) v=1.0f;
        data[z*W*H+y*W+x]=std::clamp(v,0.0f,1.0f);
    }
    return data;
}

static GLuint uploadVolume(const std::vector<float>& d, int W,int H,int D){
    GLuint tex=0; glCreateTextures(GL_TEXTURE_3D,1,&tex);
    glTextureStorage3D(tex,1,GL_R32F,W,H,D);
    glTextureSubImage3D(tex,0,0,0,0,W,H,D,GL_RED,GL_FLOAT,d.data());
    glTextureParameteri(tex,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTextureParameteri(tex,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
    return tex;
}

static GLuint buildTF(){
    const int N=256; std::vector<glm::vec4> tf(N,glm::vec4(0));
    for(int i=0;i<N;++i){
        float t=i/float(N-1);
        if(t>0.12f && t<0.42f){float a=(t-0.12f)/0.3f; tf[i]=glm::vec4(0.9f,0.5f,0.4f,a*0.35f);}
        if(t>=0.58f){float a=(t-0.58f)/0.42f; tf[i]=glm::vec4(1,1,0.9f,a*0.9f);}
        tf[i]=glm::clamp(tf[i],glm::vec4(0),glm::vec4(1));
    }
    GLuint tex=0; glCreateTextures(GL_TEXTURE_2D,1,&tex);
    glTextureStorage2D(tex,1,GL_RGBA32F,N,1);
    glTextureSubImage2D(tex,0,0,0,N,1,GL_RGBA,GL_FLOAT,tf.data());
    glTextureParameteri(tex,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTextureParameteri(tex,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    return tex;
}

// ---------------------------------------------------------------------------
// Cube VAO for fragment shader path
// ---------------------------------------------------------------------------
static GLuint createCubeVAO(GLuint& vbo, GLuint& ebo){
    float v[]={0,0,0,1,0,0,1,1,0,0,1,0,0,0,1,1,0,1,1,1,1,0,1,1};
    unsigned int idx[]={0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,2,3,7,2,7,6,0,4,7,0,7,3,1,2,6,1,6,5};
    glCreateBuffers(1,&vbo); glNamedBufferStorage(vbo,sizeof(v),v,0);
    glCreateBuffers(1,&ebo); glNamedBufferStorage(ebo,sizeof(idx),idx,0);
    GLuint vao=0; glCreateVertexArrays(1,&vao);
    glVertexArrayVertexBuffer(vao,0,vbo,0,3*sizeof(float));
    glVertexArrayElementBuffer(vao,ebo);
    glEnableVertexArrayAttrib(vao,0);
    glVertexArrayAttribFormat(vao,0,3,GL_FLOAT,GL_FALSE,0);
    glVertexArrayAttribBinding(vao,0,0);
    return vao;
}

// ---------------------------------------------------------------------------
// OrbitCamera implementation
// ---------------------------------------------------------------------------
#include <glm/gtc/matrix_transform.hpp>

glm::mat4 OrbitCamera::view() const {
    float y=glm::radians(yaw),p=glm::radians(pitch);
    glm::vec3 pos=target+dist*glm::vec3(cosf(p)*sinf(y),sinf(p),cosf(p)*cosf(y));
    return glm::lookAt(pos,target,glm::vec3(0,1,0));
}
glm::mat4 OrbitCamera::proj(float aspect) const {
    return glm::perspective(glm::radians(45.0f),aspect,0.01f,100.0f);
}
glm::vec3 OrbitCamera::position() const {
    float y=glm::radians(yaw),p=glm::radians(pitch);
    return target+dist*glm::vec3(cosf(p)*sinf(y),sinf(p),cosf(p)*cosf(y));
}

// ---------------------------------------------------------------------------
// ComputeRenderer implementation
// ---------------------------------------------------------------------------
void ComputeRenderer::createOutputTexture(int w, int h) {
    if(outputTex) glDeleteTextures(1,&outputTex);
    glCreateTextures(GL_TEXTURE_2D,1,&outputTex);
    glTextureStorage2D(outputTex,1,GL_RGBA32F,w,h);
    glTextureParameteri(outputTex,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTextureParameteri(outputTex,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    width=w; height=h;
}
void ComputeRenderer::destroyOutputTexture(){
    if(outputTex){glDeleteTextures(1,&outputTex); outputTex=0;}
}
void ComputeRenderer::init(int w, int h) {
    createOutputTexture(w,h);
    glCreateVertexArrays(1,&blitVAO);
}
void ComputeRenderer::resize(int w, int h) {
    if(w==width && h==height) return;
    createOutputTexture(w,h);
    tileX=0; tileY=0;
}
ComputeRenderer::~ComputeRenderer(){
    destroyOutputTexture();
    if(computeProgram) glDeleteProgram(computeProgram);
    if(blitProgram)    glDeleteProgram(blitProgram);
    if(blitVAO)        glDeleteVertexArrays(1,&blitVAO);
}

void ComputeRenderer::render(GLuint volTex, GLuint tfTex,
                              const OrbitCamera& cam,
                              float stepSize,
                              int workgroupSize) {
    glm::mat4 view = cam.view();
    glm::mat4 proj = cam.proj(float(width)/float(height?height:1));
    glm::mat4 invView = glm::inverse(view);
    glm::mat4 invProj = glm::inverse(proj);

    glUseProgram(computeProgram);
    glBindImageTexture(0, outputTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
    glBindTextureUnit(1, volTex);
    glBindTextureUnit(2, tfTex);

    glUniform1i(glGetUniformLocation(computeProgram,"uVolume"),  1);
    glUniform1i(glGetUniformLocation(computeProgram,"uTF"),      2);
    glUniform3fv(glGetUniformLocation(computeProgram,"uCamPos"),  1,glm::value_ptr(cam.position()));
    glUniformMatrix4fv(glGetUniformLocation(computeProgram,"uInvView"),1,GL_FALSE,glm::value_ptr(invView));
    glUniformMatrix4fv(glGetUniformLocation(computeProgram,"uInvProj"),1,GL_FALSE,glm::value_ptr(invProj));
    glUniform2i(glGetUniformLocation(computeProgram,"uResolution"),width,height);
    glUniform1f(glGetUniformLocation(computeProgram,"uStepSize"), stepSize);

    // Progressive tile dispatch
    int tileSizePx = workgroupSize * 4; // tiles span 4×4 workgroups
    int tilesX = (width  + tileSizePx - 1) / tileSizePx;
    int tilesY = (height + tileSizePx - 1) / tileSizePx;
    int totalTiles = tilesX * tilesY;

    for (int t = 0; t < tilesPerFrame && totalTiles > 0; ++t) {
        int idx = (tileY * tilesX + tileX) % totalTiles;
        int tx  = idx % tilesX;
        int ty  = idx / tilesX;

        glUniform2i(glGetUniformLocation(computeProgram,"uTileOffset"),
                    tx * tileSizePx, ty * tileSizePx);

        int groupsX = (tileSizePx + workgroupSize - 1) / workgroupSize;
        int groupsY = (tileSizePx + workgroupSize - 1) / workgroupSize;
        glDispatchCompute(groupsX, groupsY, 1);

        // Advance tile
        tileX++;
        if (tileX >= tilesX) { tileX = 0; tileY = (tileY+1) % tilesY; }
    }

    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    // Blit to screen
    glUseProgram(blitProgram);
    glBindTextureUnit(0, outputTex);
    glUniform1i(glGetUniformLocation(blitProgram,"uOutputTex"),0);
    glBindVertexArray(blitVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
static OrbitCamera g_cam;
static bool g_mouseDown=false;
static double g_lastX=0,g_lastY=0;
static void mouseBtnCb(GLFWwindow*,int btn,int act,int){
    if(btn==GLFW_MOUSE_BUTTON_LEFT)g_mouseDown=(act==GLFW_PRESS);}
static void cursorCb(GLFWwindow*,double x,double y){
    if(g_mouseDown && !ImGui::GetIO().WantCaptureMouse){
        g_cam.yaw  -=float(x-g_lastX)*0.5f;
        g_cam.pitch+=float(y-g_lastY)*0.5f;
        g_cam.pitch=std::clamp(g_cam.pitch,-85.f,85.f);}
    g_lastX=x; g_lastY=y;}
static void scrollCb(GLFWwindow*,double,double dy){
    if(!ImGui::GetIO().WantCaptureMouse)
        g_cam.dist=std::max(1.0f,g_cam.dist-float(dy)*0.2f);}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    if (!glfwInit()) { fprintf(stderr,"GLFW init failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* win = glfwCreateWindow(1280,720,"Module 12 – Compute Shader",nullptr,nullptr);
    if (!win) { fprintf(stderr,"Window creation failed\n"); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(0);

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

    // Build shaders
    // Compute shader
    std::string csSrc = readFile("shaders/raycast.comp");
    GLuint csShader   = compileShader(GL_COMPUTE_SHADER, csSrc.c_str());
    GLuint csProg     = linkComputeProgram(csShader);

    // Blit shader
    std::string blitVsrc = readFile("shaders/blit.vert");
    std::string blitFsrc = readFile("shaders/blit.frag");
    GLuint blitProg = linkProgram(
        compileShader(GL_VERTEX_SHADER,   blitVsrc.c_str()),
        compileShader(GL_FRAGMENT_SHADER, blitFsrc.c_str()));

    // Fragment shader path
    std::string fragVsrc = readFile("shaders/frag_raycast.vert");
    std::string fragFsrc = readFile("shaders/frag_raycast.frag");
    GLuint fragProg = linkProgram(
        compileShader(GL_VERTEX_SHADER,   fragVsrc.c_str()),
        compileShader(GL_FRAGMENT_SHADER, fragFsrc.c_str()));

    // Volume
    const int W=128,H=128,D=128;
    auto volData = generateVolume(W,H,D);
    GLuint volTex = uploadVolume(volData,W,H,D);
    GLuint tfTex  = buildTF();

    // Cube VAO for fragment path
    GLuint cubeVBO, cubeEBO;
    GLuint cubeVAO = createCubeVAO(cubeVBO, cubeEBO);

    // Compute renderer
    ComputeRenderer cr;
    int fbW=1280, fbH=720;
    cr.computeProgram = csProg;
    cr.blitProgram    = blitProg;
    cr.init(fbW, fbH);

    // GPU timer queries
    GLuint queries[2];
    glGenQueries(2, queries);
    double gpuMs = 0.0;

    // UI state
    bool useCompute     = true;
    float stepSize      = 0.005f;
    int workgroupIdx    = 1; // 0=4x4 1=8x8 2=16x16 3=32x32
    const char* wgItems[]= {"4×4","8×8","16×16","32×32"};
    int wgSizes[]        = {4,8,16,32};
    int tilesPerFrame    = 4;
    bool progressiveMode = false;

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);

    double prevTime=glfwGetTime(); int fc=0; float fps=0; double accT=0;

    while (!glfwWindowShouldClose(win)) {
        glfwPollEvents();
        double now=glfwGetTime(); double dt=now-prevTime; prevTime=now;
        fc++; accT+=dt;
        if(accT>=0.5){fps=float(fc)/float(accT);fc=0;accT=0;}

        int newFbW, newFbH;
        glfwGetFramebufferSize(win, &newFbW, &newFbH);
        if (newFbW != fbW || newFbH != fbH) {
            fbW=newFbW; fbH=newFbH;
            cr.resize(fbW, fbH);
        }

        glViewport(0,0,fbW,fbH);
        glClearColor(0.05f,0.05f,0.1f,1.0f);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);

        glQueryCounter(queries[0], GL_TIMESTAMP);

        if (useCompute) {
            cr.tilesPerFrame = progressiveMode ? tilesPerFrame : 9999;
            cr.render(volTex, tfTex, g_cam, stepSize, wgSizes[workgroupIdx]);
        } else {
            // Traditional fragment shader path
            float aspect = float(fbW)/float(fbH?fbH:1);
            glm::mat4 proj  = g_cam.proj(aspect);
            glm::mat4 view  = g_cam.view();
            glm::mat4 model = glm::translate(glm::mat4(1),glm::vec3(-0.5f));
            glm::mat4 mvp   = proj*view*model;
            glm::vec4 camOS = glm::inverse(model)*glm::vec4(g_cam.position(),1);

            glUseProgram(fragProg);
            glUniformMatrix4fv(glGetUniformLocation(fragProg,"uMVP"),  1,GL_FALSE,glm::value_ptr(mvp));
            glUniformMatrix4fv(glGetUniformLocation(fragProg,"uModel"),1,GL_FALSE,glm::value_ptr(model));
            glUniform3fv(glGetUniformLocation(fragProg,"uCamPos"),1,glm::value_ptr(glm::vec3(camOS)));
            glUniform1f(glGetUniformLocation(fragProg,"uStepSize"),stepSize);
            glUniform1i(glGetUniformLocation(fragProg,"uVolume"),0);
            glUniform1i(glGetUniformLocation(fragProg,"uTF"),1);
            glBindTextureUnit(0,volTex); glBindTextureUnit(1,tfTex);

            glBindVertexArray(cubeVAO);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
            glDrawElements(GL_TRIANGLES,36,GL_UNSIGNED_INT,nullptr);
            glDisable(GL_BLEND);
        }

        glQueryCounter(queries[1], GL_TIMESTAMP);
        GLint avail=0;
        glGetQueryObjectiv(queries[1],GL_QUERY_RESULT_AVAILABLE,&avail);
        if(avail){GLuint64 t0,t1;
            glGetQueryObjectui64v(queries[0],GL_QUERY_RESULT,&t0);
            glGetQueryObjectui64v(queries[1],GL_QUERY_RESULT,&t1);
            gpuMs=double(t1-t0)/1e6;}

        // ImGui
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(10,10),ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(380,350),ImGuiCond_Always);
        ImGui::Begin("Compute Shader Controls");
        ImGui::Text("FPS: %.1f  |  GPU: %.2f ms", fps, gpuMs);
        ImGui::Separator();

        ImGui::RadioButton("Compute Shader Path", &(int&)useCompute, 1);
        ImGui::SameLine();
        ImGui::RadioButton("Fragment Shader Path", &(int&)useCompute, 0);
        ImGui::Separator();

        if(useCompute){
            ImGui::Combo("Workgroup Size", &workgroupIdx, wgItems, 4);
            ImGui::Checkbox("Progressive Rendering", &progressiveMode);
            if(progressiveMode){
                ImGui::SliderInt("Tiles/Frame", &tilesPerFrame, 1, 64);
                ImGui::TextWrapped("Progressive: only updates %d tiles per frame,\n"
                                   "reducing single-frame latency but showing\n"
                                   "partial updates while moving.",tilesPerFrame);
            }
        }

        ImGui::SliderFloat("Step Size",&stepSize,0.002f,0.015f,"%.4f");

        ImGui::Separator();
        ImGui::TextWrapped(
            "Compute Path:\n"
            "  CS writes to image2D → blit to screen\n"
            "  One invocation = one pixel\n"
            "  Workgroup = local tile on GPU\n\n"
            "Fragment Path:\n"
            "  Back-face cube → ray direction from rasterizer\n"
            "  Standard ray marching in fragment shader");
        ImGui::End();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(win);
    }

    glDeleteTextures(1,&volTex);
    glDeleteTextures(1,&tfTex);
    glDeleteProgram(fragProg);
    glDeleteVertexArrays(1,&cubeVAO);
    glDeleteBuffers(1,&cubeVBO);
    glDeleteBuffers(1,&cubeEBO);
    glDeleteQueries(2,queries);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
