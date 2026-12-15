libpdkhook_src = [
    'PDKHooks.cpp',
    'PDKHW.cpp',
    'PDKThermal.cpp',
]

# Shared library target
pdkhook_lib = shared_library(
  'pdkhook',
  libpdkhook_src,
  dependencies: [default_deps],
  install: true,
  version: '1.0.0',
  soversion: '1'
)
