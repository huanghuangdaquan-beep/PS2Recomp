// Standalone OpenGL environment self-check (not part of the runtime build).
// 1) WGL hidden window + own HGLRC (4.6 -> 4.3 -> 3.3 core, legacy fallback)
// 2) Compile/link a trivial GLSL 330 VS/FS
// 3) Offscreen FBO clear + readback one pixel
// Prints one STATUS line per step. Exit code 0 even on the GDI Generic /
// <3.3 fallback path (that path must not crash; it is reported as FALLBACK).
#include <windows.h>
#include <GL/gl.h>

#include <cstdio>
#include <cstring>
#include <string>

typedef void *GlProc;

// Windows SDK <GL/gl.h> only ships GL 1.1 constants; define the GL 2.0/3.3
// ones we need (guarded so a newer SDK header wins).
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_RGBA
#define GL_RGBA 0x1908
#endif
#ifndef GL_UNSIGNED_BYTE
#define GL_UNSIGNED_BYTE 0x1401
#endif
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x4000
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif

static GlProc LoadProc(const char *name)
{
    GlProc p = reinterpret_cast<GlProc>(wglGetProcAddress(name));
    if (p != nullptr) return p;
    static HMODULE opengl32 = nullptr;
    if (opengl32 == nullptr) opengl32 = GetModuleHandleA("opengl32.dll");
    if (opengl32 == nullptr) opengl32 = LoadLibraryA("opengl32.dll");
    if (opengl32 != nullptr) p = reinterpret_cast<GlProc>(GetProcAddress(opengl32, name));
    return p;
}

// Minimal function pointer table (GL 3.3 core entries not exported by opengl32.dll).
typedef GLuint (*PFN_glCreateShader)(GLenum);
typedef void (*PFN_glShaderSource)(GLuint, GLsizei, const char *const *, const GLint *);
typedef void (*PFN_glCompileShader)(GLuint);
typedef void (*PFN_glGetShaderiv)(GLuint, GLenum, GLint *);
typedef GLuint (*PFN_glCreateProgram)(void);
typedef void (*PFN_glAttachShader)(GLuint, GLuint);
typedef void (*PFN_glLinkProgram)(GLuint);
typedef void (*PFN_glGetProgramiv)(GLuint, GLenum, GLint *);
typedef void (*PFN_glGenFramebuffers)(GLsizei, GLuint *);
typedef void (*PFN_glBindFramebuffer)(GLenum, GLuint);
typedef void (*PFN_glGenTextures)(GLsizei, GLuint *);
typedef void (*PFN_glBindTexture)(GLenum, GLuint);
typedef void (*PFN_glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void (*PFN_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (*PFN_glCheckFramebufferStatus)(GLenum);

static PFN_glCreateShader pCreateShader = nullptr;
static PFN_glShaderSource pShaderSource = nullptr;
static PFN_glCompileShader pCompileShader = nullptr;
static PFN_glGetShaderiv pGetShaderiv = nullptr;
static PFN_glCreateProgram pCreateProgram = nullptr;
static PFN_glAttachShader pAttachShader = nullptr;
static PFN_glLinkProgram pLinkProgram = nullptr;
static PFN_glGetProgramiv pGetProgramiv = nullptr;
static PFN_glGenFramebuffers pGenFramebuffers = nullptr;
static PFN_glBindFramebuffer pBindFramebuffer = nullptr;
static PFN_glGenTextures pGenTextures = nullptr;
static PFN_glBindTexture pBindTexture = nullptr;
static PFN_glTexImage2D pTexImage2D = nullptr;
static PFN_glFramebufferTexture2D pFramebufferTexture2D = nullptr;
static PFN_glCheckFramebufferStatus pCheckFbo = nullptr;

static bool LoadCoreFunctions()
{
    pCreateShader = reinterpret_cast<PFN_glCreateShader>(LoadProc("glCreateShader"));
    pShaderSource = reinterpret_cast<PFN_glShaderSource>(LoadProc("glShaderSource"));
    pCompileShader = reinterpret_cast<PFN_glCompileShader>(LoadProc("glCompileShader"));
    pGetShaderiv = reinterpret_cast<PFN_glGetShaderiv>(LoadProc("glGetShaderiv"));
    pCreateProgram = reinterpret_cast<PFN_glCreateProgram>(LoadProc("glCreateProgram"));
    pAttachShader = reinterpret_cast<PFN_glAttachShader>(LoadProc("glAttachShader"));
    pLinkProgram = reinterpret_cast<PFN_glLinkProgram>(LoadProc("glLinkProgram"));
    pGetProgramiv = reinterpret_cast<PFN_glGetProgramiv>(LoadProc("glGetProgramiv"));
    pGenFramebuffers = reinterpret_cast<PFN_glGenFramebuffers>(LoadProc("glGenFramebuffers"));
    pBindFramebuffer = reinterpret_cast<PFN_glBindFramebuffer>(LoadProc("glBindFramebuffer"));
    pGenTextures = reinterpret_cast<PFN_glGenTextures>(LoadProc("glGenTextures"));
    pBindTexture = reinterpret_cast<PFN_glBindTexture>(LoadProc("glBindTexture"));
    pTexImage2D = reinterpret_cast<PFN_glTexImage2D>(LoadProc("glTexImage2D"));
    pFramebufferTexture2D = reinterpret_cast<PFN_glFramebufferTexture2D>(LoadProc("glFramebufferTexture2D"));
    pCheckFbo = reinterpret_cast<PFN_glCheckFramebufferStatus>(LoadProc("glCheckFramebufferStatus"));
    return pCreateShader && pShaderSource && pCompileShader && pGetShaderiv &&
           pCreateProgram && pAttachShader && pLinkProgram && pGetProgramiv &&
           pGenFramebuffers && pBindFramebuffer && pGenTextures && pBindTexture &&
           pTexImage2D && pFramebufferTexture2D && pCheckFbo;
}

static const char *kVs = R"(#version 330 core
layout(location=0) in vec2 aPos;
void main() { gl_Position = vec4(aPos, 0.0, 1.0); })";

static const char *kFs = R"(#version 330 core
out vec4 oCol;
void main() { oCol = vec4(0.2, 0.4, 0.8, 1.0); })";

