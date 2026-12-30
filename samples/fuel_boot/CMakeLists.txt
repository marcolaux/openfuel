add_executable(fuel_boot main.cpp)
target_compile_options(fuel_boot PRIVATE -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti)
target_link_libraries(fuel_boot PRIVATE fuelgx_gxm)

# UNSAFE: fuelgx_gxm loads libshacccg.suprx with sceKernelLoadStartModule.
vita_create_self(fuel_boot.self fuel_boot UNSAFE)
vita_create_vpk(fuel_boot.vpk FUEL00001 fuel_boot.self
  VERSION 01.00
  NAME "FUEL Vita Boot Spine"
)
