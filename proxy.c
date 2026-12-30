/*
 * dsound.dll proxy for QQMusic (32-bit).
 *
 * Drop this DLL next to QQMusic.exe.  It exports the complete Windows
 * dsound.dll export table (ordinals 1..12) and forwards every call to the
 * real system dsound.dll.  No QQMusic file is replaced.
 *
 * Extra: a narrowly-scoped Vectored Exception Handler defeats the x86-64
 * anti-cheat injector bug: a 64-bit stub (movabs rax, imm64 / ... / STI)
 * is run inside this 32-bit WOW64 process.  In 32-bit mode the first
 * movabs decodes as "dec eax; mov eax, imm32", so execution resumes on the
 * 5th immediate byte (0xFB = STI -> #GP -> EXCEPTION_PRIV_INSTRUCTION).
 * The VEH recognises exactly that byte pattern and exits only the injected
 * thread.  Every other exception returns EXCEPTION_CONTINUE_SEARCH, so
 * QQMusic's own crash handling (ExceptCatch.dll / SetUnhandledExceptionFilter)
 * and all SEH frame handlers see those exceptions unchanged.
 *
 * Set env QMDSPROXY_NO_VEH=1 to disable the VEH (A/B test: crash returns).
 * Log: %TEMP%\qqmusic_dsound_proxy.log
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>

typedef HRESULT (WINAPI *PFN_DSCreate)(const GUID *, void **, IUnknown *);
typedef BOOL    (WINAPI *PFN_DSEnum)(void *, void *);
typedef HRESULT (WINAPI *PFN_DllGetClassObject)(const GUID *, const GUID *, void **);
typedef HRESULT (WINAPI *PFN_DllCanUnloadNow)(void);
typedef BOOL    (WINAPI *PFN_GetDeviceID)(const GUID *, GUID *);
typedef HRESULT (WINAPI *PFN_DSFullDuplex)(const GUID *, const GUID *, void *, void *, HWND, DWORD, void **, void **, void **, IUnknown *);

static HMODULE              g_self   = NULL;
static volatile PVOID       g_real   = NULL;
static PVOID                g_veh    = NULL;
static volatile LONG        g_hits   = 0;

/* ---------- tiny log (no CRT, safe to call from VEH) ---------- */
static void proxy_log(const char *tag, DWORD a, DWORD b)
{
    char path[MAX_PATH];
    char buf[192];
    DWORD n, len, written;
    HANDLE h;

    n = GetTempPathA(MAX_PATH, path);
    if (n == 0 || n >= MAX_PATH - 32)
        return;
    lstrcatA(path, "qqmusic_dsound_proxy.log");

    h = CreateFileA(path, FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;

    len = (DWORD)wsprintfA(buf, "%s %08lx %08lx\r\n", tag, a, b);
    WriteFile(h, buf, len, &written, NULL);
    CloseHandle(h);
}

/* Read one byte only if it is in committed, private, readable memory.  Each
 * byte is validated on its own page, so a stub that starts near the end of a
 * page and whose faulting byte lands in the next page (or a stub starting at
 * the first byte of a page whose predecessor is uncommitted) is handled
 * without depending on page alignment. */
static int veh_read_private_byte(const BYTE *a, BYTE *out)
{
    MEMORY_BASIC_INFORMATION mbi;

    if (VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi)) != sizeof(mbi))
        return 0;
    if (mbi.Type != MEM_PRIVATE)
        return 0;
    if ((mbi.State & MEM_COMMIT) == 0)
        return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))
        return 0;
    *out = *a;
    return 1;
}

