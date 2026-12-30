add_executable(backend_engine main.cpp)
target_compile_options(backend_engine PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_engine PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_engine.self backend_engine UNSAFE)
vita_create_vpk(backend_engine.vpk FBEN00001 backend_engine.self
  VERSION 01.00
  NAME "Back end engine data"
)
