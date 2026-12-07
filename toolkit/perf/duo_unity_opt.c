/*
 * toolkit/perf/duo_unity_opt.c
 *
 * Universal, 100% synchronous, zero-depot-modification, RVA-independent runtime
 * optimizer shim for Unity IL2CPP games on DuoLinux (Retroid Pocket Duo Lite,
 * Cortex-A73 ARMv8.0-A + Hangover Wine + FEX-2612 ARM64EC).
 *
 * Architecture (zero background threads, zero SMC race conditions):
 *   - Loaded strictly opt-in as a prefix-local system32\version.dll proxy
 *     (forwarding all 17 VERSION.dll exports to duo_sys_version.dll -> builtin).
 *   - Because UnityPlayer.dll statically imports VERSION.dll, DllMain runs
 *     synchronously BEFORE UnityMain starts, hooking UnityPlayer.dll's single
 *     IAT slot for KERNEL32.dll!GetProcAddress.
 *   - When UnityPlayer.dll resolves GameAssembly.dll's IL2CPP exports:
 *       * il2cpp_gc_wbarrier_set_field ->
 *           [S3A] Scans GameAssembly.dll .text for the unique 21-byte Boehm
 *                 Incremental GC write-barrier (`prefetchw; mov; mov; bts;
 *                 lock cmpxchg; jne; ret`) and patches in a `jc ret` sticky-bit
 *                 fastpath so already-dirty pages skip ARMv8.0 LL/SC stalls.
 *           [S3B] Returns a 30-byte zero-frame x86_64 stub that performs
 *                 `*target = val` and skips the Boehm heap card mark whenever
 *                 `val == NULL` or `target` is on the current thread's stack
 *                 (already scanned as root by Boehm GC).
 *       * il2cpp_init ->
 *           Calls real il2cpp_init() to register all Unity ICalls, then
 *           synchronously resolves hot Unity ICalls via il2cpp_resolve_icall()
 *           (zero hardcoded RVAs!) and installs signature-verified fastpaths:
 *           [S1A] RectTransform no-op setters (set_sizeDelta, set_anchorMin,
 *                 set_anchorMax, set_pivot, set_anchoredPosition): skips
 *                 mid-frame hierarchy walks when writing bit-identical Vector2.
 *           [S1B] RectTransform::UpdateIfTransformDispatchIsDirty O(1) fast
 *                 exit: decoded dynamically from set_sizeDelta_Injected; exits
 *                 in O(1) when self and all ancestors have dirtyBit == 0
 *                 instead of scanning hundreds of thousands of clean nodes.
 *           [S2A] Material::SetFloatImpl no-op fastpath: skips redundant dirty
 *                 marking & GPU constant buffer uploads when RB-tree value
 *                 bit-matches and unique SharedMaterialData is already synced.
 *           [S3C] Core Unity ICall fastpaths (Component::get_transform,
 *                 Component::get_gameObject, Renderer::GetMaterial,
 *                 Object::GetName): bypasses 4x ScriptingObjectPtr stack
 *                 write-barriers & redundant managed-wrapper lookups when the
 *                 native object is alive and already wrapped (exact fallback to
 *                 original Unity ICall for NULL/destroyed/unwrapped objects).
 *
 * Env toggles (all default 1 when DLL is active; set 0 for exact A/B isolation):
 *   DUO_UNITY_OPT=1|0            Master enable
 *   DUO_UNITY_OPT_GC_BARRIER=1|0 [S3A] Boehm GC sticky-bit fastpath
 *   DUO_UNITY_OPT_ICALL_WB=1|0   [S3B] Unity ICall stack/NULL wbarrier stub
 *   DUO_UNITY_OPT_ICALL_FAST=1|0 [S3C] Component/Renderer/Object ICall fastpaths
 *   DUO_UNITY_OPT_RECT_SET=1|0   [S1A] RectTransform no-op setters
 *   DUO_UNITY_OPT_RECT_DIRTY=1|0 [S1B] UpdateIfTransformDispatchIsDirty O(1) exit
 *   DUO_UNITY_OPT_MAT_FLOAT=1|0  [S2A] Material::SetFloatImpl no-op fastpath
 *   DUO_UNITY_OPT_LOG=0|1        Write diagnostic summary to Z:\tmp\duo_unity_opt.log
 *
 * Cross-build (x86_64 Windows PE DLL via llvm-mingw):
 *   x86_64-w64-mingw32-clang -O3 -shared -s toolkit/perf/duo_unity_opt.c \
 *       toolkit/perf/duo_unity_opt.def -o version.dll -Wl,--enable-stdcall-fixup
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- Real system32\version.dll forwarding ---------------- */
static HMODULE g_real_ver = NULL;
static CRITICAL_SECTION g_ver_cs;
static volatile LONG g_ver_cs_init = 0;

static void ensure_real_ver(void) {
    if (g_real_ver) return;
    if (InterlockedCompareExchange(&g_ver_cs_init, 1, 0) == 0) {
        InitializeCriticalSection(&g_ver_cs);
        InterlockedExchange(&g_ver_cs_init, 2);
    } else {
        while (g_ver_cs_init != 2) Sleep(0);
    }
    EnterCriticalSection(&g_ver_cs);
    if (!g_real_ver) {
        char sysdir[MAX_PATH];
        UINT n = GetSystemDirectoryA(sysdir, MAX_PATH);
        if (n > 0 && n < MAX_PATH - 24) {
            strcat(sysdir, "\\duo_sys_version.dll");
            g_real_ver = LoadLibraryA(sysdir);
        }
    }
    LeaveCriticalSection(&g_ver_cs);
}