/* ---------- VEH: only the injected-x64-stub signature ---------- */
static LONG CALLBACK veh_handler(PEXCEPTION_POINTERS ep)
{
    PEXCEPTION_RECORD er;
    PCONTEXT          c;
    BYTE             *p;
    if (ep == NULL)
        return EXCEPTION_CONTINUE_SEARCH;
    er = ep->ExceptionRecord;
    c  = ep->ContextRecord;
    if (er == NULL || c == NULL)
        return EXCEPTION_CONTINUE_SEARCH;
    if (er->ExceptionCode != EXCEPTION_PRIV_INSTRUCTION)
        return EXCEPTION_CONTINUE_SEARCH;

    p = (BYTE *)(DWORD_PTR)c->Eip;
    if ((DWORD_PTR)p < 0x10006)   /* leaves room for p - 6, avoids underflow */
        return EXCEPTION_CONTINUE_SEARCH;

    /* x64 stub executed as x86:
     *   48 B8 <imm32>  [EIP: FB = STI -> #GP(MODE)]
     * Only this exact pattern is handled.  Every byte is read through
     * veh_read_private_byte, which validates its own page: the blob may
     * start at the first byte of a committed page (previous page reserved or
     * uncommitted) or just before a page boundary (p-6/p-5 on the previous
     * page while p is on the next). */
    {
        BYTE b0, bm6, bm5;
        if (!veh_read_private_byte(p, &b0) || b0 != 0xFB)
            return EXCEPTION_CONTINUE_SEARCH;
        if (!veh_read_private_byte(p - 6, &bm6) ||
            !veh_read_private_byte(p - 5, &bm5))
            return EXCEPTION_CONTINUE_SEARCH;
        if (bm6 != 0x48 || bm5 != 0xB8)
            return EXCEPTION_CONTINUE_SEARCH;
    }

    InterlockedIncrement(&g_hits);
    proxy_log("VEH:x64-stub-stop-eip", (DWORD)(DWORD_PTR)p, (DWORD)g_hits);

    /* Kill only the injected thread; the process survives.  ExitThread does
     * not return.  If it somehow did, fall back to the normal chain. */
    ExitThread(0);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ---------- load the real system dsound.dll (not ourselves) ---------- */
static HMODULE get_real(void)
{
    HMODULE h = (HMODULE)InterlockedCompareExchangePointer(&g_real, NULL, NULL);
    wchar_t sys[MAX_PATH];
    wchar_t tmp[MAX_PATH];
    UINT n;
    HMODULE real = NULL;

    if (h != NULL)
        return h;

    n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 16)
        return NULL;
    lstrcatW(sys, L"\\dsound.dll");          /* SysWOW64 in a 32-bit process */

    real = LoadLibraryExW(sys, NULL, 0);
    if (real == g_self)                      /* loader gave us our own module */
        real = NULL;

    if (real == NULL) {
        /* Fallback: load a renamed copy of the real DLL so the loader
         * cannot confuse it with this proxy. */
        if (GetTempPathW(MAX_PATH, tmp) != 0 &&
            lstrlenW(tmp) + 32 < MAX_PATH) {
            lstrcatW(tmp, L"qmsys_dsound_real.dll");
            if (CopyFileW(sys, tmp, FALSE)) {
                real = LoadLibraryW(tmp);
                if (real == g_self)
                    real = NULL;
            }
        }
    }

    if (real != NULL)
        InterlockedCompareExchangePointer(&g_real, (PVOID)real, NULL);
    return (HMODULE)InterlockedCompareExchangePointer(&g_real, NULL, NULL);
}

#define FORWARD_0(n, name)                                 \
    HRESULT WINAPI n(void) {                               \
        HMODULE h = get_real(); PFN_DllCanUnloadNow fn;    \
        if (!h) return E_FAIL;                             \
        fn = (PFN_DllCanUnloadNow)GetProcAddress(h, name); \
        return fn ? fn() : E_FAIL;                         \
    }

HRESULT WINAPI _proxy_DirectSoundCreate(const GUID *g, void **pp, IUnknown *o)
{
    HMODULE h = get_real(); PFN_DSCreate fn;
    if (!h) return E_FAIL;
    fn = (PFN_DSCreate)GetProcAddress(h, "DirectSoundCreate");
    return fn ? fn(g, pp, o) : E_FAIL;
}

HRESULT WINAPI _proxy_DirectSoundCreate8(const GUID *g, void **pp, IUnknown *o)
{
    HMODULE h = get_real(); PFN_DSCreate fn;
    if (!h) return E_FAIL;
    fn = (PFN_DSCreate)GetProcAddress(h, "DirectSoundCreate8");
    return fn ? fn(g, pp, o) : E_FAIL;
}

