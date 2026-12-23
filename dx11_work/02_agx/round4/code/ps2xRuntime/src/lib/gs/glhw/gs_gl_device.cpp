// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp 替换 ProbeCapabilities()
namespace
{
constexpr GSGlEnum kGlMaxTextureImageUnits = 0x8872u;
constexpr GSGlEnum kGlMaxImageUnits = 0x8F38u;
constexpr GSGlEnum kGlMaxFragmentImageUniforms = 0x90CEu;
constexpr uint32_t kMinVramTboTexels = 1048576u; // 4 MiB / 4 B (R32UI)

bool ContainsCaseInsensitive(const std::string &haystack, const char *needle) noexcept
{
    if (needle == nullptr || *needle == '\0')
    {
        return false;
    }
    const size_t nLen = std::strlen(needle);
    if (haystack.size() < nLen)
    {
        return false;
    }
    for (size_t i = 0u; i + nLen <= haystack.size(); ++i)
    {
        bool match = true;
        for (size_t j = 0u; j < nLen; ++j)
        {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j])))
            {
                match = false;
                break;
            }
        }
        if (match)
        {
            return true;
        }
    }
    return false;
}

bool HasExtension(const GSGlProcs &gl, uint32_t majorVer, const char *extName) noexcept
{
    if (extName == nullptr || *extName == '\0')
    {
        return false;
    }
    // GL 3.0+ Core Profile 下 glGetString(GL_EXTENSIONS) 返回 NULL 并报 GL_INVALID_ENUM，必须走 glGetStringi
    if (majorVer >= 3u && gl.GetStringi != nullptr)
    {
        GSGlInt numExt = 0;
        gl.GetIntegerv(gs_gl_const::kNumExtensions, &numExt);
        for (GSGlInt i = 0; i < numExt; ++i)
        {
            const char *e = reinterpret_cast<const char *>(
                gl.GetStringi(gs_gl_const::kExtensions, static_cast<GSGlUint>(i)));
            if (e != nullptr && std::strcmp(e, extName) == 0)
            {
                return true;
            }
        }
        return false;
    }
    // 兼容 Profile 回退：空格分隔精确 token 匹配
    const char *allExt = reinterpret_cast<const char *>(gl.GetString(gs_gl_const::kExtensions));
    if (allExt == nullptr)
    {
        return false;
    }
    const size_t targetLen = std::strlen(extName);
    const char *p = allExt;
    while (*p != '\0')
    {
        while (*p == ' ') ++p;
        const char *start = p;
        while (*p != '\0' && *p != ' ') ++p;
        if (static_cast<size_t>(p - start) == targetLen && std::memcmp(start, extName, targetLen) == 0)
        {
            return true;
        }
    }
    return false;
}
} // namespace

