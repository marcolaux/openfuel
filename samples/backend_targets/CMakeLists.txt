add_executable(backend_targets main.cpp)
target_compile_options(backend_targets PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_targets PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_targets.self backend_targets UNSAFE)
vita_create_vpk(backend_targets.vpk FBTG00001 backend_targets.self
  VERSION 01.00
  NAME "Back end targets"
)
