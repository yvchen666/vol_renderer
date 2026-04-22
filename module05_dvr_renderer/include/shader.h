#pragma once
#include <glad/gl.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstdio>
#include <fstream>
#include <sstream>

struct Shader {
    GLuint id = 0;

    Shader(const char* vertPath, const char* fragPath)
    {
        auto readFile = [](const char* path) -> std::string {
            std::ifstream f(path);
            if (!f.is_open()) {
                fprintf(stderr, "[ERROR] Cannot open shader: %s\n", path);
                return "";
            }
            std::ostringstream ss;
            ss << f.rdbuf();
            return ss.str();
        };

        auto compile = [](GLenum type, const std::string& src) -> GLuint {
            GLuint s = glCreateShader(type);
            const char* c = src.c_str();
            glShaderSource(s, 1, &c, nullptr);
            glCompileShader(s);
            GLint ok;
            glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                char log[2048];
                glGetShaderInfoLog(s, sizeof(log), nullptr, log);
                fprintf(stderr, "[GLSL Compile Error]\n%s\n", log);
            }
            return s;
        };

        std::string vsSrc = readFile(vertPath);
        std::string fsSrc = readFile(fragPath);

        GLuint v = compile(GL_VERTEX_SHADER,   vsSrc);
        GLuint f = compile(GL_FRAGMENT_SHADER, fsSrc);

        id = glCreateProgram();
        glAttachShader(id, v);
        glAttachShader(id, f);
        glLinkProgram(id);

        GLint ok;
        glGetProgramiv(id, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetProgramInfoLog(id, sizeof(log), nullptr, log);
            fprintf(stderr, "[GLSL Link Error]\n%s\n", log);
        }
        glDeleteShader(v);
        glDeleteShader(f);
    }

    void use() const { glUseProgram(id); }

    void setInt(const char* name, int v) const
    {
        glUniform1i(glGetUniformLocation(id, name), v);
    }

    void setFloat(const char* name, float v) const
    {
        glUniform1f(glGetUniformLocation(id, name), v);
    }

    void setVec3(const char* name, glm::vec3 v) const
    {
        glUniform3fv(glGetUniformLocation(id, name), 1, glm::value_ptr(v));
    }

    void setMat4(const char* name, const glm::mat4& m) const
    {
        glUniformMatrix4fv(glGetUniformLocation(id, name), 1, GL_FALSE, glm::value_ptr(m));
    }

    ~Shader()
    {
        if (id) glDeleteProgram(id);
    }

    // 禁止复制
    Shader(const Shader&)            = delete;
    Shader& operator=(const Shader&) = delete;

    // 允许移动
    Shader(Shader&& o) noexcept : id(o.id) { o.id = 0; }
};
