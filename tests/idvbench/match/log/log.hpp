#pragma once
#include <cstdio>
#include <string>
struct Logger {
  static void info(const std::string &text) { puts(text.c_str()); }
  static void warn(const std::string &text) { puts(text.c_str()); }
};