#define FWD_PROC(ret, name, params, args) \
    typedef ret (WINAPI *pfn_##name) params; \
    static pfn_##name g_pfn_##name = NULL; \
    ret WINAPI name params { \
        if (!g_pfn_##name) { \
            ensure_real_ver(); \
            if (g_real_ver) g_pfn_##name = (pfn_##name)GetProcAddress(g_real_ver, #name); \
        } \
        return g_pfn_##name ? g_pfn_##name args : (ret)0; \
    }

FWD_PROC(BOOL, GetFileVersionInfoA, (LPCSTR a, DWORD b, DWORD c, LPVOID d), (a, b, c, d))
FWD_PROC(BOOL, GetFileVersionInfoW, (LPCWSTR a, DWORD b, DWORD c, LPVOID d), (a, b, c, d))
FWD_PROC(DWORD, GetFileVersionInfoSizeA, (LPCSTR a, LPDWORD b), (a, b))
FWD_PROC(DWORD, GetFileVersionInfoSizeW, (LPCWSTR a, LPDWORD b), (a, b))
FWD_PROC(BOOL, GetFileVersionInfoExA, (DWORD f, LPCSTR a, DWORD b, DWORD c, LPVOID d), (f, a, b, c, d))
FWD_PROC(BOOL, GetFileVersionInfoExW, (DWORD f, LPCWSTR a, DWORD b, DWORD c, LPVOID d), (f, a, b, c, d))
FWD_PROC(DWORD, GetFileVersionInfoSizeExA, (DWORD f, LPCSTR a, LPDWORD b), (f, a, b))
FWD_PROC(DWORD, GetFileVersionInfoSizeExW, (DWORD f, LPCWSTR a, LPDWORD b), (f, a, b))
FWD_PROC(BOOL, GetFileVersionInfoByHandle, (DWORD f, HANDLE h, LPVOID *p, DWORD *l), (f, h, p, l))
FWD_PROC(DWORD, VerFindFileA, (DWORD a, LPSTR b, LPSTR c, LPSTR d, LPSTR e, PUINT f, LPSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD_PROC(DWORD, VerFindFileW, (DWORD a, LPWSTR b, LPWSTR c, LPWSTR d, LPWSTR e, PUINT f, LPWSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD_PROC(DWORD, VerInstallFileA, (DWORD a, LPSTR b, LPSTR c, LPSTR d, LPSTR e, LPSTR f, LPSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD_PROC(DWORD, VerInstallFileW, (DWORD a, LPWSTR b, LPWSTR c, LPWSTR d, LPWSTR e, LPWSTR f, LPWSTR g, PUINT h), (a, b, c, d, e, f, g, h))
FWD_PROC(DWORD, VerLanguageNameA, (DWORD a, LPSTR b, DWORD c), (a, b, c))
FWD_PROC(DWORD, VerLanguageNameW, (DWORD a, LPWSTR b, DWORD c), (a, b, c))
FWD_PROC(BOOL, VerQueryValueA, (LPCVOID a, LPCSTR b, LPVOID *c, PUINT d), (a, b, c, d))
FWD_PROC(BOOL, VerQueryValueW, (LPCVOID a, LPCWSTR b, LPVOID *c, PUINT d), (a, b, c, d))

/* ---------------- Helpers & Executable Trampoline Pool ---------------- */
static int env_on(const char *k, int defval) {
    char buf[16];
    DWORD n = GetEnvironmentVariableA(k, buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf)) return defval;
    return (buf[0] != '0' && buf[0] != 'f' && buf[0] != 'F' && buf[0] != 'n' && buf[0] != 'N');
}

static int g_log = 0;
static int g_opt_gc_barrier = 1;
static int g_opt_icall_wb   = 1;
static int g_opt_icall_fast = 1;
static int g_opt_rect_set   = 1;
static int g_opt_rect_dirty = 1;
static int g_opt_mat_float  = 1;
static int g_opt_qpc        = 1;
static int g_opt_tf_noop    = 1;
static int g_opt_go_active  = 1;
static int g_opt_shader_id  = 1;

static void log_msg(const char *msg) {
    if (!g_log) return;
    FILE *f = fopen("Z:\\tmp\\duo_unity_opt.log", "a");
    if (f) {
        fprintf(f, "%s\n", msg);
        fclose(f);
    }
}

static uint8_t *g_tramp_page = NULL;
static size_t g_tramp_off = 0;

static uint8_t *alloc_tramp(size_t sz) {
    if (!g_tramp_page) {
        g_tramp_page = (uint8_t *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        g_tramp_off = 0;
    }
    if (!g_tramp_page || g_tramp_off + sz + 16 > 4096) return NULL;
    uint8_t *p = g_tramp_page + g_tramp_off;
    g_tramp_off = (g_tramp_off + sz + 15) & ~(size_t)15;
    return p;
}

static void write_abs_jmp(uint8_t *dst, void *target) {
    dst[0] = 0xFF; dst[1] = 0x25;
    dst[2] = 0x00; dst[3] = 0x00; dst[4] = 0x00; dst[5] = 0x00;
    uint64_t addr = (uint64_t)(uintptr_t)target;
    memcpy(dst + 6, &addr, 8);
}

static void *install_detour(uint8_t *target, const uint8_t *sig, size_t sig_len, size_t copy_len, void *hook_fn) {
    if (!target || copy_len < 14 || memcmp(target, sig, sig_len) != 0) return NULL;
    uint8_t *tramp = alloc_tramp(copy_len + 14);
    if (!tramp) return NULL;
    memcpy(tramp, target, copy_len);
    write_abs_jmp(tramp + copy_len, target + copy_len);

    DWORD oldp = 0;
    if (!VirtualProtect(target, copy_len, PAGE_EXECUTE_READWRITE, &oldp)) return NULL;
    write_abs_jmp(target, hook_fn);
    for (size_t i = 14; i < copy_len; i++) target[i] = 0x90;
    VirtualProtect(target, copy_len, oldp, &oldp);
    FlushInstructionCache(GetCurrentProcess(), target, copy_len);
    FlushInstructionCache(GetCurrentProcess(), tramp, copy_len + 14);
    return tramp;
}

static int32_t read_i32(const uint8_t *p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}

/* ---------------- [S1B] UpdateIfTransformDispatchIsDirty ---------------- */
typedef struct {
    uint8_t *hierarchy;
    int32_t index;
    int32_t pad;
} TransformAccess;

typedef void (*pfn_get_ta_t)(void *self, TransformAccess *out);
typedef void (*pfn_upd_dirty_t)(void *self, uint8_t sendMsg);

static int32_t *g_reentrancy = NULL;
static uint32_t *g_dirtyBitIdx = NULL;
static pfn_get_ta_t g_fn_get_ta = NULL;
static pfn_upd_dirty_t orig_upd_dirty = NULL;

static void hook_UpdateIfTransformDispatchIsDirty(void *self, uint8_t sendMsg) {
    if (*g_reentrancy > 1) return;
    if (*(void **)((uint8_t *)self + 0x38) == NULL) return;

    TransformAccess ta;
    g_fn_get_ta(self, &ta);
    uint8_t *h = ta.hierarchy;
    int32_t idx = ta.index;
    uint64_t dirtyBit = 1ULL << (*g_dirtyBitIdx & 63u);

    const int32_t *parents = *(const int32_t **)(h + 0x20);
    const uint64_t *cf = *(const uint64_t **)(h + 0x48);

    while (parents[idx] >= 0) {
        int32_t p = parents[idx];
        if ((cf[p] & dirtyBit) == 0) break;
        idx = p;
    }

    /* Fast O(1) exit when self and all ancestors are clean (skips scanning clean subtrees!) */
    if ((cf[idx] & dirtyBit) == 0) {
        return;
    }

    orig_upd_dirty(self, sendMsg);
}

static int install_upd_dirty_hook(uint8_t *fn) {
    /* Verify exact Unity 2019.4 UpdateIfTransformDispatchIsDirty prologue & RIP operands:
     * +0x00: 40 55 41 56 48 83 ec 48    push rbp; push r14; sub rsp, 0x48
     * +0x08: 83 3d <rel32> 01           cmp dword ptr [rip+rel32], 1
     * +0x0f: 44 0f b6 f2                movzx r14d, dl
     * +0x13: 48 8b e9                   mov rbp, rcx
     * +0x16: 0f 8f <rel32>              jg end
     * +0x1c: 48 83 79 38 00             cmp qword ptr [rcx+0x38], 0
     * +0x36: e8 <rel32>                 call GetTransformAccess
     * +0x4a: 8b 0d <rel32>              mov ecx, [rip+dirtyBitIdx]
     */
    static const uint8_t s0[10] = { 0x40, 0x55, 0x41, 0x56, 0x48, 0x83, 0xec, 0x48, 0x83, 0x3d };
    static const uint8_t s1[9]  = { 0x44, 0x0f, 0xb6, 0xf2, 0x48, 0x8b, 0xe9, 0x0f, 0x8f };
    static const uint8_t s2[5]  = { 0x48, 0x83, 0x79, 0x38, 0x00 };
    if (memcmp(fn, s0, 10) != 0 || fn[0x0e] != 0x01 ||
        memcmp(fn + 0x0f, s1, 9) != 0 ||
        memcmp(fn + 0x1c, s2, 5) != 0 ||
        fn[0x36] != 0xe8 || fn[0x4a] != 0x8b || fn[0x4b] != 0x0d) {
        return 0;
    }

    g_reentrancy  = (int32_t *)(fn + 0x0f + read_i32(fn + 0x0a));
    g_fn_get_ta   = (pfn_get_ta_t)(fn + 0x3b + read_i32(fn + 0x37));
    g_dirtyBitIdx = (uint32_t *)(fn + 0x50 + read_i32(fn + 0x4c));

    /* Custom RIP-independent trampoline: skips `cmp [rip+...], 1; jg end` (already checked in hook!) */
    uint8_t *tramp = alloc_tramp(32);
    if (!tramp) return 0;
    static const uint8_t tcode[15] = {
        0x40, 0x55,                   /* push rbp */
        0x41, 0x56,                   /* push r14 */
        0x48, 0x83, 0xec, 0x48,       /* sub rsp, 0x48 */
        0x44, 0x0f, 0xb6, 0xf2,       /* movzx r14d, dl */
        0x48, 0x8b, 0xe9              /* mov rbp, rcx */
    };
    memcpy(tramp, tcode, 15);
    write_abs_jmp(tramp + 15, fn + 0x1c);
    orig_upd_dirty = (pfn_upd_dirty_t)tramp;

    DWORD oldp = 0;
    if (!VirtualProtect(fn, 15, PAGE_EXECUTE_READWRITE, &oldp)) return 0;
    write_abs_jmp(fn, (void *)hook_UpdateIfTransformDispatchIsDirty);
    fn[14] = 0x90;
    VirtualProtect(fn, 15, oldp, &oldp);
    FlushInstructionCache(GetCurrentProcess(), fn, 15);
    FlushInstructionCache(GetCurrentProcess(), tramp, 29);
    return 1;
}

/* ---------------- [S1A] RectTransform No-Op Setters ---------------- */
typedef void (*rt_setter_t)(void *self, const uint64_t *val);
static rt_setter_t orig_set_sizeDelta = NULL;
static rt_setter_t orig_set_anchorMin = NULL;
static rt_setter_t orig_set_anchorMax = NULL;
static rt_setter_t orig_set_pivot = NULL;
static rt_setter_t orig_set_anchoredPos = NULL;
static uint32_t off_sizeDelta = 0, off_anchorMin = 0, off_anchorMax = 0, off_pivot = 0, off_anchoredPos = 0;

static void hook_set_sizeDelta(void *self, const uint64_t *val) {
    if (self && val) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && *(const uint64_t *)(nat + off_sizeDelta) == *val) return;
    }
    orig_set_sizeDelta(self, val);
}
static void hook_set_anchorMin(void *self, const uint64_t *val) {
    if (self && val) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && *(const uint64_t *)(nat + off_anchorMin) == *val) return;
    }
    orig_set_anchorMin(self, val);
}
static void hook_set_anchorMax(void *self, const uint64_t *val) {
    if (self && val) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && *(const uint64_t *)(nat + off_anchorMax) == *val) return;
    }
    orig_set_anchorMax(self, val);
}
static void hook_set_pivot(void *self, const uint64_t *val) {
    if (self && val) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && *(const uint64_t *)(nat + off_pivot) == *val) return;
    }
    orig_set_pivot(self, val);
}
static void hook_set_anchoredPos(void *self, const uint64_t *val) {
    if (self && val) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && *(const uint64_t *)(nat + off_anchoredPos) == *val) return;
    }
    orig_set_anchoredPos(self, val);
}

