add_executable(backend_quadpool main.cpp)
target_compile_options(backend_quadpool PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_quadpool PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_quadpool.self backend_quadpool UNSAFE)
vita_create_vpk(backend_quadpool.vpk FBQP00001 backend_quadpool.self
  VERSION 01.00
  NAME "Back end quad pool"
)
