project('mado',
        ['cpp', 'c'],
        default_options: [
          'cpp_std=c++20',
          'optimization=2',
          'warning_level=2',
        ]
       )

windows_resources = []
if host_machine.system() == 'windows'
  windows_resources = import('windows').compile_resources('code/windows/utf8.rc',
    include_directories: include_directories('code/windows'))
  if meson.get_compiler('cpp').get_argument_syntax() == 'msvc'
    # The resource already contains the complete application manifest.
    add_project_link_arguments('/MANIFEST:NO', language: ['c', 'cpp'])
  endif
endif

subdir('code/libmado')
subdir('code/cli')
subdir('code/test')

if get_option('fuzzing')
  executable('fuzz_query', 'scripts/fuzz/query.cpp', windows_resources,
             dependencies: libmado_fuzz_dep,
             cpp_args: fuzz_args,
             link_args: ['-fsanitize=fuzzer'])
endif

run_target('check-coverage',
           command: [import('python').find_installation(),
                     files('scripts/check-coverage.py')])

run_target('check-safety',
           command: [import('python').find_installation(),
                     files('scripts/check-safety.py')])
