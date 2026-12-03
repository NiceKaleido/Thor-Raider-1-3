#include "xrt/platform.h"
#include "xrt/runtime.h"
#include "xrt/glsl_es.h"

#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

#include <cstdio>
#include <map>
#include <set>
#include <mutex>
#include <string>
#include <vector>

namespace xrt {

namespace {

using GLenum = uint32_t;
using GLuint = uint32_t;
using GLint = int32_t;
using GLsizei = int32_t;
using GLboolean = uint8_t;
using GLbitfield = uint32_t;
using GLintptr = intptr_t;
using GLsizeiptr = intptr_t;

constexpr GLenum kBptc = 0x8e8c, kBptcSrgb = 0x8e8d, kRgba8 = 0x8058, kSrgb8A8 = 0x8c43, kRgba = 0x1908, kUByte = 0x1401;

#define XRT_GL_PASSTHROUGH(X)                                                                                         \
    X(void, glClear, (GLbitfield a), (a))                                                                              \
    X(void, glPolygonOffset, (float a, float b), (a, b))                                                               \
    X(void, glTexParameteri, (GLenum a, GLenum b, GLint c), (a, b, c))                                                 \
    X(void, glDeleteTextures, (GLsizei a, const GLuint* b), (a, b))                                                    \
    X(void, glClearColor, (float a, float b, float c, float d), (a, b, c, d))                                          \
    X(void, glDrawElements, (GLenum a, GLsizei b, GLenum c, const void* d), (a, b, c, d))                              \
    X(void, glDisable, (GLenum a), (a))                                                                                \
    X(void, glEnable, (GLenum a), (a))                                                                                 \
    X(void, glDepthFunc, (GLenum a), (a))                                                                              \
    X(void, glBindTexture, (GLenum a, GLuint b), (a, b))                                                               \
    X(void, glGetIntegerv, (GLenum a, GLint* b), (a, b))                                                               \
    X(void, glReadPixels, (GLint a, GLint b, GLsizei c, GLsizei d, GLenum e, GLenum f, void* g), (a, b, c, d, e, f, g)) \
    X(void, glBlendFunc, (GLenum a, GLenum b), (a, b))                                                                 \
    X(void, glFrontFace, (GLenum a), (a))                                                                              \
    X(void, glScissor, (GLint a, GLint b, GLsizei c, GLsizei d), (a, b, c, d))                                         \
    X(void, glDepthMask, (GLboolean a), (a))                                                                           \
    X(void, glCullFace, (GLenum a), (a))                                                                               \
    X(void, glGenTextures, (GLsizei a, GLuint* b), (a, b))                                                             \
    X(void, glViewport, (GLint a, GLint b, GLsizei c, GLsizei d), (a, b, c, d))                                        \
    X(void, glBlendEquation, (GLenum a), (a))                                                                          \
    X(void, glActiveTexture, (GLenum a), (a))                                                                          \
    X(void, glTexImage3D, (GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLsizei f, GLint g, GLenum h, GLenum i, const void* j), (a, b, c, d, e, f, g, h, i, j)) \
    X(void, glTexSubImage3D, (GLenum a, GLint b, GLint c, GLint d, GLint e, GLsizei f, GLsizei g, GLsizei h, GLenum i, GLenum j, const void* k), (a, b, c, d, e, f, g, h, i, j, k)) \
    X(void, glTexImage2D, (GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLint f, GLenum g, GLenum h, const void* i), (a, b, c, d, e, f, g, h, i)) \
    X(void, glGetInternalformativ, (GLenum a, GLenum b, GLenum c, GLsizei d, GLint* e), (a, b, c, d, e))               \
    X(void, glGenFramebuffers, (GLsizei a, GLuint* b), (a, b))                                                         \
    X(void, glDeleteFramebuffers, (GLsizei a, const GLuint* b), (a, b))                                                \
    X(void, glBindFramebuffer, (GLenum a, GLuint b), (a, b))                                                           \
    X(void, glFramebufferTextureLayer, (GLenum a, GLenum b, GLuint c, GLint d, GLint e), (a, b, c, d, e))              \
    X(void, glFramebufferRenderbuffer, (GLenum a, GLenum b, GLenum c, GLuint d), (a, b, c, d))                         \
    X(GLenum, glCheckFramebufferStatus, (GLenum a), (a))                                                               \
    X(GLuint, glCreateProgram, (), ())                                                                                 \
    X(void, glDeleteProgram, (GLuint a), (a))                                                                          \
    X(void, glLinkProgram, (GLuint a), (a))                                                                            \
    X(void, glUseProgram, (GLuint a), (a))                                                                             \
    X(void, glGetProgramInfoLog, (GLuint a, GLsizei b, GLsizei* c, char* d), (a, b, c, d))                             \
    X(GLuint, glCreateShader, (GLenum a), (a))                                                                         \
    X(void, glDeleteShader, (GLuint a), (a))                                                                           \
    X(void, glAttachShader, (GLuint a, GLuint b), (a, b))                                                              \
    X(void, glCompileShader, (GLuint a), (a))                                                                          \
    X(void, glGetShaderInfoLog, (GLuint a, GLsizei b, GLsizei* c, char* d), (a, b, c, d))                              \
    X(void, glGetShaderiv, (GLuint a, GLenum b, GLint* c), (a, b, c))                                                  \
    X(GLint, glGetUniformLocation, (GLuint a, const char* b), (a, b))                                                  \
    X(void, glUniform1iv, (GLint a, GLsizei b, const GLint* c), (a, b, c))                                             \
    X(void, glUniform1fv, (GLint a, GLsizei b, const float* c), (a, b, c))                                             \
    X(void, glUniform2fv, (GLint a, GLsizei b, const float* c), (a, b, c))                                             \
    X(void, glUniform3fv, (GLint a, GLsizei b, const float* c), (a, b, c))                                             \
    X(void, glUniform4fv, (GLint a, GLsizei b, const float* c), (a, b, c))                                             \
    X(void, glUniformMatrix4fv, (GLint a, GLsizei b, GLboolean c, const float* d), (a, b, c, d))                       \
    X(void, glBindAttribLocation, (GLuint a, GLuint b, const char* c), (a, b, c))                                      \
    X(void, glEnableVertexAttribArray, (GLuint a), (a))                                                                \
    X(void, glDisableVertexAttribArray, (GLuint a), (a))                                                               \
    X(void, glVertexAttribPointer, (GLuint a, GLint b, GLenum c, GLboolean d, GLsizei e, const void* f), (a, b, c, d, e, f)) \
    X(void, glGetProgramiv, (GLuint a, GLenum b, GLint* c), (a, b, c))                                                 \
    X(void, glGenBuffers, (GLsizei a, GLuint* b), (a, b))                                                              \
    X(void, glDeleteBuffers, (GLsizei a, const GLuint* b), (a, b))                                                     \
    X(void, glBindBuffer, (GLenum a, GLuint b), (a, b))                                                                \
    X(void, glBufferData, (GLenum a, GLsizeiptr b, const void* c, GLenum d), (a, b, c, d))                             \
    X(void, glBufferSubData, (GLenum a, GLintptr b, GLsizeiptr c, const void* d), (a, b, c, d))                        \
    X(void, glGenVertexArrays, (GLsizei a, GLuint* b), (a, b))                                                         \
    X(void, glDeleteVertexArrays, (GLsizei a, const GLuint* b), (a, b))                                                \
    X(void, glBindVertexArray, (GLuint a), (a))                                                                        \
    X(void, glGenSamplers, (GLsizei a, GLuint* b), (a, b))                                                             \
    X(void, glDeleteSamplers, (GLsizei a, const GLuint* b), (a, b))                                                    \
    X(void, glBindSampler, (GLuint a, GLuint b), (a, b))                                                               \
    X(void, glSamplerParameteri, (GLuint a, GLenum b, GLint c), (a, b, c))                                             \
    X(void, glSamplerParameterfv, (GLuint a, GLenum b, const float* c), (a, b, c))                                     \
    X(void, glCompressedTexImage2D, (GLenum a, GLint b, GLenum c, GLsizei d, GLsizei e, GLint f, GLsizei g, const void* h), (a, b, c, d, e, f, g, h)) \
    X(void, glCompressedTexImage3D, (GLenum a, GLint b, GLenum c, GLsizei d, GLsizei e, GLsizei f, GLint g, GLsizei h, const void* i), (a, b, c, d, e, f, g, h, i)) \
    X(void, glCompressedTexSubImage3D, (GLenum a, GLint b, GLint c, GLint d, GLint e, GLsizei f, GLsizei g, GLsizei h, GLenum i, GLsizei j, const void* k), (a, b, c, d, e, f, g, h, i, j, k)) \
    X(void, glDrawBuffer, (GLenum a), (a))                                                                             \
    X(void, glDrawBuffers, (GLsizei a, const GLenum* b), (a, b))                                                       \
    X(void, glShaderSource, (GLuint a, GLsizei b, const char* const* c, const GLint* d), (a, b, c, d))

#define XRT_GL_PTR(ret, name, params, args) ret(*p_##name) params = nullptr;
XRT_GL_PASSTHROUGH(XRT_GL_PTR)

bool gLoaded = false;
bool gContext = false;

void loadGL() {
    if (gLoaded) return;
#define XRT_GL_LOAD(ret, name, params, args) p_##name = reinterpret_cast<decltype(p_##name)>(platform().glProc(#name));
    XRT_GL_PASSTHROUGH(XRT_GL_LOAD)
    gLoaded = true;
}

std::vector<uint8_t> decodeBc7(GLsizei w, GLsizei h, GLsizei layers, const void* data) {
    GLsizei bw = (w + 3) / 4, bh = (h + 3) / 4;
    std::vector<uint8_t> out(size_t(w) * size_t(h) * size_t(layers) * 4);
    const auto* src = static_cast<const uint8_t*>(data);
    uint8_t block[4 * 4 * 4];
    for (GLsizei l = 0; l < layers; ++l) {
        uint8_t* dst = out.data() + size_t(l) * size_t(w) * size_t(h) * 4;
        for (GLsizei by = 0; by < bh; ++by) {
            for (GLsizei bx = 0; bx < bw; ++bx) {
                bcdec_bc7(src, block, 16);
                src += 16;
                for (int y = 0; y < 4; ++y) {
                    int py = by * 4 + y;
                    if (py >= h) break;
                    int cw = std::min(4, w - bx * 4);
                    std::memcpy(dst + (size_t(py) * size_t(w) + size_t(bx) * 4) * 4, block + y * 16, size_t(cw) * 4);
                }
            }
        }
    }
    return out;
}

bool isBptc(GLenum f) { return f == kBptc || f == kBptcSrgb; }
bool needDecode(GLenum f) { return isBptc(f) && !platform().supportsBptc(); }

void w_glCompressedTexImage2D(GLenum t, GLint level, GLenum fmt, GLsizei w, GLsizei h, GLint border, GLsizei size, const void* data) {
    if (!needDecode(fmt)) return p_glCompressedTexImage2D(t, level, fmt, w, h, border, size, data);
    std::vector<uint8_t> rgba;
    if (data) rgba = decodeBc7(w, h, 1, data);
    p_glTexImage2D(t, level, GLint(fmt == kBptcSrgb ? kSrgb8A8 : kRgba8), w, h, 0, kRgba, kUByte, data ? rgba.data() : nullptr);
}

void w_glCompressedTexImage3D(GLenum t, GLint level, GLenum fmt, GLsizei w, GLsizei h, GLsizei d, GLint border, GLsizei size,
                              const void* data) {
    if (!needDecode(fmt)) return p_glCompressedTexImage3D(t, level, fmt, w, h, d, border, size, data);
    std::vector<uint8_t> rgba;
    if (data) rgba = decodeBc7(w, h, d, data);
    p_glTexImage3D(t, level, GLint(fmt == kBptcSrgb ? kSrgb8A8 : kRgba8), w, h, d, 0, kRgba, kUByte, data ? rgba.data() : nullptr);
}

void w_glCompressedTexSubImage3D(GLenum t, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum fmt,
                                 GLsizei size, const void* data) {
    if (!needDecode(fmt)) return p_glCompressedTexSubImage3D(t, level, x, y, z, w, h, d, fmt, size, data);
    std::vector<uint8_t> rgba = decodeBc7(w, h, d, data);
    p_glTexSubImage3D(t, level, x, y, z, w, h, d, kRgba, kUByte, rgba.data());
}

void w_glGetInternalformativ(GLenum t, GLenum fmt, GLenum pname, GLsizei count, GLint* params) {
    if (isBptc(fmt) && !platform().supportsBptc()) {
        if (pname == 0x826f && count > 0) {
            params[0] = 1;
            return;
        }
        fmt = fmt == kBptcSrgb ? kSrgb8A8 : kRgba8;
    }
    p_glGetInternalformativ(t, fmt, pname, count, params);
}

void w_glDrawBuffer(GLenum b) {
    if (!platform().isGLES()) return p_glDrawBuffer(b);
    p_glDrawBuffers(1, &b);
}

std::mutex gShaderMu;
std::map<GLuint, GLenum> gShaderTypes;

GLuint w_glCreateShader(GLenum type) {
    GLuint s = p_glCreateShader(type);
    std::lock_guard g(gShaderMu);
    gShaderTypes[s] = type;
    return s;
}

void w_glShaderSource(GLuint shader, GLsizei count, const char* const* strings, const GLint* lengths) {
    std::string all;
    for (GLsizei i = 0; i < count; ++i) all += lengths && lengths[i] >= 0 ? std::string(strings[i], size_t(lengths[i])) : std::string(strings[i]);
    if (getenv("XRT_DUMP_SHADERS")) fprintf(stderr, "---- shader %u ----\n%s\n", shader, all.c_str());
    if (platform().isGLES()) {
        bool vertex;
        {
            std::lock_guard g(gShaderMu);
            vertex = gShaderTypes[shader] == 0x8b31;
        }
        std::string es, log;
        if (translateToEs(all, vertex, es, &log)) all = es;
        else fprintf(stderr, "xrt gl: shader %u could not be translated to GLSL ES:\n%s\n", shader, log.c_str());
    }
    const char* p = all.c_str();
    p_glShaderSource(shader, 1, &p, nullptr);
}

void w_glCompileShader(GLuint s) {
    p_glCompileShader(s);
    GLint ok = 0;
    p_glGetShaderiv(s, 0x8b81, &ok);
    if (!ok) {
        char log[4096];
        GLsizei n = 0;
        p_glGetShaderInfoLog(s, sizeof log, &n, log);
        fprintf(stderr, "xrt gl: shader %u failed to compile:\n%.*s\n", s, int(n), log);
    }
}

void w_glLinkProgram(GLuint p) {
    p_glLinkProgram(p);
    GLint ok = 0;
    p_glGetProgramiv(p, 0x8b82, &ok);
    if (!ok) {
        char log[4096];
        GLsizei n = 0;
        p_glGetProgramInfoLog(p, sizeof log, &n, log);
        fprintf(stderr, "xrt gl: program %u failed to link:\n%.*s\n", p, int(n), log);
    }
}

#define XRT_GL_SPECIAL(X)                                                                                              \
    X(glCompressedTexImage2D) X(glCompressedTexImage3D) X(glCompressedTexSubImage3D) X(glGetInternalformativ)        \
    X(glDrawBuffer) X(glShaderSource) X(glCompileShader) X(glLinkProgram) X(glCreateShader)

std::mutex gTraceMu;
std::set<std::string> gTraced;
void traceOnce(const char* fn, uint64_t a, uint64_t b, uint64_t c) {
    static const bool on = getenv("XRT_TRACE_GL") != nullptr;
    if (!on) return;
    char buf[160];
    snprintf(buf, sizeof buf, "%s %#llx %#llx %#llx", fn, (unsigned long long)a, (unsigned long long)b, (unsigned long long)c);
    std::lock_guard g(gTraceMu);
    if (gTraced.insert(buf).second) fprintf(stderr, "xrt gl trace: %s\n", buf);
}

#define XRT_GL_WRAP(ret, name, params, args)                                                                           \
    ret pass_##name params { return p_##name args; }
XRT_GL_PASSTHROUGH(XRT_GL_WRAP)

void t_glEnable(GLenum c) { traceOnce("glEnable", c, 0, 0); p_glEnable(c); }
void t_glDisable(GLenum c) { traceOnce("glDisable", c, 0, 0); p_glDisable(c); }
constexpr GLenum kBgra = 0x80e1, kRev8888 = 0x8367, kDepth = 0x1902, kUShort = 0x1403, kUInt = 0x1405, kFloat = 0x1406;

bool fixupUpload(GLenum& format, GLenum& type, GLsizei pixels, const void*& data, std::vector<uint8_t>& tmp) {
    if (!platform().isGLES() || format != kBgra) return false;
    if (type != kRev8888 && type != kUByte) return false;
    if (data) {
        tmp.resize(size_t(pixels) * 4);
        const auto* src = static_cast<const uint8_t*>(data);
        for (GLsizei i = 0; i < pixels; ++i) {
            tmp[size_t(i) * 4 + 0] = src[size_t(i) * 4 + 2];
            tmp[size_t(i) * 4 + 1] = src[size_t(i) * 4 + 1];
            tmp[size_t(i) * 4 + 2] = src[size_t(i) * 4 + 0];
            tmp[size_t(i) * 4 + 3] = src[size_t(i) * 4 + 3];
        }
        data = tmp.data();
    }
    format = kRgba;
    type = kUByte;
    return true;
}

GLint sizedInternal(GLint internal, GLenum format, GLenum type) {
    if (!platform().isGLES()) return internal;
    if (GLenum(internal) == kDepth) return type == kUShort ? 0x81a5 : type == kFloat ? 0x8cac : 0x81a6;
    if (GLenum(internal) == kRgba && format == kRgba && type == kUByte) return GLint(kRgba8);
    return internal;
}

void t_glTexImage3D(GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLsizei f, GLint g, GLenum h, GLenum i, const void* j) {
    traceOnce("glTexImage3D", GLenum(c), h, i);
    std::vector<uint8_t> tmp;
    fixupUpload(h, i, d * e * f, j, tmp);
    p_glTexImage3D(a, b, sizedInternal(c, h, i), d, e, f, g, h, i, j);
}
void t_glTexSubImage3D(GLenum a, GLint b, GLint c, GLint d, GLint e, GLsizei f, GLsizei g, GLsizei h, GLenum i, GLenum j, const void* k) {
    traceOnce("glTexSubImage3D", 0, i, j);
    std::vector<uint8_t> tmp;
    fixupUpload(i, j, f * g * h, k, tmp);
    p_glTexSubImage3D(a, b, c, d, e, f, g, h, i, j, k);
}
void t_glTexImage2D(GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLint f, GLenum g, GLenum h, const void* i) {
    traceOnce("glTexImage2D", GLenum(c), g, h);
    std::vector<uint8_t> tmp;
    fixupUpload(g, h, d * e, i, tmp);
    p_glTexImage2D(a, b, sizedInternal(c, g, h), d, e, f, g, h, i);
}
void t_glReadPixels(GLint a, GLint b, GLsizei c, GLsizei d, GLenum e, GLenum f, void* g) {
    traceOnce("glReadPixels", e, f, 0);
    p_glReadPixels(a, b, c, d, e, f, g);
}
void t_glFramebufferRenderbuffer(GLenum a, GLenum b, GLenum c, GLuint d) {
    traceOnce("glFramebufferRenderbuffer", a, b, c);
    p_glFramebufferRenderbuffer(a, b, c, d);
}

uint64_t wglCreateContext(uint64_t) {
    if (!gContext) {
        if (!platform().createGLContext()) Runtime::get().fatal("platform GL context creation failed");
        gContext = true;
        loadGL();
    }
    return 0x70001;
}
uint64_t wglCreateContextAttribsARB(uint64_t hdc, uint64_t, const int32_t*) { return wglCreateContext(hdc); }
uint32_t wglDeleteContext(uint64_t) { return 1; }
uint32_t wglMakeCurrent(uint64_t, uint64_t ctx) { return platform().makeCurrent(ctx != 0) ? 1 : 0; }
uint32_t wglChoosePixelFormatARB(uint64_t, const int32_t*, const float*, uint32_t max, int32_t* formats, uint32_t* num) {
    if (max > 0 && formats) formats[0] = 1;
    if (num) *num = 1;
    return 1;
}
uint32_t wglSwapIntervalEXT(int32_t i) {
    platform().setSwapInterval(i);
    return 1;
}

uint64_t wglGetProcAddress(const char* name) {
    Runtime& rt = Runtime::get();
    if (!rt.nativeExportExists("opengl32.dll", name)) {
        fprintf(stderr, "xrt gl: wglGetProcAddress(%s) unsupported\n", name);
        return 0;
    }
    return rt.resolveImport("opengl32.dll", name);
}

}

void registerOpenGL(Runtime& rt) {
    const char* d = "opengl32.dll";
#define XRT_GL_DEF(ret, name, params, args) rt.def<&pass_##name>(d, #name);
    XRT_GL_PASSTHROUGH(XRT_GL_DEF)
#define XRT_GL_DEF_SPECIAL(name) rt.def<&w_##name>(d, #name);
    XRT_GL_SPECIAL(XRT_GL_DEF_SPECIAL)
    rt.def<&t_glEnable>(d, "glEnable");
    rt.def<&t_glDisable>(d, "glDisable");
    rt.def<&t_glTexImage3D>(d, "glTexImage3D");
    rt.def<&t_glTexSubImage3D>(d, "glTexSubImage3D");
    rt.def<&t_glTexImage2D>(d, "glTexImage2D");
    rt.def<&t_glReadPixels>(d, "glReadPixels");
    rt.def<&t_glFramebufferRenderbuffer>(d, "glFramebufferRenderbuffer");
    rt.def<&wglCreateContext>(d, "wglCreateContext");
    rt.def<&wglCreateContextAttribsARB>(d, "wglCreateContextAttribsARB");
    rt.def<&wglDeleteContext>(d, "wglDeleteContext");
    rt.def<&wglMakeCurrent>(d, "wglMakeCurrent");
    rt.def<&wglChoosePixelFormatARB>(d, "wglChoosePixelFormatARB");
    rt.def<&wglSwapIntervalEXT>(d, "wglSwapIntervalEXT");
    rt.def<&wglGetProcAddress>(d, "wglGetProcAddress");
}

}
