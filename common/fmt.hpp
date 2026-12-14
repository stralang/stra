#pragma once

#include "containers.hpp"
#include <sstream>
#include <string>

// Helper to format strings. write to `_out <<`
#define fmtString(block)                                                       \
  [&]() -> String {                                                            \
    std::ostringstream _out;                                                   \
    block;                                                                     \
    std::string cpp_str = _out.str();                                          \
    return String{(uint8_t *)cpp_str.data(), cpp_str.size()};                  \
  }()
