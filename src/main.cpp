#include "allocator.hpp"
#include "codegen/codegen.hpp"
#include "common/debug.hpp"
#include "common/defer.hpp"
#include "containers.hpp"
#include "helper.hpp"
#include "logger.hpp"
#include "parser.hpp"
#include "print.hpp"
#include "rir/debug.hpp"
#include "rir/rir.hpp"
#include "rir/type.hpp"
#include "symbol.hpp"
#include "tokenizer.hpp"
#include "uir/analysis/analysis.hpp"
#include "uir/debug.hpp"
#include "uir/environment.hpp"
#include "uir/uir.hpp"
#include "uirgen/uirgen.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

// disable leak detection
// Alot of memory is leaked on exit, ASan will catch that.
extern "C" const char *__asan_default_options() { return "detect_leaks=0"; }

namespace fs = std::filesystem;

const char *NAME = "Stra";
const char *VERSION = "0";

enum class EmitMode {
  AST,
  UIR,
  RIR,
  LLVM,
  Assembly,
  Object,
  Executable,
};

enum class Linker {
  Clang,
  LD,
};

void link(Linker linker, Slice<String> outputs, EmitMode emit,
          String output_path, Environment *env) {
  std::string cmd;

  switch (linker) {
  case Linker::Clang: {
    cmd = "clang";
    break;
  }
  case Linker::LD: {
    cmd = "ld";
    break;
  }
  }

  // Get Objects
  for (size_t i = 0; i < outputs.len; i++) {
    String output = outputs.ptr[i];
    std::string cpp_output((const char *)output.ptr, output.len);

    cmd.push_back(' ');
    cmd.append(cpp_output);
  }

  // Linker Scripts
  for (size_t i = 0; i < env->linker_scripts.length; i++) {
    String *path = env->linker_scripts.data.ptr + i;
    std::string script_path((const char *)path->ptr, path->len);
    cmd.append("-Wl,-T ");
    cmd.append(script_path);
  }

  // Link Directories
  for (size_t i = 0; i < env->link_directories.length; i++) {
    String *path = env->link_directories.data.ptr + i;
    std::string dir_path((const char *)path->ptr, path->len);

    cmd.append(" -Wl,-L");
    cmd.append(dir_path);
    cmd.append(" -Wl,-rpath,");

    if (dir_path[0] == '.') {
      cmd.append("'$ORIGIN");
      cmd.append(dir_path.substr(1));
      cmd.push_back('\'');
    } else {
      cmd.append(dir_path);
    }
  }

  // Link Libraries
  bool link_dynamic = true;
  for (size_t i = 0; i < env->link_libraries.length; i++) {
    Library *lib = env->link_libraries.data.ptr + i;
    std::string lib_name((const char *)lib->name.ptr, lib->name.len);

    // Enforce Type
    if (!link_dynamic && lib->scope == LibraryScope::Dynamic) {
      link_dynamic = true;
      cmd.append(" -Wl,-Bdynamic");
    } else if (link_dynamic && lib->scope == LibraryScope::Static) {
      link_dynamic = false;
      cmd.append(" -Wl,-Bstatic");
    }

    // Check Path vs Name
    if (lib_name[0] == '.' || lib_name[0] == '/') {
      cmd.push_back(' ');
    } else {
      cmd.append(" -l");
    }

    cmd.append(lib_name);
  }

  if (!link_dynamic) {
    cmd.append(" -Wl,-Bdynamic");
  }

  // Output
  std::string out_path((const char *)output_path.ptr, output_path.len);
  cmd.append(" -o ");
  cmd.append(out_path);

  // Flags
  for (size_t i = 0; i < env->linker_flags.length; i++) {
    String *s = env->linker_flags.data.ptr + i;
    std::string flags((const char *)s->ptr, s->len);

    cmd.append(" -Wl,");
    cmd.append(flags);
  }

  // Execute
  std::system(cmd.data());
}

