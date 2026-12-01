libmado_inc = include_directories('include')
libmado_private_inc = include_directories('3rdparty')

libmado_src = [
  # 3rdparty
  '3rdparty/utf8proc/utf8proc.c',

  # utils
  'src/common/fuzzy_match.cpp',
  'src/common/glob_pattern.cpp',
  'src/common/text_utils.cpp',
  'src/common/time_utils.cpp',

  # query
  'src/query/token.cpp',
  'src/query/lexer.cpp',
  'src/query/time_macro.cpp',
  'src/query/ast.cpp',
  'src/query/ast_optimizer.cpp',
  'src/query/parser.cpp',

  # interpreter
  'src/interpreter/interpreter.cpp',

  # entry
  'src/entry/entry.cpp',

  # repository
  'src/repository/repository.cpp',
]

threads_dep = dependency('threads')

libmado = static_library('mado',
                         libmado_src,
                         c_args: ['-DUTF8PROC_STATIC'],
                         cpp_args: ['-DUTF8PROC_STATIC'],
                         dependencies: threads_dep,
                         include_directories: [libmado_inc, libmado_private_inc])

libmado_dep = declare_dependency(
  dependencies: threads_dep,
  link_with: libmado,
  include_directories: libmado_inc)

if get_option('fuzzing')
  if meson.get_compiler('cpp').get_id() not in ['clang', 'clang-cl']
    error('Query fuzzing requires Clang with libFuzzer')
  endif
  fuzz_args = ['-fsanitize=fuzzer-no-link']
  if host_machine.system() == 'darwin'
    # Apple's linker rejects PC-table relocations from upstream LLVM.
    # Inline counters still guide fuzzing; sanitizer checks remain enabled.
    fuzz_args += ['-fno-sanitize-coverage=pc-table']
  endif

  libmado_fuzz = static_library('mado_fuzz',
                                libmado_src,
                                dependencies: threads_dep,
                                include_directories: [libmado_inc, libmado_private_inc],
                                c_args: fuzz_args + ['-DUTF8PROC_STATIC'],
                                cpp_args: fuzz_args + ['-DUTF8PROC_STATIC'])

  libmado_fuzz_dep = declare_dependency(
    dependencies: threads_dep,
    link_with: libmado_fuzz,
    include_directories: libmado_inc)
endif
