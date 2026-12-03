#include "xrt/glsl_es.h"

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_glsl.hpp>

#include <functional>
#include <mutex>
#include <regex>
#include <unordered_map>

namespace xrt {

namespace {

std::once_flag gInit;
std::mutex gCacheMu;
std::unordered_map<size_t, std::string> gCache;

std::string stripLayouts(const std::string& s) {
    static const std::regex both(R"(layout\(location = \d+, binding = \d+\) )");
    static const std::regex loc(R"(layout\(location = \d+\) )");
    static const std::regex bind(R"(layout\(binding = \d+\) )");
    std::string r = std::regex_replace(s, both, "");
    r = std::regex_replace(r, loc, "");
    r = std::regex_replace(r, bind, "");
    return r;
}

}

bool translateToEs(const std::string& source, bool vertex, std::string& out, std::string* log) {
    size_t key = std::hash<std::string>{}(source) ^ (vertex ? 0x9e3779b97f4a7c15ull : 0);
    {
        std::lock_guard g(gCacheMu);
        auto it = gCache.find(key);
        if (it != gCache.end()) {
            out = it->second;
            return true;
        }
    }
    std::call_once(gInit, [] { glslang::InitializeProcess(); });
    std::string src = std::regex_replace(source, std::regex(R"(#version[^\n]*)"), "#version 330 core",
                                         std::regex_constants::format_first_only);
    EShLanguage stage = vertex ? EShLangVertex : EShLangFragment;
    glslang::TShader shader(stage);
    const char* text = src.c_str();
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientOpenGL, 100);
    shader.setEnvClient(glslang::EShClientOpenGL, glslang::EShTargetOpenGL_450);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    shader.setAutoMapLocations(true);
    shader.setAutoMapBindings(true);
    if (!shader.parse(GetDefaultResources(), 330, false, EShMsgDefault)) {
        if (log) *log = shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(EShMsgDefault)) {
        if (log) *log = program.getInfoLog();
        return false;
    }
    std::vector<uint32_t> spirv;
    glslang::SpvOptions opts;
    opts.generateDebugInfo = true;
    opts.disableOptimizer = true;
    glslang::GlslangToSpv(*program.getIntermediate(stage), spirv, &opts);
    try {
        spirv_cross::CompilerGLSL glsl(std::move(spirv));
        auto co = glsl.get_common_options();
        co.es = true;
        co.version = 320;
        co.enable_420pack_extension = false;
        glsl.set_common_options(co);
        out = stripLayouts(glsl.compile());
    } catch (const std::exception& e) {
        if (log) *log = e.what();
        return false;
    }
    std::lock_guard g(gCacheMu);
    gCache[key] = out;
    return true;
}

bool validateEs(const std::string& source, bool vertex, std::string* log) {
    std::call_once(gInit, [] { glslang::InitializeProcess(); });
    EShLanguage stage = vertex ? EShLangVertex : EShLangFragment;
    glslang::TShader shader(stage);
    const char* text = source.c_str();
    shader.setStrings(&text, 1);
    bool ok = shader.parse(GetDefaultResources(), 320, ENoProfile, false, false, EShMsgDefault);
    if (!ok && log) *log = shader.getInfoLog();
    return ok;
}

}
