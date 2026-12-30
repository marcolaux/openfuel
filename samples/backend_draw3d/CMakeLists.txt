add_executable(backend_draw3d main.cpp)
target_compile_options(backend_draw3d PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_draw3d PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_draw3d.self backend_draw3d UNSAFE)
vita_create_vpk(backend_draw3d.vpk FBD300001 backend_draw3d.self
  VERSION 01.00
  NAME "Back end draw3d test"
)
