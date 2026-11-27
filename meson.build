project('mado',
        ['cpp', 'c'],
        default_options: [
          'cpp_std=c++20',
          'optimization=2',
          'warning_level=2',
        ]
       )

subdir('code/libmado')
subdir('code/cli')
subdir('code/test')

run_target('check-coverage',
           command: [import('python').find_installation(),
                     files('scripts/check-coverage.py')])
