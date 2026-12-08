@echo off
set "ZIG_GLOBAL_CACHE_DIR=%~dp0zig-global"
set "ZIG_LOCAL_CACHE_DIR=%~dp0zig-local"
"D:\ai_pro\buildroot_opt\dual-display-fix\validation\compiler\ziglang\zig.exe" c++ %*
