add_executable(gxm_smoke main.c)
target_compile_options(gxm_smoke PRIVATE -Wall -Wextra -O2 -g)
target_link_libraries(gxm_smoke PRIVATE
  fuelgx_gxm
  SceGxm_stub
  SceShaccCg_stub
  SceDisplay_stub
  SceCtrl_stub
  SceSysmodule_stub
  SceLibKernel_stub
  SceKernelModulemgr_stub
  SceProcessmgr_stub
  m
)

# UNSAFE: the app loads libshacccg.suprx with sceKernelLoadStartModule, which
# needs the unsafe-homebrew permission bit.
vita_create_self(gxm_smoke.self gxm_smoke UNSAFE)
vita_create_vpk(gxm_smoke.vpk FSMK00001 gxm_smoke.self
  VERSION 01.00
  NAME "GXM smoke test"
)
