// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp (能力探测区插入完整函数) ===
namespace
{
constexpr GSGlEnum kGlExtensions = 0x1F03u;
constexpr GSGlEnum kGlNumExtensions = 0x821Du;
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

bool HasGlExtension(const GSGlProcs &gl, const char *targetExt) noexcept
{
    if (targetExt == nullptr)
    {
        return false;
    }
    if (gl.GetIntegerv != nullptr && gl.GetStringi != nullptr)
    {
        GSGlInt numExts = 0;
        gl.GetIntegerv(kGlNumExtensions, &numExts);
        for (GSGlInt i = 0; i < numExts; ++i)
        {
            const char *ext = reinterpret_cast<const char *>(gl.GetStringi(kGlExtensions, static_cast<GSGlUint>(i)));
            if (ext != nullptr && std::strcmp(ext, targetExt) == 0)
            {
                return true;
            }
        }
        return false;
    }
    if (gl.GetString != nullptr)
    {
        const char *exts = reinterpret_cast<const char *>(gl.GetString(kGlExtensions));
        return (exts != nullptr) && (std::strstr(exts, targetExt) != nullptr);
    }
    return false;
}
} // namespace

bool ProbeDualSourceBlendSupport(const GSGlProcs &gl, uint32_t majorVer, uint32_t minorVer) noexcept
{
    const bool hasCoreOrExt =
        (majorVer > 3u || (majorVer == 3u && minorVer >= 3u)) ||
        HasGlExtension(gl, "GL_ARB_blend_func_extended");
    if (!hasCoreOrExt || gl.GetIntegerv == nullptr)
    {
        return false;
    }
    GSGlInt maxDual = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDual);
    return maxDual >= 1;
}