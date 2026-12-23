     sccache --stop-server
     $env:SCCACHE_LOG = "debug"
     $env:SCCACHE_ERROR_LOG = "C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\sccache_debug.log"
     sccache --start-server
     # 运行一次构建后检索：
     Select-String -Path $env:SCCACHE_ERROR_LOG -Pattern "CannotCache|non-cacheable"