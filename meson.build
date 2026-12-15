project(
  'libpdkhook',
  'cpp',
  default_options: [
    'warning_level=3',
    'werror=true',
    'cpp_std=c++23'
  ],
  version: '1.0',
  meson_version: '>=1.1.1',
)

sdbusplus = dependency('sdbusplus')
phosphor_logging_dep = dependency('phosphor-logging')
libhelper_dep = dependency('libhelper')

default_deps = [
    phosphor_logging_dep,
    sdbusplus,
    libhelper_dep,
]

subdir('libpdkhooks')
subdir('libapisensor')
