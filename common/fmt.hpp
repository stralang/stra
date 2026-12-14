#pragma once

#include "containers.hpp"
#include <cstring>
#include <sched.h>
#include <sstream>
#include <string>

// Helper to format strings. write to `_out <<`
#define fmtString(block)                                                       \
  [&]() -> String {                                                            \
    std::ostringstream _out;                                                   \
    block;                                                                     \
    std::string cpp_str = _out.str();                                          \
    uint8_t *buf = new uint8_t[cpp_str.size()];                                \
    memcpy(buf, cpp_str.data(), cpp_str.size());                               \
    return String{buf, cpp_str.size()};                                        \
  }()
