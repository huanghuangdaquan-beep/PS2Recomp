### Optional FFmpeg Acceleration (LGPL v2.1+)

FFmpeg support is **disabled by default** (`-DPS2X_ENABLE_FFMPEG=OFF`). When enabled with `-DPS2X_ENABLE_FFMPEG=ON`, `ps2xRuntime` dynamically links (and delay-loads on Windows) unmodified LGPL v2.1+ shared libraries (`avcodec`, `avformat`, `avutil`, `swscale`, `swresample`) with no GPL-only or non-free components (`libx264`, `libx265`, `libfdk-aac`, `libpostproc` are excluded).

- All FFmpeg runtime feature flags default to `0` (off). If FFmpeg is not compiled in or any runtime DLL is missing, the runtime automatically falls back to built-in handwritten / CPU paths without crashing.
- When redistributing binaries built with `-DPS2X_ENABLE_FFMPEG=ON`, keep `THIRD_PARTY_NOTICES_FFMPEG.txt` and `ffmpeg_dll_manifest.txt` alongside the executable and FFmpeg DLLs. Users may replace the FFmpeg DLLs with any ABI-compatible LGPL build of FFmpeg 7.x.