add_executable(backend_shaders main.cpp)
target_compile_options(backend_shaders PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_shaders PRIVATE fuelgx_gxm SceIofilemgr_stub)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_shaders.self backend_shaders UNSAFE)
vita_create_vpk(backend_shaders.vpk FBSH00001 backend_shaders.self
  VERSION 01.00
  NAME "Back end shaders"
)
