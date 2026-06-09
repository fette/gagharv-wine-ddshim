/*
 * ddshim.dll — loads as ddraw.dll
 *
 * Forwards all 22 cncdraw.dll (cnc-ddraw) exports via naked JMP trampolines.
 * Also hooks GetProcAddress in Ed5_xp.exe's IAT so that when the game calls
 * GetProcAddress(hGdi32, "GetGlyphOutlineW"), it gets our WOW64 alignment fix.
 */

#include <windows.h>

/* Avoid UCRT imports (not present in Wine prefix); use Win32 and inline only. */
static void *ds_memset(void *s, int c, SIZE_T n)
{ BYTE *p=(BYTE*)s; while(n--)*p++=(BYTE)c; return s; }
static void *ds_memcpy(void *d, const void *s, SIZE_T n)
{ BYTE *dp=(BYTE*)d; const BYTE *sp=(const BYTE*)s; while(n--)*dp++=*sp++; return d; }
#define memset ds_memset
#define memcpy ds_memcpy
#define strcmp  lstrcmpA
#define _stricmp lstrcmpiA

/* ---- GGO alignment fix ---- */

#define GGO_BITMAP 1

typedef DWORD (WINAPI *tGetGlyphOutlineW)(HDC, UINT, UINT, LPGLYPHMETRICS, DWORD, LPVOID, const MAT2 *);
typedef DWORD (WINAPI *tGetGlyphOutlineA)(HDC, UINT, UINT, LPGLYPHMETRICS, DWORD, LPVOID, const MAT2 *);
typedef FARPROC (WINAPI *tGetProcAddress)(HMODULE, LPCSTR);
typedef BOOL   (WINAPI *tTextOutA)(HDC, int, int, LPCSTR, int);
typedef BOOL   (WINAPI *tBitBlt)(HDC, int, int, int, int, HDC, int, int, DWORD);
typedef HBITMAP(WINAPI *tCreateDIBSection)(HDC, const BITMAPINFO *, UINT, void **, HANDLE, DWORD);

static tGetGlyphOutlineW real_W;
static tGetGlyphOutlineA real_A;
static tGetProcAddress   real_GetProcAddress;
static tTextOutA         real_TextOutA;
static tBitBlt           real_BitBlt;
static tCreateDIBSection real_CreateDIBSection;

static void log_msg(const char *msg);

static DWORD fix_buffer(LPGLYPHMETRICS gm, DWORD ret, DWORD cj, LPVOID pv)
{
    UINT w, h, dword_stride, expected, wine_stride;
    BYTE *buf;
    UINT row;

    if (ret == GDI_ERROR || ret == 0 || pv == NULL || cj == 0 || gm == NULL)
        return ret;

    w = gm->gmBlackBoxX;
    h = gm->gmBlackBoxY;
    if (h == 0) return ret;

    dword_stride = ((w + 31) >> 5) << 2;
    expected = dword_stride * h;

    if (ret == expected) return ret;

    if (ret % h != 0) return ret;
    wine_stride = ret / h;
    if (wine_stride <= dword_stride) return ret;

    buf = (BYTE *)pv;
    for (row = 1; row < h; row++)
        MoveMemory(buf + row * dword_stride, buf + row * wine_stride, dword_stride);

    return expected;
}

static DWORD WINAPI hook_W(HDC hdc, UINT ch, UINT fmt, LPGLYPHMETRICS gm,
                    DWORD cj, LPVOID pv, const MAT2 *mat)
{
    DWORD r = real_W(hdc, ch, fmt, gm, cj, pv, mat);
    if (fmt == GGO_BITMAP && pv != NULL) {
        DWORD r2 = fix_buffer(gm, r, cj, pv);
        if (r2 != r) {
            char buf[128];
            wsprintfA(buf, "ddshim: fix_buffer wine=%lu -> dword=%lu\r\n", r, r2);
            log_msg(buf);
        }
        r = r2;
    } else if (fmt == GGO_BITMAP) {
        static int logged = 0;
        if (!logged) { log_msg("ddshim: hook_W GGO_BITMAP size-query\r\n"); logged=1; }
    }
    return r;
}

