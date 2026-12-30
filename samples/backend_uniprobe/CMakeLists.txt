add_executable(backend_uniprobe main.cpp)
target_compile_options(backend_uniprobe PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_uniprobe PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_uniprobe.self backend_uniprobe UNSAFE)
vita_create_vpk(backend_uniprobe.vpk FBD300008 backend_uniprobe.self
  VERSION 01.00
  NAME "Back end uniform probe"
)