/* Extract field offset from `48 8d 8b <imm32>` (`lea rcx, [rbx+imm32]`) at fn+0x9f */
static uint32_t extract_rt_field_off(const uint8_t *fn) {
    if (fn[0x9f] == 0x48 && fn[0xa0] == 0x8d && fn[0xa1] == 0x8b) {
        uint32_t off = (uint32_t)read_i32(fn + 0xa2);
        if (off >= 0x80 && off <= 0x200) return off;
    }
    return 0;
}

/* ---------------- [S2A] Material::SetFloatImpl No-Op Fastpath + L1d Cache ---------------- */
typedef void (*mat_setfloat_t)(void *self, int nameId, float val);
static mat_setfloat_t orig_mat_setFloat = NULL;

typedef struct {
    uint8_t *nat;
    uint8_t *head;
    uint8_t *node;
    int32_t instId;
    int32_t nameId;
} MatFloatCacheEntry;

static MatFloatCacheEntry g_mf_cache[256];

static void hook_mat_setFloat(void *self, int nameId, float val) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && *(uint8_t *)(nat + 0xb1) != 0) {
            uint8_t *smd = *(uint8_t **)(nat + 0xb8);
            if (smd && (*(uint8_t *)(smd + 0xfc) & 1) != 0 &&
                *(void **)(smd + 0x10) != NULL && *(int32_t *)(smd + 0x0c) == 1) {
                uint8_t *head = *(uint8_t **)(nat + 0x58);
                if (head) {
                    int32_t instId = *(int32_t *)(nat + 0x08);
                    uint32_t slot = (uint32_t)((((uintptr_t)nat >> 5) ^ (uint32_t)nameId) & 255u);
                    MatFloatCacheEntry *c = &g_mf_cache[slot];
                    uint8_t *res = NULL;
                    if (c->nat == nat && c->instId == instId && c->head == head && c->nameId == nameId) {
                        res = c->node;
                    } else {
                        uint8_t *node = *(uint8_t **)(head + 0x08);
                        uint8_t *best = head;
                        while (node && *(uint8_t *)(node + 0x19) == 0) {
                            if (*(int *)(node + 0x1c) < nameId) {
                                node = *(uint8_t **)(node + 0x10);
                            } else {
                                best = node;
                                node = *(uint8_t **)(node + 0x00);
                            }
                        }
                        if (best != head && *(int *)(best + 0x1c) == nameId) {
                            res = best;
                            c->nat = nat;
                            c->head = head;
                            c->node = best;
                            c->instId = instId;
                            c->nameId = nameId;
                        }
                    }
                    if (res) {
                        uint32_t vbits;
                        memcpy(&vbits, &val, 4);
                        if (*(uint32_t *)(res + 0x20) == vbits) {
                            return;
                        }
                    }
                }
            }
        }
    }
    orig_mat_setFloat(self, nameId, val);
}