static DWORD WINAPI hook_A(HDC hdc, UINT ch, UINT fmt, LPGLYPHMETRICS gm,
                    DWORD cj, LPVOID pv, const MAT2 *mat)
{
    DWORD r = real_A(hdc, ch, fmt, gm, cj, pv, mat);
    if (fmt == GGO_BITMAP)
        r = fix_buffer(gm, r, cj, pv);
    return r;
}

/* ---- GDI32 trace / pvBits-sync hooks ---- */

/*
 * The game builds a glyph cache: one TextOutA per Shift-JIS char into a
 * 32x32 1bpp DIBSection, then reads pvBits directly for its DirectDraw blit.
 *
 * Wine WOW64: the 64-bit GDI host renders into its own address space.
 * pvBits (32-bit pointer) stays zero — the host never syncs back.
 * GdiFlush() alone is insufficient.
 *
 * Fix: after every TextOutA, call GetDIBits() to explicitly ask the host to
 * serialise its rendered bitmap into pvBits. GetDIBits() forces the host to
 * copy pixels into the 32-bit buffer we provide, which IS pvBits.
 */

#define MAX_DIBS 16
static struct {
    HBITMAP hbm;
    BYTE   *pvBits;
    int     h;           /* abs scanline count */
    BITMAPINFOHEADER bih;
} s_dibs[MAX_DIBS];
static int s_ndib = 0;

static HBITMAP WINAPI hook_CreateDIBSection(HDC hdc, const BITMAPINFO *bmi, UINT usage,
                                             void **ppvBits, HANDLE hSection, DWORD offset)
{
    HBITMAP hbm = real_CreateDIBSection(hdc, bmi, usage, ppvBits, hSection, offset);
    char buf[192];
    int bpp = bmi ? bmi->bmiHeader.biBitCount : 0;
    int bw  = bmi ? bmi->bmiHeader.biWidth    : 0;
    int bh  = bmi ? bmi->bmiHeader.biHeight   : 0;
    if (hbm && ppvBits && *ppvBits && s_ndib < MAX_DIBS && bmi) {
        s_dibs[s_ndib].hbm    = hbm;
        s_dibs[s_ndib].pvBits = (BYTE *)*ppvBits;
        s_dibs[s_ndib].h      = bh < 0 ? -bh : bh;
        s_dibs[s_ndib].bih    = bmi->bmiHeader;
        s_ndib++;
    }
    wsprintfA(buf, "ddshim: CreateDIBSection hdc=%p %dx%dx%d pvBits=%p hbm=%p\r\n",
              hdc, bw, bh, bpp, ppvBits ? *ppvBits : NULL, hbm);
    log_msg(buf);
    return hbm;
}

