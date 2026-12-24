#pragma once
#include <cstdlib>
#include <string>
namespace env {
inline std::string getEnvVar(const char *name) { const char *value = getenv(name); return value ? value : ""; }
}