/* ---------------- [S3C] Core Unity ICall Fastpaths ---------------- */
typedef void *(*pfn_ptr_ptr_t)(void *self);
typedef uint8_t (*pfn_u8_ptr_t)(void *self);
typedef void *(*pfn_vec3_get_t)(void *nat, float *out4);
typedef void (*pfn_vec3_set_t)(void *nat, const float *in3);
typedef void (*pfn_icall_vec3_t)(void *self, float *vec3);
typedef void (*pfn_icall_cvec3_t)(void *self, const float *vec3);
typedef void *(*pfn_str_new_len_t)(const char *str, uint32_t len);

static pfn_ptr_ptr_t orig_get_transform = NULL;
static pfn_ptr_ptr_t orig_go_get_transform = NULL;
static pfn_ptr_ptr_t orig_get_gameObject = NULL;
static pfn_ptr_ptr_t orig_renderer_getMat = NULL;
static pfn_ptr_ptr_t g_fn_native_renderer_getMat = NULL;
static pfn_ptr_ptr_t orig_object_getName = NULL;
static pfn_str_new_len_t g_fn_il2cpp_str_new_len = NULL;
static pfn_u8_ptr_t orig_go_activeSelf = NULL;
static pfn_u8_ptr_t orig_go_activeInHier = NULL;
static pfn_u8_ptr_t g_fn_native_go_activeInHier = NULL;
static pfn_u8_ptr_t orig_behav_active = NULL;
static uint32_t off_go_activeSelf = 0;
static uint32_t off_behav_active = 0;
static pfn_icall_vec3_t orig_tf_get_localPos = NULL;
static pfn_icall_vec3_t orig_tf_get_pos = NULL;
static pfn_vec3_get_t g_fn_native_tf_get_localPos = NULL;
static pfn_vec3_get_t g_fn_native_tf_get_pos = NULL;
static pfn_icall_cvec3_t orig_tf_set_localPos = NULL;
static pfn_icall_cvec3_t orig_tf_set_pos = NULL;
static pfn_vec3_set_t g_fn_native_tf_set_localPos = NULL;
static pfn_vec3_set_t g_fn_native_tf_set_pos = NULL;

static void *hook_get_transform(void *self) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            uint8_t *go = *(uint8_t **)(nat + 0x30);
            if (go) {
                uint8_t *comps = *(uint8_t **)(go + 0x30);
                if (comps) {
                    uint8_t *tf = *(uint8_t **)(comps + 0x08);
                    if (tf && *(uint32_t *)(tf + 0x20) == 2) {
                        void *w = *(void **)(tf + 0x28);
                        if (w) return w;
                    }
                }
            }
        }
    }
    return orig_get_transform(self);
}

static void *hook_go_get_transform(void *self) {
    if (self) {
        uint8_t *go = *(uint8_t **)((uint8_t *)self + 0x10);
        if (go) {
            uint8_t *comps = *(uint8_t **)(go + 0x30);
            if (comps) {
                uint8_t *tf = *(uint8_t **)(comps + 0x08);
                if (tf && *(uint32_t *)(tf + 0x20) == 2) {
                    void *w = *(void **)(tf + 0x28);
                    if (w) return w;
                }
            }
        }
    }
    return orig_go_get_transform(self);
}

static void *hook_get_gameObject(void *self) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            uint8_t *go = *(uint8_t **)(nat + 0x30);
            if (go && *(uint32_t *)(go + 0x20) == 2) {
                void *w = *(void **)(go + 0x28);
                if (w) return w;
            }
        }
    }
    return orig_get_gameObject(self);
}

static void *hook_renderer_getMat(void *self) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            uint8_t *mat = (uint8_t *)g_fn_native_renderer_getMat(nat);
            if (!mat) return NULL;
            if (*(uint32_t *)(mat + 0x20) == 2) {
                void *w = *(void **)(mat + 0x28);
                if (w) return w;
            }
        }
    }
    return orig_renderer_getMat(self);
}

static void *hook_object_getName(void *self) {
    if (self && g_fn_il2cpp_str_new_len) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            typedef const char *(*pfn_vgetname_t)(void *);
            pfn_vgetname_t vfn = ((pfn_vgetname_t *)(*(void ***)nat))[9]; /* vtable +0x48 */
            const char *s = vfn(nat);
            if (s) {
                return g_fn_il2cpp_str_new_len(s, (uint32_t)strlen(s));
            }
        }
    }
    return orig_object_getName(self);
}

static uint8_t hook_go_activeSelf(void *self) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) return *(uint8_t *)(nat + off_go_activeSelf);
    }
    return orig_go_activeSelf(self);
}

static uint8_t hook_go_activeInHier(void *self) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) return g_fn_native_go_activeInHier(nat);
    }
    return orig_go_activeInHier(self);
}

