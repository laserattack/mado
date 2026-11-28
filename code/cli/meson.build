thirdparty_inc = include_directories('3rdparty')

cli_exe = executable('mado',
                     windows_resources,
                     [
                       # cli
                       'main.cpp',
                       'command.cpp',
                       'entry_info_format.cpp',
                       'entry_sort.cpp',
                     ],
                     include_directories: thirdparty_inc,
                     dependencies: libmado_dep)
