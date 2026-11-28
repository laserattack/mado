test_common_exe = executable('test_common',
                             windows_resources,
                             [
                               'test_utils.cpp',
                               'test_common.cpp',
                             ],
                             dependencies: libmado_dep)

test_entry_exe = executable('test_entry',
                            windows_resources,
                            [
                              'test_utils.cpp',
                              'test_entry.cpp',
                            ],
                            dependencies: libmado_dep)

test_query_exe = executable('test_query',
                            windows_resources,
                            [
                              'test_utils.cpp',
                              'test_query.cpp',
                            ],
                            dependencies: libmado_dep)

test_interpreter_exe = executable('test_interpreter',
                                  windows_resources,
                                  [
                                    'test_utils.cpp',
                                    'test_interpreter.cpp',
                                  ],
                                  dependencies: libmado_dep)

test_repository_exe = executable('test_repository',
                                 windows_resources,
                                 [
                                   'test_utils.cpp',
                                   'test_repository.cpp',
                                 ],
                                 cpp_args: ['-DMADO_TEST_ROOT="@0@"'.format(meson.project_source_root())],
                                 dependencies: libmado_dep)

test_cli_sort_exe = executable('test_cli_sort',
                               windows_resources,
                               [
                                 'test_utils.cpp',
                                 'test_cli_sort.cpp',
                                 '../cli/entry_sort.cpp',
                               ],
                               cpp_args: ['-DMADO_TEST_ROOT="@0@"'.format(meson.project_source_root())],
                               dependencies: libmado_dep)

test_cli_format_exe = executable('test_cli_format',
                                 windows_resources,
                                 [
                                   'test_utils.cpp',
                                   'test_cli_format.cpp',
                                   '../cli/entry_info_format.cpp',
                                 ],
                                 dependencies: libmado_dep)

# Concurrent console-process launches can block each other under Windows
# OpenSSH. Keep suites sequential there; worker-count tests still use threads.
parallel_suites = host_machine.system() != 'windows'

test('common', test_common_exe, is_parallel: parallel_suites)
test('entry', test_entry_exe, is_parallel: parallel_suites)
test('query', test_query_exe, is_parallel: parallel_suites)
test('query_print', import('python').find_installation(),
     args: [files('test_query_print.py'), test_query_exe],
     is_parallel: parallel_suites)
test('interpreter', test_interpreter_exe, is_parallel: parallel_suites)
test('repository', test_repository_exe, is_parallel: parallel_suites)
test('cli_sort', test_cli_sort_exe, is_parallel: parallel_suites)
test('cli_format', test_cli_format_exe, is_parallel: parallel_suites)
cli_test_args = [files('test_cli.py'), cli_exe, meson.project_source_root()]
if host_machine.system() != 'windows'
  entry_file_interpose = shared_library('entry_file_interpose', 'entry_file_interpose.c',
                                      dependencies: meson.get_compiler('c').find_library('dl', required: false))
  cli_test_args += [entry_file_interpose]
endif

test('cli', import('python').find_installation(),
     args: cli_test_args,
     is_parallel: parallel_suites,
     timeout: 120)