static BOOL WINAPI hook_TextOutA(HDC hdc, int x, int y, LPCSTR str, int len)
{
    static BYTE tmp[4096];
    static int  ncall = 0;
    HBITMAP cur_hbm = (HBITMAP)GetCurrentObject(hdc, OBJ_BITMAP);
    int i;

    for (i = 0; i < s_ndib; i++) {
        if (s_dibs[i].hbm == cur_hbm && s_dibs[i].pvBits && s_dibs[i].h > 0) {
            int dst_stride = ((s_dibs[i].bih.biWidth + 31) >> 5) << 2;
            int pvbuf_sz   = s_dibs[i].h * dst_stride;
            BYTE *pv       = s_dibs[i].pvBits;
            WCHAR wch[4]   = {0};
            int ggo_nz     = 0;
            int row_off    = 0;
            DWORD sz       = GDI_ERROR;

            /* Zero pvBits so Wine's TextOutA (called below) does NOT clobber
             * our data.  Wine only syncs pvBits back when it sees a non-zero
             * background; with zeros it renders into its own 64-bit buffer
             * and leaves pvBits alone. */
            memset(pv, 0, pvbuf_sz);

            if (real_W && len >= 1 &&
                MultiByteToWideChar(932, 0, str, len, wch, 3) >= 1)
            {
                GLYPHMETRICS gm;
                MAT2 mat = {{0,1},{0,0},{0,0},{0,1}};
                TEXTMETRICA tm;
                int baseline_y;

                GetTextMetricsA(hdc, &tm);
                baseline_y = y + (int)tm.tmAscent;

                sz = real_W(hdc, wch[0], GGO_BITMAP, &gm, 0, NULL, &mat);

                if (sz != GDI_ERROR && sz > 0 && sz <= sizeof(tmp)) {
                    DWORD fill_ret;
                    int dw_stride, wine_stride, r, b, cp;

                    memset(tmp, 0, sz);
                    fill_ret = real_W(hdc, wch[0], GGO_BITMAP, &gm, sz, tmp, &mat);

                    if (fill_ret != GDI_ERROR && gm.gmBlackBoxY > 0) {
                        dw_stride = ((gm.gmBlackBoxX + 31) >> 5) << 2;
                        if (fill_ret > 0 && fill_ret % gm.gmBlackBoxY == 0 &&
                            fill_ret / gm.gmBlackBoxY > (DWORD)dw_stride)
                            wine_stride = fill_ret / gm.gmBlackBoxY;
                        else
                            wine_stride = dw_stride;

                        row_off = baseline_y - (int)gm.gmptGlyphOrigin.y;
                        if (row_off < 0) row_off = 0;

                        cp = dw_stride < dst_stride ? dw_stride : dst_stride;
                        for (r = 0; r < (int)gm.gmBlackBoxY; r++) {
                            int dst_row = r + row_off;
                            BYTE *src, *dst_p;
                            if (dst_row >= s_dibs[i].h) break;
                            src   = tmp + r * wine_stride;
                            dst_p = pv  + dst_row * dst_stride;
                            memcpy(dst_p, src, cp);
                            for (b = 0; b < cp; b++) if (src[b]) ggo_nz++;
                        }
                        /* Game checks pvBits[0..3] != 0 to confirm a cached glyph.
                         * When row_off > 0 (or glyph row 0 is blank), row 0 stays
                         * zeroed — set a sentinel bit so the check passes. */
                        if (*(DWORD*)pv == 0)
                            pv[3] |= 0x01;
                    }
                }

                if (ncall < 200 || ggo_nz == 0) {
                    char buf[192];
                    wsprintfA(buf,
                        "ddshim: [%d] U+%04X ro=%d sz=%lu nz=%d p=%02x%02x%02x%02x\r\n",
                        ncall, (UINT)wch[0], row_off, sz, ggo_nz,
                        pv[0], pv[1], pv[2], pv[3]);
                    log_msg(buf);
                }
            }

            ncall++;
            return TRUE;
        }
    }

    return real_TextOutA(hdc, x, y, str, len);
}

static BOOL WINAPI hook_BitBlt(HDC hdcDst, int xDst, int yDst, int w, int h,
                               HDC hdcSrc, int xSrc, int ySrc, DWORD rop)
{
    static int n = 0;
    if (n++ == 0) {
        char buf[160];
        wsprintfA(buf, "ddshim: BitBlt (first call) dst=%p src=%p rop=%08lx\r\n",
                  hdcDst, hdcSrc, rop);
        log_msg(buf);
    }
    return real_BitBlt(hdcDst, xDst, yDst, w, h, hdcSrc, xSrc, ySrc, rop);
}

/* ---- GetProcAddress hook ---- */

static FARPROC WINAPI hook_GetProcAddress(HMODULE hMod, LPCSTR lpProcName)
{
    static int n = 0;
    if (n < 60 && lpProcName && (ULONG_PTR)lpProcName > 0xFFFF) {
        char buf[160];
        wsprintfA(buf, "ddshim: GPA[%d](\"%s\")\r\n", ++n, lpProcName);
        log_msg(buf);
    }
    if (lpProcName && (ULONG_PTR)lpProcName > 0xFFFF) {
        if (strcmp(lpProcName, "GetGlyphOutlineW") == 0 && real_W)
            return (FARPROC)hook_W;
        if (strcmp(lpProcName, "GetGlyphOutlineA") == 0 && real_A)
            return (FARPROC)hook_A;
    }
    return real_GetProcAddress(hMod, lpProcName);
}