struct Args {
  EmitMode emit_mode = EmitMode::Executable;
  Linker linker = Linker::Clang;
  Optimization optimize = Optimization::Minimal;
  String target_triple = {.ptr = nullptr, .len = 0};

  bool run = false;
  ArrayList<String> paths;
  String output_path = {.ptr = (uint8_t *)"a.out", .len = 5};
};

struct SourceFile {
  String fullpath;
  uint64_t hashcode;
  String filename;
  String mangling_name;

  Symbol *root;
  ASTParser parser;
  UIRModule *uir;
};
struct SourceFiles {
  ArrayList<SourceFile> list;
  HashMap<uint64_t, size_t> indices;
  Allocator *allocator;

  void init(Allocator *allocator) {
    this->list.init(allocator, 32);
    this->indices.init(allocator, 32);
    this->allocator = allocator;
  }

  Symbol *push(String fullpath) {
    Hasher hasher;
    hasher.hash_raw(fullpath.ptr, fullpath.len);

    this->indices.insert(hasher.state, this->list.length);

    Symbol *symbol = (Symbol *)this->allocator->allocZeroed(sizeof(Symbol));
    symbol->parent = nullptr;
    symbol->children.init(allocator, 8);

    this->list.push(SourceFile{
        .fullpath = fullpath,
        .hashcode = hasher.state,
        .root = symbol,
    });
    return symbol;
  }

  SourceFile *getPtrUnchecked(size_t i) { return this->list.data.ptr + i; }
  size_t *getIndex(uint64_t hashcode) { return this->indices.get(hashcode); }

  size_t len() { return this->list.length; }
};

void log_function(Logger *self, String message, SrcLoc source_location,
                  LogLevel level) {
  std::cout << source_location.file << ":" << source_location.line << ":"
            << source_location.column << ": ";

  std::string color = "";
  switch (level) {
  case LogLevel::Info: {
    std::cout << "\e[0;34mnote: \e[0m";
    color = "\e[0;34m";
    break;
  }
  case LogLevel::Warn: {
    std::cout << "\e[0;33mwarning: \e[0m";
    color = "\e[0;33m";
    break;
  }
  case LogLevel::Error: {
    std::cerr << "\e[0;31merror: \e[0m";
    color = "\e[0;31m";
    break;
  }
  }

  std::cout << message << "\n";

  // Print source line
  SourceFiles *files = (SourceFiles *)self->data;
  SourceFile *file =
      files->getPtrUnchecked(*files->getIndex(source_location.file_hashcode));
  String *source_file = &file->parser.tokenizer.source;

  // Find Line start
  size_t start = source_location.index;
  while (start > 0) {
    if (source_file->ptr[start] == '\n') {
      start++;
      while (source_file->ptr[start] == ' ') {
        start++;
      }
      break;
    }
    start--;
  }

  // Acquire source pointer
  std::string source = "";
  std::string arrow = "";
  arrow.append(color);

  size_t i = start;
  bool is_colored = false;
  while (i < source_file->len - 1) {
    char c = (char)source_file->ptr[i];
    if (c == '\n') {
      i--;
      break;
    }

    i++;
    if (i > source_location.index) {
      if (!is_colored) {
        source.append(color);
      }

      arrow.push_back('^');
      is_colored = true;
    } else {
      if (is_colored) {
        source.append("\e[0m");
      }

      arrow.push_back(' ');
      is_colored = false;
    }

    source.push_back(c);
  }

  std::string line_n = std::to_string(source_location.line);
  std::cout << " " << line_n << " | " << source << "\e[0m\n ";
  std::cout << " " << std::string(line_n.length() - 1, ' ') << " | " << arrow
            << "\e[0m\n";
}