int main()
{
    const char *cls = "ps2x_gl_selfcheck_wnd";
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = cls;
    RegisterClassA(&wc);

    HWND hwnd = CreateWindowExA(0, cls, "gl-selfcheck", WS_POPUP, 0, 0, 16, 16,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (hwnd == nullptr)
    {
        std::printf("[selfcheck] STATUS: CreateWindow FAILED\n");
        return 2;
    }
    HDC hdc = GetDC(hwnd);
    if (hdc == nullptr)
    {
        std::printf("[selfcheck] STATUS: GetDC FAILED\n");
        DestroyWindow(hwnd);
        return 2;
    }

    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.iLayerType = PFD_MAIN_PLANE;
    int pixFmt = ChoosePixelFormat(hdc, &pfd);
    if (pixFmt == 0 || !SetPixelFormat(hdc, pixFmt, &pfd))
    {
        std::printf("[selfcheck] STATUS: ChoosePixelFormat/SetPixelFormat FAILED\n");
        ReleaseDC(hwnd, hdc);
        DestroyWindow(hwnd);
        return 2;
    }

    HGLRC legacy = wglCreateContext(hdc);
    if (legacy == nullptr)
    {
        std::printf("[selfcheck] STATUS: wglCreateContext FAILED\n");
        ReleaseDC(hwnd, hdc);
        DestroyWindow(hwnd);
        return 2;
    }
    wglMakeCurrent(hdc, legacy);

    typedef HGLRC(WINAPI *PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int *);
    PFN_wglCreateContextAttribsARB createAttribs =
        reinterpret_cast<PFN_wglCreateContextAttribsARB>(wglGetProcAddress("wglCreateContextAttribsARB"));

    HGLRC rc = nullptr;
    if (createAttribs != nullptr)
    {
        const int versions[][3] = {{4, 6, 0}, {4, 3, 0}, {3, 3, 0}};
        for (const auto &v : versions)
        {
            const int attribs[] = {0x2091, v[0], 0x2092, v[1], 0x9126, 0x1, 0};
            rc = createAttribs(hdc, legacy, attribs);
            if (rc != nullptr) break;
        }
    }
    if (rc == nullptr) rc = legacy;
    else wglDeleteContext(legacy);
    wglMakeCurrent(hdc, rc);

    const char *ver = reinterpret_cast<const char *>(glGetString(GL_VERSION));
    const char *ren = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    int major = 0, minor = 0;
    if (ver != nullptr) std::sscanf(ver, "%d.%d", &major, &minor);
    std::printf("[selfcheck] STATUS: context OK renderer=%s version=%s\n",
                ren != nullptr ? ren : "unknown", ver != nullptr ? ver : "unknown");

    const bool gdiGeneric = ren != nullptr && std::strcmp(ren, "GDI Generic") == 0;
    const bool tooOld = major < 3 || (major == 3 && minor < 3);
    if (gdiGeneric || tooOld)
    {
        std::printf("[selfcheck] STATUS: FALLBACK (%s) - runtime will delegate to GSCpuBackend\n",
                    gdiGeneric ? "GDI Generic" : "GL < 3.3");
        wglMakeCurrent(hdc, nullptr);
        wglDeleteContext(rc);
        ReleaseDC(hwnd, hdc);
        DestroyWindow(hwnd);
        return 0;
    }

    if (!LoadCoreFunctions())
    {
        std::printf("[selfcheck] STATUS: FALLBACK (core entry points missing) - runtime will delegate to CPU\n");
        wglMakeCurrent(hdc, nullptr);
        wglDeleteContext(rc);
        ReleaseDC(hwnd, hdc);
        DestroyWindow(hwnd);
        return 0;
    }

    // Shader compile / link
    GLuint vs = pCreateShader(GL_VERTEX_SHADER);
    GLuint fs = pCreateShader(GL_FRAGMENT_SHADER);
    const char *vsSrc = kVs; const char *fsSrc = kFs;
    GLint vsLen = static_cast<GLint>(std::strlen(kVs));
    GLint fsLen = static_cast<GLint>(std::strlen(kFs));
    pShaderSource(vs, 1, &vsSrc, &vsLen);
    pShaderSource(fs, 1, &fsSrc, &fsLen);
    pCompileShader(vs);
    pCompileShader(fs);
    GLint vsOk = 0, fsOk = 0;
    pGetShaderiv(vs, GL_COMPILE_STATUS, &vsOk);
    pGetShaderiv(fs, GL_COMPILE_STATUS, &fsOk);
    std::printf("[selfcheck] STATUS: VS %s, FS %s\n", vsOk ? "COMPILED" : "FAILED", fsOk ? "COMPILED" : "FAILED");

    GLuint prog = pCreateProgram();
    pAttachShader(prog, vs);
    pAttachShader(prog, fs);
    pLinkProgram(prog);
    GLint linked = 0;
    pGetProgramiv(prog, GL_LINK_STATUS, &linked);
    std::printf("[selfcheck] STATUS: program link %s\n", linked ? "LINKED" : "FAILED");

    // Offscreen FBO + clear + readback
    GLuint fbo = 0, tex = 0;
    pGenFramebuffers(1, &fbo);
    pGenTextures(1, &tex);
    pBindTexture(GL_TEXTURE_2D, tex);
    pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    pBindFramebuffer(GL_FRAMEBUFFER, fbo);
    pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLenum fboStatus = pCheckFbo(GL_FRAMEBUFFER);
    std::printf("[selfcheck] STATUS: FBO %s (0x%04X)\n",
                fboStatus == GL_FRAMEBUFFER_COMPLETE ? "COMPLETE" : "INCOMPLETE",
                static_cast<unsigned>(fboStatus));

    glViewport(0, 0, 256, 256);
    glClearColor(0.2f, 0.4f, 0.8f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    GLubyte px[4] = {0, 0, 0, 0};
    glReadPixels(128, 128, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    std::printf("[selfcheck] STATUS: readback pixel RGBA=(%u,%u,%u,%u)\n", px[0], px[1], px[2], px[3]);

    bool pass = vsOk && fsOk && linked && fboStatus == GL_FRAMEBUFFER_COMPLETE &&
                px[2] > 100; // blue channel from the clear color
    std::printf("[selfcheck] STATUS: %s\n", pass ? "PASS" : "FAIL");

    pBindFramebuffer(GL_FRAMEBUFFER, 0);
    wglMakeCurrent(hdc, nullptr);
    wglDeleteContext(rc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    return pass ? 0 : 3;
}