static uint8_t hook_behav_active(void *self) {
    if (self) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) return (*(uint8_t *)(nat + off_behav_active) != 0) ? 1 : 0;
    }
    return orig_behav_active(self);
}

static void hook_tf_get_localPos(void *self, float *out) {
    if (self && out) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            float tmp[4];
            float *r = (float *)g_fn_native_tf_get_localPos(nat, tmp);
            out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
            return;
        }
    }
    orig_tf_get_localPos(self, out);
}

static void hook_tf_get_pos(void *self, float *out) {
    if (self && out) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            float tmp[4];
            float *r = (float *)g_fn_native_tf_get_pos(nat, tmp);
            out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
            return;
        }
    }
    orig_tf_get_pos(self, out);
}

static void hook_tf_set_localPos(void *self, const float *in) {
    if (self && in) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            if (g_opt_tf_noop && g_fn_native_tf_get_localPos) {
                float cur[4];
                float *r = (float *)g_fn_native_tf_get_localPos(nat, cur);
                if (memcmp(r, in, 12) == 0) return;
            }
            g_fn_native_tf_set_localPos(nat, in);
            return;
        }
    }
    orig_tf_set_localPos(self, in);
}

static void hook_tf_set_pos(void *self, const float *in) {
    if (self && in) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat) {
            if (g_opt_tf_noop && g_fn_native_tf_get_pos) {
                float cur[4];
                float *r = (float *)g_fn_native_tf_get_pos(nat, cur);
                if (memcmp(r, in, 12) == 0) return;
            }
            g_fn_native_tf_set_pos(nat, in);
            return;
        }
    }
    orig_tf_set_pos(self, in);
}

/* ---------------- [F4-S2A] GameObject::SetActive & Shader::PropertyToID ---------------- */
typedef void (*pfn_go_setactive_t)(void *self, uint8_t val);
static pfn_go_setactive_t orig_go_setActive = NULL;
static void hook_go_setActive(void *self, uint8_t val) {
    if (self && off_go_activeSelf) {
        uint8_t *nat = *(uint8_t **)((uint8_t *)self + 0x10);
        if (nat && ((*(uint8_t *)(nat + off_go_activeSelf) != 0) == (val != 0))) {
            return;
        }
    }
    orig_go_setActive(self, val);
}

typedef int32_t (*pfn_shader_prop_t)(void *il2cpp_str);
static pfn_shader_prop_t orig_shader_propToId = NULL;
typedef struct {
    uint32_t hash;
    int32_t len;
    int32_t propId;
    uint16_t chars[32];
} ShaderPropCacheEntry;
static ShaderPropCacheEntry g_sp_cache[256];

static int32_t hook_shader_propToId(void *il2cpp_str) {
    if (il2cpp_str) {
        int32_t len = *(const int32_t *)((const uint8_t *)il2cpp_str + 0x10);
        if (len > 0 && len <= 32) {
            const uint16_t *ch = (const uint16_t *)((const uint8_t *)il2cpp_str + 0x14);
            uint32_t h = 2166136261u;
            for (int32_t i = 0; i < len; i++) {
                h ^= ch[i];
                h *= 16777619u;
            }
            if (h == 0) h = 1;
            ShaderPropCacheEntry *e = &g_sp_cache[h & 255u];
            if (e->hash == h && e->len == len && memcmp(e->chars, ch, (size_t)len * 2) == 0) {
                return e->propId;
            }
            int32_t id = orig_shader_propToId(il2cpp_str);
            e->hash = h;
            e->len = len;
            e->propId = id;
            memcpy(e->chars, ch, (size_t)len * 2);
            return id;
        }
    }
    return orig_shader_propToId(il2cpp_str);
}

/* ---------------- [S3A] Universal Boehm GC Write-Barrier Scan & Patch ---------------- */
static void patch_boehm_gc_barrier(HMODULE hGA) {
    uint8_t *base = (uint8_t *)hGA;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    static const uint8_t orig_sig[21] = {
        0x0f, 0x0d, 0x0a,
        0x48, 0x8b, 0x02,
        0x48, 0x8b, 0xc8,
        0x4c, 0x0f, 0xab, 0xc1,
        0xf0, 0x48, 0x0f, 0xb1, 0x0a,
        0x75, 0xef,
        0xc3
    };
    static const uint8_t fast_code[21] = {
        0x48, 0x8b, 0x02,             /* mov rax, [rdx] */
        0x48, 0x8b, 0xc8,             /* mov rcx, rax */
        0x4c, 0x0f, 0xab, 0xc1,       /* bts rcx, r8 (CF = old dirty bit) */
        0x72, 0x07,                   /* jc +7 -> ret (skip ARMv8.0 LL/SC!) */
        0xf0, 0x48, 0x0f, 0xb1, 0x0a, /* lock cmpxchg [rdx], rcx */
        0x75, 0xed,                   /* jne -19 -> mov rax, [rdx] */
        0xc3,                         /* ret */
        0x90                          /* nop */
    };

    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t *start = base + sec->VirtualAddress;
        size_t len = sec->Misc.VirtualSize;
        if (len < sizeof(orig_sig)) continue;
        for (size_t off = 0; off <= len - sizeof(orig_sig); off++) {
            if (start[off] == 0x0f && memcmp(start + off, orig_sig, sizeof(orig_sig)) == 0) {
                uint8_t *p = start + off;
                DWORD oldp = 0;
                if (VirtualProtect(p, sizeof(fast_code), PAGE_EXECUTE_READWRITE, &oldp)) {
                    memcpy(p, fast_code, sizeof(fast_code));
                    VirtualProtect(p, sizeof(fast_code), oldp, &oldp);
                    FlushInstructionCache(GetCurrentProcess(), p, sizeof(fast_code));
                    char msg[128];
                    snprintf(msg, sizeof(msg), "[duo_unity_opt] S3A patched Boehm GC_write_barrier at GA+0x%zx", (size_t)(p - base));
                    log_msg(msg);
                }
                return;
            }
        }
    }
}

