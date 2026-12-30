add_executable(backend_texture main.cpp)
target_compile_options(backend_texture PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_texture PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_texture.self backend_texture UNSAFE)
vita_create_vpk(backend_texture.vpk FBTX00001 backend_texture.self
  VERSION 01.00
  NAME "Back end texture test"
)
