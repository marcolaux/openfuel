add_executable(backend_boot main.cpp)
target_compile_options(backend_boot PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_boot PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_boot.self backend_boot UNSAFE)
vita_create_vpk(backend_boot.vpk FBBT00001 backend_boot.self
  VERSION 01.00
  NAME "Back end boot"
)