/* ---------------- [S3B] Universal Unity ICall Stack/NULL Write-Barrier Stub ---------------- */
static void *build_icall_wb_stub(void *orig_wb) {
    uint8_t *stub = alloc_tramp(40);
    if (!stub) return orig_wb;
    static const uint8_t code[30] = {
        0x4c, 0x89, 0x02,                   /* 0:  mov [rdx], r8 */
        0x4d, 0x85, 0xc0,                   /* 3:  test r8, r8 */
        0x74, 0x14,                         /* 6:  je 28 (ret) */
        0x48, 0x89, 0xd0,                   /* 8:  mov rax, rdx */
        0x48, 0x29, 0xe0,                   /* 11: sub rax, rsp */
        0x48, 0x3d, 0x00, 0x40, 0x00, 0x00, /* 14: cmp rax, 0x4000 */
        0x72, 0x06,                         /* 20: jb 28 (ret) */
        0xff, 0x25, 0x02, 0x00, 0x00, 0x00, /* 22: jmp qword ptr [rip+2] -> 30 */
        0xc3, 0x90                          /* 28: ret; nop */
    };
    memcpy(stub, code, sizeof(code));
    uint64_t addr = (uint64_t)(uintptr_t)orig_wb;
    memcpy(stub + 30, &addr, 8);
    FlushInstructionCache(GetCurrentProcess(), stub, 38);
    log_msg("[duo_unity_opt] S3B installed Unity ICall stack/NULL wbarrier stub");
    return (void *)stub;
}

/* ---------------- Synchronous il2cpp_add_internal_call Interception ---------------- */
typedef void (*pfn_add_icall_t)(const char *name, void *method);

static HMODULE g_hGA = NULL;
static pfn_add_icall_t g_real_add_icall = NULL;

