test_common_exe = executable('test_common',
                             [
                               'test_utils.cpp',
                               'test_common.cpp',
                             ],
                             dependencies: libmado_dep)

test_entry_exe = executable('test_entry',
                            [
                              'test_utils.cpp',
                              'test_entry.cpp',
                            ],
                            dependencies: libmado_dep)

test_query_exe = executable('test_query',
                            [
                              'test_utils.cpp',
                              'test_query.cpp',
                            ],
                            dependencies: libmado_dep)

test_interpreter_exe = executable('test_interpreter',
                                  [
                                    'test_utils.cpp',
                                    'test_interpreter.cpp',
                                  ],
                                  dependencies: libmado_dep)

test_repository_exe = executable('test_repository',
                                 [
                                   'test_utils.cpp',
                                   'test_repository.cpp',
                                 ],
                                 cpp_args: ['-DMADO_TEST_ROOT="@0@"'.format(meson.project_source_root())],
                                 dependencies: libmado_dep)

test_cli_sort_exe = executable('test_cli_sort',
                               [
                                 'test_utils.cpp',
                                 'test_cli_sort.cpp',
                                 '../cli/entry_sort.cpp',
                               ],
                               cpp_args: ['-DMADO_TEST_ROOT="@0@"'.format(meson.project_source_root())],
                               dependencies: libmado_dep)

test_cli_format_exe = executable('test_cli_format',
                                 [
                                   'test_utils.cpp',
                                   'test_cli_format.cpp',
                                   '../cli/entry_info_format.cpp',
                                 ],
                                 dependencies: libmado_dep)

test('common', test_common_exe)
test('entry', test_entry_exe)
test('query', test_query_exe)
test('query_print', import('python').find_installation(),
     args: [files('test_query_print.py'), test_query_exe])
test('interpreter', test_interpreter_exe)
test('repository', test_repository_exe)
test('cli_sort', test_cli_sort_exe)
test('cli_format', test_cli_format_exe)
cli_test_args = [files('test_cli.py'), cli_exe, meson.project_source_root()]
if host_machine.system() != 'windows'
  entry_file_interpose = shared_library('entry_file_interpose', 'entry_file_interpose.c',
                                      dependencies: meson.get_compiler('c').find_library('dl', required: false))
  cli_test_args += [entry_file_interpose]
endif

test('cli', import('python').find_installation(),
     args: cli_test_args,
     timeout: 120)
