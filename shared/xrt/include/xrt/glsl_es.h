#pragma once

#include <string>

namespace xrt {

bool translateToEs(const std::string& source, bool vertex, std::string& out, std::string* log);
bool validateEs(const std::string& source, bool vertex, std::string* log);

}