bool GSGlDevice::ProbeCapabilities() noexcept
{
    caps_ = GSGlCaps{};
    if (procs_.GetString == nullptr || procs_.GetIntegerv == nullptr || procs_.GetError == nullptr)
    {
        return false;
    }

    auto readStr = [&](GSGlEnum e) -> std::string {
        const char *s = reinterpret_cast<const char *>(procs_.GetString(e));
        return (s != nullptr) ? std::string(s) : std::string();
    };

    caps_.vendor = readStr(gs_gl_const::kVendor);
    caps_.renderer = readStr(gs_gl_const::kRenderer);
    caps_.versionString = readStr(gs_gl_const::kVersion);
    caps_.glslVersionString = readStr(gs_gl_const::kShadingLanguageVersion);

    // 1) 过滤软件光栅器（命中即判不可用，回退 CPU）
    const bool isSoftware =
        caps_.renderer.empty() ||
        ContainsCaseInsensitive(caps_.renderer, "GDI Generic") ||
        ContainsCaseInsensitive(caps_.renderer, "Microsoft Basic") ||
        ContainsCaseInsensitive(caps_.renderer, "llvmpipe") ||
        ContainsCaseInsensitive(caps_.renderer, "softpipe") ||
        ContainsCaseInsensitive(caps_.renderer, "SwiftShader");
    caps_.isHardwareRenderer = !isSoftware;

    // 2) 解析主/次版本号（glGetIntegerv 优先，失败回退 GL_VERSION 字符串）
    GSGlInt maj = 0;
    GSGlInt min = 0;
    procs_.GetIntegerv(gs_gl_const::kMajorVersion, &maj);
    procs_.GetIntegerv(gs_gl_const::kMinorVersion, &min);
    while (procs_.GetError() != gs_gl_const::kNoError) {}
    if (maj <= 0 && !caps_.versionString.empty())
    {
        std::sscanf(caps_.versionString.c_str(), "%d.%d", &maj, &min);
    }
    caps_.majorVersion = (maj > 0) ? static_cast<uint32_t>(maj) : 0u;
    caps_.minorVersion = (min >= 0) ? static_cast<uint32_t>(min) : 0u;

    // 3) 必需限额探测（至少 2 个片元采样器用于 t0+CLUT，纹理尺寸 >= 1024）
    GSGlInt maxTex = 0;
    GSGlInt maxTbo = 0;
    GSGlInt maxTexUnits = 0;
    procs_.GetIntegerv(gs_gl_const::kMaxTextureSize, &maxTex);
    procs_.GetIntegerv(gs_gl_const::kMaxTextureBufferSize, &maxTbo);
    procs_.GetIntegerv(kGlMaxTextureImageUnits, &maxTexUnits);
    caps_.maxTextureSize = (maxTex > 0) ? static_cast<uint32_t>(maxTex) : 0u;
    caps_.maxTextureBufferSize = (maxTbo > 0) ? static_cast<uint32_t>(maxTbo) : 0u;
    caps_.maxTextureImageUnits = (maxTexUnits > 0) ? static_cast<uint32_t>(maxTexUnits) : 0u;

    caps_.hasSync = (procs_.FenceSync != nullptr &&
                     procs_.ClientWaitSync != nullptr &&
                     procs_.DeleteSync != nullptr);

    if (!caps_.SupportsGl33Baseline() || caps_.maxTextureImageUnits < 2u || caps_.maxTextureSize < 1024u)
    {
        return false;
    }

    // 4) 可选高版本能力（严禁假设 HD4400 具备 430 扩展，必须扩展+指针+限额三者同时满足）
    const uint32_t ver = caps_.PackedVersion();
    const bool imgExt = (ver >= 420u) || HasExtension(procs_, caps_.majorVersion, "GL_ARB_shader_image_load_store");
    if (imgExt && procs_.BindImageTexture != nullptr && procs_.MemoryBarrier != nullptr)
    {
        GSGlInt maxImg = 0;
        GSGlInt maxFragImg = 0;
        procs_.GetIntegerv(kGlMaxImageUnits, &maxImg);
        procs_.GetIntegerv(kGlMaxFragmentImageUniforms, &maxFragImg);
        while (procs_.GetError() != gs_gl_const::kNoError) {}
        caps_.maxImageUnits = (maxImg > 0) ? static_cast<uint32_t>(maxImg) : 0u;
        caps_.maxFragmentImageUnits = (maxFragImg > 0) ? static_cast<uint32_t>(maxFragImg) : 0u;
        caps_.hasImageLoadStore = (caps_.maxImageUnits >= 1u &&
                                   caps_.maxFragmentImageUnits >= 1u &&
                                   caps_.maxTextureBufferSize >= kMinVramTboTexels);
    }

    const bool bufStorageExt = (ver >= 440u) || HasExtension(procs_, caps_.majorVersion, "GL_ARB_buffer_storage");
    caps_.hasPersistentCoherentMap = bufStorageExt && (procs_.BufferStorage != nullptr);

    const bool texBarrierExt = (ver >= 450u) ||
                               HasExtension(procs_, caps_.majorVersion, "GL_ARB_texture_barrier") ||
                               HasExtension(procs_, caps_.majorVersion, "GL_NV_texture_barrier");
    caps_.hasTextureBarrier = texBarrierExt && (procs_.TextureBarrier != nullptr);

    const bool robustExt = (ver >= 450u) ||
                           HasExtension(procs_, caps_.majorVersion, "GL_ARB_robustness") ||
                           HasExtension(procs_, caps_.majorVersion, "GL_KHR_robustness");
    caps_.hasGraphicsResetStatus = robustExt && (procs_.GetGraphicsResetStatus != nullptr);
    return true;
}