/* ---- IAT patch helper ---- */

static void patch_iat(HMODULE hmod, const char *dll, const char *fn, void *hook, void **real_out)
{
    BYTE *base = (BYTE *)hmod;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_DATA_DIRECTORY *dir;
    IMAGE_IMPORT_DESCRIPTOR *desc;

    if (!hmod) return;
    dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress) return;

    for (desc = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress);
         desc->Name; desc++) {
        IMAGE_THUNK_DATA *orig, *thunk;
        if (_stricmp((char *)(base + desc->Name), dll) != 0) continue;

        orig  = (IMAGE_THUNK_DATA *)(base + desc->OriginalFirstThunk);
        thunk = (IMAGE_THUNK_DATA *)(base + desc->FirstThunk);
        for (; orig->u1.AddressOfData; orig++, thunk++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old;
            if (orig->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + orig->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, fn) != 0) continue;
            *real_out = (void *)(ULONG_PTR)thunk->u1.Function;
            VirtualProtect(&thunk->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &old);
            thunk->u1.Function = (ULONG_PTR)hook;
            VirtualProtect(&thunk->u1.Function, sizeof(ULONG_PTR), old, &old);
            return;
        }
    }
}

/* ---- cncdraw.dll forwarding trampolines ---- */
/*
 * Each DECL_FWD creates a naked JMP trampoline: p_Name holds the real function
 * address; the exported Name() simply jumps there, preserving the exact stack
 * frame so __stdcall callee cleanup works correctly for any argument count.
 */

