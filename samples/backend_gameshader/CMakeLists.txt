add_executable(backend_gameshader main.cpp)
target_compile_options(backend_gameshader PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(backend_gameshader PRIVATE fuelgx_gxm)

# UNSAFE: the library loads libshacccg.suprx with sceKernelLoadStartModule, which needs the unsafe-homebrew
# permission bit.
vita_create_self(backend_gameshader.self backend_gameshader UNSAFE)
vita_create_vpk(backend_gameshader.vpk FBGS00001 backend_gameshader.self
  VERSION 01.00
  NAME "Back end gameshader test"
)