static void hook_il2cpp_add_internal_call(const char *name, void *method) {
    if (!name || !method) {
        g_real_add_icall(name, method);
        return;
    }

    uint8_t *p = (uint8_t *)method;
    static const uint8_t rt_sig[14] = {
        0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xec, 0x40, 0x48, 0x8b, 0xf2, 0x48, 0x8b, 0xf9
    };

    if (strncmp(name, "UnityEngine.RectTransform::set_", 31) == 0) {
        const char *m = name + 31;
        if (strcmp(m, "sizeDelta_Injected") == 0) {
            if (g_opt_rect_dirty && memcmp(p, rt_sig, 14) == 0 && p[0x94] == 0xe8) {
                uint8_t *p_upd = p + 0x99 + read_i32(p + 0x95);
                if (install_upd_dirty_hook(p_upd)) {
                    log_msg("[duo_unity_opt] S1B installed UpdateIfTransformDispatchIsDirty O(1) fastpath");
                }
            }
            if (g_opt_rect_set && memcmp(p, rt_sig, 14) == 0 && (off_sizeDelta = extract_rt_field_off(p)) != 0) {
                orig_set_sizeDelta = (rt_setter_t)method;
                log_msg("[duo_unity_opt] S1A hooked RectTransform::set_sizeDelta_Injected");
                g_real_add_icall(name, (void *)hook_set_sizeDelta);
                return;
            }
        } else if (g_opt_rect_set && memcmp(p, rt_sig, 14) == 0) {
            if (strcmp(m, "anchorMin_Injected") == 0 && (off_anchorMin = extract_rt_field_off(p)) != 0) {
                orig_set_anchorMin = (rt_setter_t)method;
                g_real_add_icall(name, (void *)hook_set_anchorMin);
                return;
            } else if (strcmp(m, "anchorMax_Injected") == 0 && (off_anchorMax = extract_rt_field_off(p)) != 0) {
                orig_set_anchorMax = (rt_setter_t)method;
                g_real_add_icall(name, (void *)hook_set_anchorMax);
                return;
            } else if (strcmp(m, "pivot_Injected") == 0 && (off_pivot = extract_rt_field_off(p)) != 0) {
                orig_set_pivot = (rt_setter_t)method;
                g_real_add_icall(name, (void *)hook_set_pivot);
                return;
            } else if (strcmp(m, "anchoredPosition_Injected") == 0 && (off_anchoredPos = extract_rt_field_off(p)) != 0) {
                orig_set_anchoredPos = (rt_setter_t)method;
                g_real_add_icall(name, (void *)hook_set_anchoredPos);
                return;
            }
        }
    } else if (g_opt_mat_float && strcmp(name, "UnityEngine.Material::SetFloatImpl") == 0) {
        static const uint8_t mf_sig[15] = {
            0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x50
        };
        if (memcmp(p, mf_sig, 15) == 0) {
            orig_mat_setFloat = (mat_setfloat_t)method;
            log_msg("[duo_unity_opt] S2A hooked Material::SetFloatImpl");
            g_real_add_icall(name, (void *)hook_mat_setFloat);
            return;
        }
    } else if (g_opt_icall_fast) {
        if (strcmp(name, "UnityEngine.Component::get_transform") == 0 &&
            p[0x90] == 0x48 && p[0x91] == 0x8b && p[0x92] == 0x58 && p[0x93] == 0x30 &&
            p[0xe7] == 0x48 && p[0xe8] == 0x8b && p[0xe9] == 0x43 && p[0xea] == 0x30 &&
            p[0xef] == 0x83 && p[0xf0] == 0x7e && p[0xf1] == 0x20 && p[0xf2] == 0x02) {
            orig_get_transform = (pfn_ptr_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked Component::get_transform");
            g_real_add_icall(name, (void *)hook_get_transform);
            return;
        } else if (strcmp(name, "UnityEngine.Component::get_gameObject") == 0 &&
                   p[0x98] == 0x48 && p[0x99] == 0x8b && p[0x9a] == 0x50 && p[0x9b] == 0x30) {
            orig_get_gameObject = (pfn_ptr_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked Component::get_gameObject");
            g_real_add_icall(name, (void *)hook_get_gameObject);
            return;
        } else if (strcmp(name, "UnityEngine.Renderer::GetMaterial") == 0 && p[0x8c] == 0xe8) {
            g_fn_native_renderer_getMat = (pfn_ptr_ptr_t)(p + 0x91 + read_i32(p + 0x8d));
            orig_renderer_getMat = (pfn_ptr_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked Renderer::GetMaterial");
            g_real_add_icall(name, (void *)hook_renderer_getMat);
            return;
        } else if (strcmp(name, "UnityEngine.Object::GetName") == 0 &&
                   g_fn_il2cpp_str_new_len &&
                   p[0x7f] == 0xff && p[0x80] == 0x52 && p[0x81] == 0x48) {
            orig_object_getName = (pfn_ptr_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked Object::GetName");
            g_real_add_icall(name, (void *)hook_object_getName);
            return;
        } else if (strcmp(name, "UnityEngine.GameObject::get_activeSelf") == 0 &&
                   p[0x88] == 0x0f && p[0x89] == 0xb6 && p[0x8a] == 0x43) {
            off_go_activeSelf = p[0x8b];
            orig_go_activeSelf = (pfn_u8_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked GameObject::get_activeSelf");
            g_real_add_icall(name, (void *)hook_go_activeSelf);
            return;
        } else if (strcmp(name, "UnityEngine.GameObject::get_activeInHierarchy") == 0 &&
                   p[0x8b] == 0xe8) {
            g_fn_native_go_activeInHier = (pfn_u8_ptr_t)(p + 0x90 + read_i32(p + 0x8c));
            orig_go_activeInHier = (pfn_u8_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked GameObject::get_activeInHierarchy");
            g_real_add_icall(name, (void *)hook_go_activeInHier);
            return;
        } else if (strcmp(name, "UnityEngine.GameObject::get_transform") == 0 &&
                   p[0x90] == 0x48 && p[0x91] == 0x8b && p[0x92] == 0x40 && p[0x93] == 0x30 &&
                   p[0x99] == 0x48 && p[0x9a] == 0x8b && p[0x9b] == 0x78 && p[0x9c] == 0x08 &&
                   p[0x9d] == 0x83 && p[0x9e] == 0x7f && p[0x9f] == 0x20 && p[0xa0] == 0x02) {
            orig_go_get_transform = (pfn_ptr_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked GameObject::get_transform");
            g_real_add_icall(name, (void *)hook_go_get_transform);
            return;
        } else if (strcmp(name, "UnityEngine.Behaviour::get_isActiveAndEnabled") == 0 &&
                   p[0x88] == 0x80 && p[0x89] == 0x7b && p[0x8b] == 0x00) {
            off_behav_active = p[0x8a];
            orig_behav_active = (pfn_u8_ptr_t)method;
            log_msg("[duo_unity_opt] S3C hooked Behaviour::get_isActiveAndEnabled");
            g_real_add_icall(name, (void *)hook_behav_active);
            return;
        } else if (strcmp(name, "UnityEngine.Transform::get_localPosition_Injected") == 0 &&
                   p[0x91] == 0xe8 && p[0x96] == 0xf2 && p[0x97] == 0x0f && p[0x98] == 0x10 && p[0x99] == 0x00) {
            g_fn_native_tf_get_localPos = (pfn_vec3_get_t)(p + 0x96 + read_i32(p + 0x92));
            orig_tf_get_localPos = (pfn_icall_vec3_t)method;
            log_msg("[duo_unity_opt] S3C hooked Transform::get_localPosition_Injected");
            g_real_add_icall(name, (void *)hook_tf_get_localPos);
            return;
        } else if (strcmp(name, "UnityEngine.Transform::get_position_Injected") == 0 &&
                   p[0x91] == 0xe8 && p[0x96] == 0xf2 && p[0x97] == 0x0f && p[0x98] == 0x10 && p[0x99] == 0x00) {
            g_fn_native_tf_get_pos = (pfn_vec3_get_t)(p + 0x96 + read_i32(p + 0x92));
            orig_tf_get_pos = (pfn_icall_vec3_t)method;
            log_msg("[duo_unity_opt] S3C hooked Transform::get_position_Injected");
            g_real_add_icall(name, (void *)hook_tf_get_pos);
            return;
        } else if (strcmp(name, "UnityEngine.Transform::set_localPosition_Injected") == 0 &&
                   p[0x8f] == 0xe8) {
            g_fn_native_tf_set_localPos = (pfn_vec3_set_t)(p + 0x94 + read_i32(p + 0x90));
            orig_tf_set_localPos = (pfn_icall_cvec3_t)method;
            log_msg("[duo_unity_opt] S3C hooked Transform::set_localPosition_Injected");
            g_real_add_icall(name, (void *)hook_tf_set_localPos);
            return;
        } else if (strcmp(name, "UnityEngine.Transform::set_position_Injected") == 0 &&
                   p[0x8f] == 0xe8) {
            g_fn_native_tf_set_pos = (pfn_vec3_set_t)(p + 0x94 + read_i32(p + 0x90));
            orig_tf_set_pos = (pfn_icall_cvec3_t)method;
            log_msg("[duo_unity_opt] S3C hooked Transform::set_position_Injected");
            g_real_add_icall(name, (void *)hook_tf_set_pos);
            return;
        } else if (g_opt_go_active && strcmp(name, "UnityEngine.GameObject::SetActive") == 0) {
            orig_go_setActive = (pfn_go_setactive_t)method;
            log_msg("[duo_unity_opt] F4-S2A hooked GameObject::SetActive no-op guard");
            g_real_add_icall(name, (void *)hook_go_setActive);
            return;
        } else if (g_opt_shader_id && strcmp(name, "UnityEngine.Shader::PropertyToID") == 0) {
            orig_shader_propToId = (pfn_shader_prop_t)method;
            log_msg("[duo_unity_opt] F4-S2A hooked Shader::PropertyToID L1d cache");
            g_real_add_icall(name, (void *)hook_shader_propToId);
            return;
        }
    }

    g_real_add_icall(name, method);
}

/* ---------------- [F4-S1A-IAT] Pure x86_64 RDTSC QPC Fastpath ---------------- */
typedef BOOL (WINAPI *pfn_QPC_t)(LARGE_INTEGER *);
static pfn_QPC_t g_real_QPC = NULL;
static uint64_t g_qpc_mul = 0;
static int64_t g_qpc_offset = 0;
static int g_qpc_ready = 0;

static inline uint64_t read_rdtsc(void) {
    uint32_t lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static void calibrate_rdtsc_qpc(void) {
    if (!g_real_QPC) return;
    LARGE_INTEGER freq, q0, q1;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return;

    uint64_t t0 = read_rdtsc();
    g_real_QPC(&q0);
    Sleep(15);
    uint64_t t1 = read_rdtsc();
    g_real_QPC(&q1);

    int64_t dq = q1.QuadPart - q0.QuadPart;
    uint64_t dt = t1 - t0;
    if (dq <= 0 || dt == 0) return;

    double meas_hz = (double)dt * (double)freq.QuadPart / (double)dq;
    static const uint64_t bases[3] = { 19200000ULL, 24000000ULL, 25000000ULL };
    uint64_t exact_hz = 0;
    for (int b = 0; b < 3 && !exact_hz; b++) {
        for (int s = 0; s <= 10; s++) {
            uint64_t cand = bases[b] << s;
            double rel = (meas_hz - (double)cand) / (double)cand;
            if (rel < 0) rel = -rel;
            if (rel < 0.025) {
                exact_hz = cand;
                break;
            }
        }
    }
    if (!exact_hz || exact_hz <= (uint64_t)freq.QuadPart) return;

    g_qpc_mul = (uint64_t)((((unsigned __int128)(uint64_t)freq.QuadPart << 64) + (exact_hz >> 1)) / exact_hz);
    uint64_t ta = read_rdtsc();
    g_real_QPC(&q1);
    uint64_t tb = read_rdtsc();
    uint64_t tmid = ta + ((tb - ta) >> 1);
    int64_t scaled = (int64_t)(((unsigned __int128)tmid * g_qpc_mul) >> 64);
    g_qpc_offset = q1.QuadPart - scaled;
    g_qpc_ready = 1;

    char msg[160];
    snprintf(msg, sizeof(msg), "[duo_unity_opt] F4-S1A-IAT armed RDTSC QPC: exact_hz=%llu qpc_freq=%lld",
             (unsigned long long)exact_hz, (long long)freq.QuadPart);
    log_msg(msg);
}

static BOOL WINAPI hook_QueryPerformanceCounter(LARGE_INTEGER *lpPerformanceCount) {
    if (__builtin_expect(g_qpc_ready && lpPerformanceCount != NULL, 1)) {
        uint64_t t = read_rdtsc();
        lpPerformanceCount->QuadPart = g_qpc_offset + (int64_t)(((unsigned __int128)t * g_qpc_mul) >> 64);
        return TRUE;
    }
    return g_real_QPC(lpPerformanceCount);
}

/* ---------------- Synchronous UnityPlayer.dll IAT Hook on GetProcAddress ---------------- */
typedef FARPROC (WINAPI *pfn_GetProcAddress_t)(HMODULE, LPCSTR);
static pfn_GetProcAddress_t g_real_GetProcAddress = NULL;
static int g_gc_patched = 0;

static FARPROC WINAPI hook_GetProcAddress(HMODULE hMod, LPCSTR lpProcName) {
    FARPROC res = g_real_GetProcAddress(hMod, lpProcName);
    if (!res || !lpProcName || ((uintptr_t)lpProcName >> 16) == 0) {
        return res;
    }

    if (strcmp(lpProcName, "il2cpp_gc_wbarrier_set_field") == 0) {
        g_hGA = hMod;
        if (g_opt_gc_barrier && !g_gc_patched) {
            g_gc_patched = 1;
            patch_boehm_gc_barrier(hMod);
        }
        if (g_opt_icall_wb) {
            return (FARPROC)build_icall_wb_stub((void *)res);
        }
    } else if (strcmp(lpProcName, "il2cpp_add_internal_call") == 0) {
        g_hGA = hMod;
        if (g_opt_gc_barrier && !g_gc_patched) {
            g_gc_patched = 1;
            patch_boehm_gc_barrier(hMod);
        }
        if (!g_fn_il2cpp_str_new_len) {
            g_fn_il2cpp_str_new_len = (pfn_str_new_len_t)g_real_GetProcAddress(hMod, "il2cpp_string_new_len");
        }
        g_real_add_icall = (pfn_add_icall_t)res;
        return (FARPROC)hook_il2cpp_add_internal_call;
    }
    return res;
}

static int hook_module_iat_getprocaddress(HMODULE hMod) {
    if (!hMod) return 0;
    uint8_t *base = (uint8_t *)hMod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;

    IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress || !dir->Size) return 0;

    IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress);
    for (; imp->Name != 0; imp++) {
        const char *dll = (const char *)(base + imp->Name);
        if (_stricmp(dll, "KERNEL32.dll") != 0) continue;

        IMAGE_THUNK_DATA64 *orig = (IMAGE_THUNK_DATA64 *)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA64 *iat  = (IMAGE_THUNK_DATA64 *)(base + imp->FirstThunk);
        for (; orig->u1.AddressOfData != 0; orig++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL64(orig->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + orig->u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, "GetProcAddress") == 0) {
                DWORD oldp = 0;
                if (VirtualProtect(&iat->u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &oldp)) {
                    g_real_GetProcAddress = (pfn_GetProcAddress_t)(uintptr_t)iat->u1.Function;
                    iat->u1.Function = (ULONGLONG)(uintptr_t)hook_GetProcAddress;
                    VirtualProtect(&iat->u1.Function, sizeof(ULONGLONG), oldp, &oldp);
                }
            } else if (g_opt_qpc && strcmp((const char *)ibn->Name, "QueryPerformanceCounter") == 0) {
                DWORD oldp = 0;
                if (VirtualProtect(&iat->u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &oldp)) {
                    g_real_QPC = (pfn_QPC_t)(uintptr_t)iat->u1.Function;
                    calibrate_rdtsc_qpc();
                    if (g_qpc_ready) {
                        iat->u1.Function = (ULONGLONG)(uintptr_t)hook_QueryPerformanceCounter;
                    }
                    VirtualProtect(&iat->u1.Function, sizeof(ULONGLONG), oldp, &oldp);
                }
            }
        }
    }
    return g_real_GetProcAddress != NULL;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        if (env_on("DUO_UNITY_OPT", 1) && env_on("DUO_FF6_OPT", 1)) {
            g_log            = env_on("DUO_UNITY_OPT_LOG", 0);
            g_opt_gc_barrier = env_on("DUO_UNITY_OPT_GC_BARRIER", 1);
            g_opt_icall_wb   = env_on("DUO_UNITY_OPT_ICALL_WB", 1);
            g_opt_icall_fast = env_on("DUO_UNITY_OPT_ICALL_FAST", 1);
            g_opt_rect_set   = env_on("DUO_UNITY_OPT_RECT_SET", 1);
            g_opt_rect_dirty = env_on("DUO_UNITY_OPT_RECT_DIRTY", 1);
            g_opt_mat_float  = env_on("DUO_UNITY_OPT_MAT_FLOAT", 1);
            g_opt_qpc        = env_on("DUO_UNITY_OPT_QPC", 1);
            g_opt_tf_noop    = env_on("DUO_UNITY_OPT_TF_NOOP", 1);
            g_opt_go_active  = env_on("DUO_UNITY_OPT_GO_ACTIVE", 1);
            g_opt_shader_id  = env_on("DUO_UNITY_OPT_SHADER_ID", 1);

            HMODULE hUP = GetModuleHandleA("UnityPlayer.dll");
            if (hUP && hook_module_iat_getprocaddress(hUP)) {
                log_msg("[duo_unity_opt] Synchronous UnityPlayer.dll GetProcAddress IAT hook armed");
            }
        }
    }
    return TRUE;
}
