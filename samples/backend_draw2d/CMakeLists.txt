add_executable(backend_draw2d main.cpp)
target_compile_options(backend_draw2d PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_draw2d PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_draw2d.self backend_draw2d UNSAFE)
vita_create_vpk(backend_draw2d.vpk FBD200001 backend_draw2d.self
  VERSION 01.00
  NAME "Back end draw2d"
)