int main(int argc, const char **argv) {
  Allocator global_allocator;
  HashMap<String, String> package_map;
  package_map.init(&global_allocator, 32);

  // Parse Arguments
  Args args;
  args.paths.init(&global_allocator, 4);

  size_t i = 1;
  bool print_help = false;
  while (i < argc) {
    if (strcmp(argv[i], "--help") == 0) {
      print_help = true;
      break;
    } else if (strcmp(argv[i], "--version") == 0) {
      std::cout << NAME << " " << VERSION << "\n";
      return 0;
    } else if (strcmp(argv[i], "--run") == 0 || strcmp(argv[i], "-r") == 0) {
      args.run = true;
    } else if (strcmp(argv[i], "--emit") == 0 || strcmp(argv[i], "-e") == 0) {
      i += 1;
      if (argc <= i) {
        std::cerr << "emit flag missing mode\n";
        return 1;
      }

      if (strcmp(argv[i], "executable") == 0) {
        args.emit_mode = EmitMode::Executable;
      } else if (strcmp(argv[i], "object") == 0) {
        args.emit_mode = EmitMode::Object;
      } else if (strcmp(argv[i], "asm") == 0) {
        args.emit_mode = EmitMode::Assembly;
      } else if (strcmp(argv[i], "llvm") == 0) {
        args.emit_mode = EmitMode::LLVM;
      } else if (strcmp(argv[i], "ast") == 0) {
        args.emit_mode = EmitMode::AST;
      } else if (strcmp(argv[i], "rir") == 0) {
        args.emit_mode = EmitMode::RIR;
      } else if (strcmp(argv[i], "uir") == 0) {
        args.emit_mode = EmitMode::UIR;
      }
    } else if (strcmp(argv[i], "--linker") == 0) {
      i += 1;
      if (argc <= i) {
        std::cerr << "linker flag missing linker\n";
        return 1;
      }

      if (strcmp(argv[i], "clang") == 0) {
        args.linker = Linker::Clang;
      } else if (strcmp(argv[i], "ld") == 0) {
        args.linker = Linker::LD;
      }
    } else if (strcmp(argv[i], "-o") == 0) {
      i += 1;
      if (argc <= i) {
        std::cerr << "`-o` flag missing level\n";
        return 1;
      }

      if (strcmp(argv[i], "none") == 0) {
        args.optimize = Optimization::None;
      } else if (strcmp(argv[i], "minimal") == 0) {
        args.optimize = Optimization::Minimal;
      } else {
        std::cerr << "Unknown optimization level `" << argv[i] << "`\n";
        return 1;
      }
    } else if (strcmp(argv[i], "--output") == 0) {
      i += 1;
      if (argc <= i) {
        std::cerr << "out flag missing path\n";
        return 1;
      }

      args.output_path = {
          .ptr = (uint8_t *)argv[i],
          .len = strlen(argv[i]),
      };
    } else if (strcmp(argv[i], "--target") == 0) {
      i += 1;
      if (argc <= i) {
        std::cerr << "target flag missing target triple\n";
        return 1;
      }

      args.target_triple = {
          .ptr = (uint8_t *)argv[i],
          .len = strlen(argv[i]),
      };
    } else if (strcmp(argv[i], "--package") == 0) {
      i += 1;
      if (argc <= i) {
        std::cerr << "package flag missing name and path\n";
        return 1;
      }

      std::string s = argv[i];
      size_t idx = s.find('=');

      std::string name_cpp = s.substr(0, idx);
      fs::path path_cpp = s.substr(idx + 1);
      std::string path_str =
          fs::canonical(fs::current_path() / path_cpp).string();

      String name = {.len = name_cpp.length()};
      String path = {.len = path_str.length()};
      name.ptr = global_allocator.allocZeroed(name.len);
      path.ptr = global_allocator.allocZeroed(path.len);
      memcpy(name.ptr, name_cpp.data(), name.len);
      memcpy(path.ptr, path_str.data(), path.len);

      package_map.insert(name, path);
    } else {
      args.paths.push({
          .ptr = (uint8_t *)argv[i],
          .len = strlen(argv[i]),
      });
    }

    i += 1;
  }

  if (print_help || args.paths.length == 0) {
    std::cout << "`stra <paths> [options]`\n";
    std::cout << "\nOptions:\n";
    std::cout << "  `--run` build and execute\n";
    std::cout << "  `--emit`\n";
    std::cout << "      `ast`        Prints AST\n";
    std::cout << "      `uir`        Prints Unresolved IR\n";
    std::cout << "      `rir`        Prints Resolved IR\n";
    std::cout << "      `llvm`       Emit LLVM IR files\n";
    std::cout << "      `asm`        Emit assembly files\n";
    std::cout << "      `object`     Emit object files\n";
    std::cout << "      `executable` Emit executable [default]\n";
    std::cout << "  `--linker`\n";
    std::cout << "      `clang` Uses clang for linking [default]\n";
    std::cout << "      `ld` Uses ld for linking\n";
    std::cout << "  `-o`\n";
    std::cout << "      `none` No optimizations\n";
    std::cout << "      `minimal` Minimal optimizations [default]\n";
    std::cout << "  `--output` output path [default: 'a.out']\n";
    std::cout << "  `--target` Sets the target to compile for\n";
    std::cout << "  `--package <name>=<path>` Adds a package\n";
    return 0;
  }

  // Compile
  SourceFiles files;
  HashMap<uint64_t, uint32_t> path_to_file;
  Logger logger = {
      .allocator = &global_allocator, .func = log_function, .data = &files};

  files.init(&global_allocator);
  path_to_file.init(&global_allocator, 64);

  // Add command line supplied files
  fs::path relative_root;
  for (size_t i = 0; i < args.paths.length; i++) {
    String path = args.paths.data.ptr[i];

    std::string cpp_path((const char *)path.ptr, path.len);
    fs::path cpp_fullpath = fs::canonical(cpp_path);
    if (i == 0) {
      relative_root = cpp_fullpath.parent_path();
    }

    std::string cpp_fullpath_str = cpp_fullpath.string();
    String out = {
        global_allocator.allocZeroed(cpp_fullpath_str.length() * sizeof(char)),
        cpp_fullpath_str.length(),
    };
    memcpy(out.ptr, cpp_fullpath_str.data(),
           cpp_fullpath_str.length() * sizeof(char));

    files.push(out);
  }

  size_t total_parse_errors = 0;
  uint32_t file_idx = 0;
  while (file_idx < files.len()) {
    SourceFile *file = files.getPtrUnchecked(file_idx);
    std::string cpp_fullpath_str((const char *)file->fullpath.ptr,
                                 file->fullpath.len);
    fs::path cpp_fullpath = cpp_fullpath_str;

    // Get relative path for mangling
    fs::path cpp_relativepath = makeRelative(
        cpp_fullpath.string(), relative_root.string(), &package_map);
    cpp_relativepath.replace_extension();
    std::string cpp_filename = cpp_relativepath.string();
    cpp_filename = replaceAll(cpp_filename, "/", "_");
    cpp_filename = replaceAll(cpp_filename, "\\", "_");
    cpp_filename = replaceAll(cpp_filename, ".", "_");
    cpp_filename = replaceAll(cpp_filename, ":", "-");

    file->filename = {
        global_allocator.allocZeroed(cpp_filename.length() * sizeof(char)),
        cpp_filename.length()};
    memcpy(file->filename.ptr, cpp_filename.data(),
           cpp_filename.length() * sizeof(char));

    // Tokenize
    Tokenizer tokenizer;
    tokenizer.path = file->fullpath;
    tokenizer.path_hashcode = file->hashcode;
    tokenizer.init();

    // Parse
    file->parser = ASTParser{
        .tokenizer = tokenizer,
        .logger = &logger,
        .allocator = &global_allocator,
    };
    file->parser.parse();

    // Emit AST
    if (args.emit_mode == EmitMode::AST) {
      std::cout << "---- " << file->fullpath << " ----\n";
      std::cout << *file->parser.ast << "\n";
    }

    total_parse_errors += file->parser.error_count;

    // Symbolize
    file->root->location_aware = false;
    file->root->node = file->parser.ast;

    // Setup symbol mangled name
    {
      std::string len_str = std::to_string(file->filename.len);
      file->mangling_name.len = len_str.size() + file->filename.len;
      file->mangling_name.ptr =
          (uint8_t *)global_allocator.allocZeroed(file->mangling_name.len);
      memcpy(file->mangling_name.ptr, len_str.data(), len_str.size());
      memcpy(file->mangling_name.ptr + len_str.size(), file->filename.ptr,
             file->filename.len);
    }

    symbolize(&global_allocator, file->parser.ast, file->root);

    // Handle Imports
    for (size_t i = 0; i < file->parser.imports.length; i++) {
      Node *import = file->parser.imports.data.ptr[i];
      String import_path = import->import.path;
      uint64_t import_path_hashcode = 0;

      {
        Hasher hasher;
        hasher.hash_raw(import_path.ptr, import_path.len);
        hasher.hash(&file_idx);
        import_path_hashcode = hasher.state;
      }

      std::string cpp_path((const char *)import_path.ptr, import_path.len);
      std::string fullpath_str = makeAbsolute(
          cpp_path, cpp_fullpath.parent_path().string(), &package_map);

      Hasher hasher;
      hasher.hash_raw((uint8_t *)fullpath_str.data(), fullpath_str.length());

      // Check existing
      size_t *import_idx = files.getIndex(hasher.state);
      if (import_idx != nullptr) {
        SourceFile *import_file = files.getPtrUnchecked(*import_idx);
        import->import.scope = import_file->root;
        path_to_file.insert(import_path_hashcode, *import_idx);
        continue;
      }

      // Add new file
      String out = {
          global_allocator.allocZeroed(fullpath_str.length() * sizeof(char)),
          fullpath_str.length(),
      };
      memcpy(out.ptr, fullpath_str.data(),
             fullpath_str.length() * sizeof(char));
      path_to_file.insert(import_path_hashcode, files.len());
      import->import.scope = files.push(out);
    }

    file_idx += 1;
  }

  if (total_parse_errors > 0) {
    std::cerr << total_parse_errors << " errors, exiting.";
    return 1;
  }

  if (args.emit_mode == EmitMode::AST) {
    return 0;
  }

  // Setup CodeGen Context, and Environment
  Environment environment;
  environment.link_libraries.init(&global_allocator, 32);
  environment.link_directories.init(&global_allocator, 8);
  environment.linker_scripts.init(&global_allocator, 4);
  environment.linker_flags.init(&global_allocator, 16);

  CodeGenContext codegen_ctx;
  codegen_ctx.init(&environment, args.target_triple);
  defer(codegen_ctx.deinit());

  // Setup Type Context
  RIRTypeContext type_ctx;
  type_ctx.init(&global_allocator, &global_allocator);
  defer(type_ctx.deinit());

  // Prepare UIR Context
  UIRContext ctx;
  ctx.init(&global_allocator, &global_allocator);
  defer(ctx.deinit());
  ctx.types = &type_ctx;

  // Generate UIR
  size_t uirgen_error_count = 0;
  size_t uirgen_warning_count = 0;
  for (size_t i = 0; i < files.len(); i++) {
    SourceFile *file = files.getPtrUnchecked(i);
    file->uir = ctx.newModule(file->mangling_name);
    UIRGen gen = {
        .ast = file->parser.ast,
        .symbol = file->root,
        .allocator = &global_allocator,
        .import_path_to_module = &path_to_file,
        .ctx = &ctx,
        .logger = &logger,
    };
    gen.generate(file->uir);
    gen.deinit();

    uirgen_error_count += gen.error_count;
    uirgen_warning_count += gen.warning_count;
  }

  if (uirgen_warning_count > 0) {
    std::cout << "\e[0;33m" << uirgen_warning_count << "warnings.\e[0m\n";
  }

  if (uirgen_error_count > 0) {
    std::cerr << "\e[0;31m" << uirgen_error_count << " errors, exiting.\e[0m\n";
    return 1;
  }

  // Emit UIR
  if (args.emit_mode == EmitMode::UIR) {
    std::cout << "---- Types ----\n";
    printTypes(std::cout, &type_ctx);

    for (size_t i = 0; i < files.len(); i++) {
      SourceFile *file = files.getPtrUnchecked(i);
      std::cout << "---- " << file->fullpath << " ----\n";
      printModule(std::cout, &ctx, file->uir);
    }
    return 0;
  }

  // Analysis
  UIRAnalyser analyser = {
      .ctx = &ctx,
      .environment = &environment,
      .logger = &logger,
  };
  analyser.init(&global_allocator);
  defer(analyser.deinit());

  RIRContext *rir = analyser.analyse();
  defer(rir->deinit());

  if (analyser.warning_count > 0) {
    std::cout << "\e[0;33m" << analyser.warning_count << "warnings.\e[0m\n";
  }

  if (analyser.error_count > 0) {
    std::cerr << "\e[0;31m" << analyser.error_count
              << " errors, exiting.\e[0m\n";
    return 1;
  }

  // Emit Analysed UIR
  if (args.emit_mode == EmitMode::RIR) {
    std::cout << "---- Types ----\n";
    printTypes(std::cout, &type_ctx);

    for (size_t i = 0; i < files.len(); i++) {
      SourceFile *file = files.getPtrUnchecked(i);
      std::cout << "---- " << file->fullpath << " ----\n";
      printModule(std::cout, rir, rir->modules.getPtr(i));
    }
    return 0;
  }

  // Code Gen
  ArrayList<String> outputs;
  outputs.init(&global_allocator, 8);

  bool emit_ir = args.emit_mode == EmitMode::LLVM;
  bool emit_asm = args.emit_mode == EmitMode::Assembly;

  for (size_t i = 0; i < files.len(); i++) {
    SourceFile *file = files.getPtrUnchecked(i);

    // Get File name
    std::string cpp_filename_str((const char *)file->filename.ptr,
                                 file->filename.len);
    fs::path name_path = cpp_filename_str;
    name_path = name_path.filename();
    if (emit_ir) {
      name_path.replace_extension("ll");
    } else if (emit_asm) {
      name_path.replace_extension("S");
    } else {
      name_path.replace_extension("o");
    }

    std::string cpp_name = name_path.string();

    String out_name = {
        .ptr = (uint8_t *)global_allocator.allocZeroed(cpp_name.size()),
        .len = cpp_name.size(),
    };
    memcpy(out_name.ptr, cpp_name.data(), cpp_name.size());
    outputs.push(out_name);

    // Get module name
    String module_name = {(uint8_t *)cpp_filename_str.data(),
                          cpp_filename_str.length()};

    // Generate
    CodeGenModule codegen = {
        .module_name = module_name,
        .source_path_hashcode = file->hashcode,
        .rir_module = rir->modules.getPtr(i),
        .rir_context = rir,
        .allocator = &global_allocator,
    };
    codegen.output_path = out_name;
    codegen.generate(&codegen_ctx, emit_ir, emit_asm, args.optimize);
  }

  // Skip linking
  if (args.emit_mode != EmitMode::Executable) {
    return 0;
  }

  // Link
  link(args.linker, outputs.slice(), args.emit_mode, args.output_path,
       &environment);

  // Cleanup
  for (size_t i = 0; i < outputs.length; i++) {
    String output = outputs.data.ptr[i];
    std::string cpp_output((const char *)output.ptr, output.len);
    std::filesystem::remove(cpp_output);
  }

  std::cout << "Compilation Success\n";

  // Execute
  if (args.run) {
    std::filesystem::path exe_path = "./";
    std::string s((const char *)args.output_path.ptr, args.output_path.len);
    exe_path.append(s);
    int status = std::system(exe_path.string().c_str());

#ifdef _WIN32
    return status;
#else
    if (status == -1) {
      return status;
    } else {
      return WEXITSTATUS(status);
    }
#endif
  }
}