#define DECL_FWD(name) \
    static void *p_##name; \
    __attribute__((naked)) void WINAPI name(void) \
    { __asm__ volatile ("jmp *_p_" #name); }

DECL_FWD(AcquireDDThreadLock)
DECL_FWD(CompleteCreateSysmemSurface)
DECL_FWD(D3DParseUnknownCommand)
DECL_FWD(DDEnableZoom)
DECL_FWD(DDGetProcAddress)
DECL_FWD(DDInternalLock)
DECL_FWD(DDInternalUnlock)
DECL_FWD(DDIsWindowed)
DECL_FWD(DirectDrawCreate)
DECL_FWD(DirectDrawCreateClipper)
DECL_FWD(DirectDrawCreateEx)
DECL_FWD(DirectDrawEnumerateA)
DECL_FWD(DirectDrawEnumerateExA)
DECL_FWD(DirectDrawEnumerateExW)
DECL_FWD(DirectDrawEnumerateW)
DECL_FWD(DirectInput8Create)
DECL_FWD(DirectInputCreateA)
DECL_FWD(DirectInputCreateEx)
DECL_FWD(DirectInputCreateW)
DECL_FWD(GameHandlesClose)
DECL_FWD(ReleaseDDThreadLock)
DECL_FWD(pvBmpBits)

static void resolve_forward(HMODULE m, const char *name, void **out)
{
    void *p = (void *)GetProcAddress(m, name);
    if (p) *out = p;
}

/* ---- Logging ---- */

static void log_msg(const char *msg)
{
    HANDLE hf = CreateFileA("C:\\gdifix.log", GENERIC_WRITE, FILE_SHARE_READ,
                             NULL, OPEN_ALWAYS, 0, NULL);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD w;
        SetFilePointer(hf, 0, NULL, FILE_END);
        WriteFile(hf, msg, lstrlenA(msg), &w, NULL);
        CloseHandle(hf);
    }
}

/* ---- DllMain ---- */

BOOL WINAPI DllMain(HINSTANCE hDll, DWORD reason, LPVOID reserved)
{
    HMODULE cncdraw, hgdi, hgame;
    char buf[256];

    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(hDll);

    log_msg("ddshim: DllMain\r\n");

    cncdraw = LoadLibraryA("cncdraw.dll");
    if (!cncdraw) { log_msg("ddshim: cncdraw.dll not found\r\n"); return FALSE; }

    /* Resolve all forwards */
    resolve_forward(cncdraw, "AcquireDDThreadLock",       &p_AcquireDDThreadLock);
    resolve_forward(cncdraw, "CompleteCreateSysmemSurface",&p_CompleteCreateSysmemSurface);
    resolve_forward(cncdraw, "D3DParseUnknownCommand",     &p_D3DParseUnknownCommand);
    resolve_forward(cncdraw, "DDEnableZoom",               &p_DDEnableZoom);
    resolve_forward(cncdraw, "DDGetProcAddress",           &p_DDGetProcAddress);
    resolve_forward(cncdraw, "DDInternalLock",             &p_DDInternalLock);
    resolve_forward(cncdraw, "DDInternalUnlock",           &p_DDInternalUnlock);
    resolve_forward(cncdraw, "DDIsWindowed",               &p_DDIsWindowed);
    resolve_forward(cncdraw, "DirectDrawCreate",           &p_DirectDrawCreate);
    resolve_forward(cncdraw, "DirectDrawCreateClipper",    &p_DirectDrawCreateClipper);
    resolve_forward(cncdraw, "DirectDrawCreateEx",         &p_DirectDrawCreateEx);
    resolve_forward(cncdraw, "DirectDrawEnumerateA",       &p_DirectDrawEnumerateA);
    resolve_forward(cncdraw, "DirectDrawEnumerateExA",     &p_DirectDrawEnumerateExA);
    resolve_forward(cncdraw, "DirectDrawEnumerateExW",     &p_DirectDrawEnumerateExW);
    resolve_forward(cncdraw, "DirectDrawEnumerateW",       &p_DirectDrawEnumerateW);
    resolve_forward(cncdraw, "DirectInput8Create",         &p_DirectInput8Create);
    resolve_forward(cncdraw, "DirectInputCreateA",         &p_DirectInputCreateA);
    resolve_forward(cncdraw, "DirectInputCreateEx",        &p_DirectInputCreateEx);
    resolve_forward(cncdraw, "DirectInputCreateW",         &p_DirectInputCreateW);
    resolve_forward(cncdraw, "GameHandlesClose",           &p_GameHandlesClose);
    resolve_forward(cncdraw, "ReleaseDDThreadLock",        &p_ReleaseDDThreadLock);
    resolve_forward(cncdraw, "pvBmpBits",                  &p_pvBmpBits);

    wsprintfA(buf, "ddshim: DirectDrawCreate=%p\r\n", p_DirectDrawCreate);
    log_msg(buf);

    /* Get real GetGlyphOutline before hooking GetProcAddress */
    hgdi = GetModuleHandleA("gdi32.dll");
    if (!hgdi) hgdi = GetModuleHandleA("GDI32.dll");
    if (hgdi) {
        real_W = (tGetGlyphOutlineW)GetProcAddress(hgdi, "GetGlyphOutlineW");
        real_A = (tGetGlyphOutlineA)GetProcAddress(hgdi, "GetGlyphOutlineA");
    }
    wsprintfA(buf, "ddshim: real_W=%p real_A=%p\r\n", real_W, real_A);
    log_msg(buf);

    /* Patch GetProcAddress in the game's IAT */
    hgame = GetModuleHandleA(NULL);
    patch_iat(hgame, "KERNEL32.dll", "GetProcAddress",
              hook_GetProcAddress, (void **)&real_GetProcAddress);

    wsprintfA(buf, "ddshim: real_GPA=%p hook=%p\r\n",
              real_GetProcAddress, hook_GetProcAddress);
    log_msg(buf);

    /* Patch GDI32 text/blit pipeline in the game's IAT */
    patch_iat(hgame, "GDI32.dll", "TextOutA",
              hook_TextOutA, (void **)&real_TextOutA);
    patch_iat(hgame, "GDI32.dll", "BitBlt",
              hook_BitBlt, (void **)&real_BitBlt);
    patch_iat(hgame, "GDI32.dll", "CreateDIBSection",
              hook_CreateDIBSection, (void **)&real_CreateDIBSection);

    wsprintfA(buf, "ddshim: TextOutA=%p BitBlt=%p CreateDIBSection=%p\r\n",
              real_TextOutA, real_BitBlt, real_CreateDIBSection);
    log_msg(buf);

    log_msg("ddshim: ready\r\n");
    return TRUE;
}
