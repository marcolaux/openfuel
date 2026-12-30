add_executable(cg_batch main.c)
target_compile_options(cg_batch PRIVATE -Wall -Wextra -O2 -g)
target_link_libraries(cg_batch PRIVATE
  SceShaccCg_stub
  SceIofilemgr_stub
  SceSysmodule_stub
  SceLibKernel_stub
  SceKernelModulemgr_stub
  SceProcessmgr_stub
  m
)

# UNSAFE: loads libshacccg.suprx with sceKernelLoadStartModule.
vita_create_self(cg_batch.self cg_batch UNSAFE)
vita_create_vpk(cg_batch.vpk FCGB00001 cg_batch.self
  VERSION 01.00
  NAME "Cg batch compile"
)
