add_executable(backend_dpc3d main.cpp)
target_compile_options(backend_dpc3d PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_dpc3d PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_dpc3d.self backend_dpc3d UNSAFE)
vita_create_vpk(backend_dpc3d.vpk FBDM00001 backend_dpc3d.self
  VERSION 01.00
  NAME "Back end retail DPC 3D test"
)
