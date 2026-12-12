#pragma once

#include "allocator.hpp"
#include "containers.hpp"
#include "srcloc.hpp"

enum class LogLevel {
  Info,
  Warn,
  Error,
};

struct Logger {
  Allocator *allocator;
  void (*func)(Logger *self, String message, SrcLoc source_location,
               LogLevel level);
  void *data;

  inline void info(String message, SrcLoc source_location) {
    this->func(this, message, source_location, LogLevel::Info);
  }

  inline void warn(String message, SrcLoc source_location) {
    this->func(this, message, source_location, LogLevel::Warn);
  }

  inline void error(String message, SrcLoc source_location) {
    this->func(this, message, source_location, LogLevel::Error);
  }
};
