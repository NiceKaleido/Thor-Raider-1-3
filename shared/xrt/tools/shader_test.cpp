#include "xrt/glsl_es.h"

#include <cstdio>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: xrt-shadertest <shader dump from XRT_DUMP_SHADERS> [--print N]\n");
        return 2;
    }
    int printId = argc >= 4 ? std::stoi(argv[3]) : -1;
    std::ifstream in(argv[1]);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string all = ss.str();
    std::regex header(R"(---- shader (\d+) ----\n)");
    std::sregex_iterator it(all.begin(), all.end(), header), end;
    std::vector<std::pair<int, size_t>> marks;
    for (; it != end; ++it) marks.emplace_back(std::stoi((*it)[1]), size_t(it->position() + it->length()));
    std::set<std::string> seen;
    int ok = 0, bad = 0;
    for (size_t i = 0; i < marks.size(); ++i) {
        size_t stop = i + 1 < marks.size() ? all.rfind("---- shader", marks[i + 1].second) : all.size();
        std::string body = all.substr(marks[i].second, stop - marks[i].second);
        size_t cut = body.find("\n! shader:");
        if (cut != std::string::npos) body.resize(cut);
        cut = body.find("\nxrt");
        if (cut != std::string::npos) body.resize(cut);
        if (!seen.insert(body).second) continue;
        bool vertex = body.find("gl_Position") != std::string::npos;
        std::string es, log;
        if (!xrt::translateToEs(body, vertex, es, &log)) {
            ++bad;
            fprintf(stderr, "shader %d: translate failed: %s\n", marks[i].first, log.c_str());
            continue;
        }
        if (!xrt::validateEs(es, vertex, &log)) {
            ++bad;
            fprintf(stderr, "shader %d: ES validation failed: %s\n", marks[i].first, log.c_str());
            continue;
        }
        if (marks[i].first == printId) printf("%s\n", es.c_str());
        ++ok;
    }
    printf("unique %zu, ok %d, failed %d\n", seen.size(), ok, bad);
    return bad ? 1 : 0;
}