HRESULT WINAPI _proxy_DirectSoundCaptureCreate(const GUID *g, void **pp, IUnknown *o)
{
    HMODULE h = get_real(); PFN_DSCreate fn;
    if (!h) return E_FAIL;
    fn = (PFN_DSCreate)GetProcAddress(h, "DirectSoundCaptureCreate");
    return fn ? fn(g, pp, o) : E_FAIL;
}

HRESULT WINAPI _proxy_DirectSoundCaptureCreate8(const GUID *g, void **pp, IUnknown *o)
{
    HMODULE h = get_real(); PFN_DSCreate fn;
    if (!h) return E_FAIL;
    fn = (PFN_DSCreate)GetProcAddress(h, "DirectSoundCaptureCreate8");
    return fn ? fn(g, pp, o) : E_FAIL;
}

BOOL WINAPI _proxy_DirectSoundEnumerateA(void *cb, void *ctx)
{
    HMODULE h = get_real(); PFN_DSEnum fn;
    if (!h) return FALSE;
    fn = (PFN_DSEnum)GetProcAddress(h, "DirectSoundEnumerateA");
    return fn ? fn(cb, ctx) : FALSE;
}

BOOL WINAPI _proxy_DirectSoundEnumerateW(void *cb, void *ctx)
{
    HMODULE h = get_real(); PFN_DSEnum fn;
    if (!h) return FALSE;
    fn = (PFN_DSEnum)GetProcAddress(h, "DirectSoundEnumerateW");
    return fn ? fn(cb, ctx) : FALSE;
}

BOOL WINAPI _proxy_DirectSoundCaptureEnumerateA(void *cb, void *ctx)
{
    HMODULE h = get_real(); PFN_DSEnum fn;
    if (!h) return FALSE;
    fn = (PFN_DSEnum)GetProcAddress(h, "DirectSoundCaptureEnumerateA");
    return fn ? fn(cb, ctx) : FALSE;
}

BOOL WINAPI _proxy_DirectSoundCaptureEnumerateW(void *cb, void *ctx)
{
    HMODULE h = get_real(); PFN_DSEnum fn;
    if (!h) return FALSE;
    fn = (PFN_DSEnum)GetProcAddress(h, "DirectSoundCaptureEnumerateW");
    return fn ? fn(cb, ctx) : FALSE;
}

BOOL WINAPI _proxy_GetDeviceID(const GUID *in, GUID *out)
{
    HMODULE h = get_real(); PFN_GetDeviceID fn;
    if (!h) return FALSE;
    fn = (PFN_GetDeviceID)GetProcAddress(h, "GetDeviceID");
    return fn ? fn(in, out) : FALSE;
}

HRESULT WINAPI _proxy_DirectSoundFullDuplexCreate(
    const GUID *a, const GUID *b, void *c, void *d, HWND e, DWORD f,
    void **g, void **h2, void **i, IUnknown *j)
{
    HMODULE h = get_real(); PFN_DSFullDuplex fn;
    if (!h) return E_FAIL;
    fn = (PFN_DSFullDuplex)GetProcAddress(h, "DirectSoundFullDuplexCreate");
    return fn ? fn(a, b, c, d, e, f, g, h2, i, j) : E_FAIL;
}

HRESULT WINAPI _proxy_DllGetClassObject(const GUID *clsid, const GUID *iid, void **out)
{
    HMODULE h = get_real(); PFN_DllGetClassObject fn;
    if (!h) return E_FAIL;
    fn = (PFN_DllGetClassObject)GetProcAddress(h, "DllGetClassObject");
    return fn ? fn(clsid, iid, out) : E_FAIL;
}

FORWARD_0(_proxy_DllCanUnloadNow, "DllCanUnloadNow")

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    char v[8];
    (void)reserved;

    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);

        if (GetEnvironmentVariableA("QMDSPROXY_NO_VEH", v, sizeof(v)) == 0) {
            g_veh = AddVectoredExceptionHandler(1, veh_handler);
            proxy_log("VEH-installed", (DWORD)(DWORD_PTR)g_veh, 0);
        } else {
            proxy_log("VEH-disabled-by-env", 0, 0);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_veh != NULL)
            RemoveVectoredExceptionHandler(g_veh);
    }
    return TRUE;
}
