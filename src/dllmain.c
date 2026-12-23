/* SPDX-License-Identifier: Unlicense */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * redmatter-speed: Ultimate-ASI-Loader plugin for Red Matter (Steam, Win64)
 *
 * Red Matter's VR smooth locomotion (UVRMovementCmp::TickSmoothLocomotion at
 * RVA 0x00F1FC50) ignores UVRMovementCmp::MaxWalkSpeed (+0xb4) and instead
 * hardcodes 175.0f cm/s in four places:
 *
 *   1. RVA 0x03A3E17C (.rdata) - float 175.0f (accel, decel, cap compare, raycast)
 *   2. RVA 0x00F1FF93 (.text)  - Path A right-controller clamp immediate (175.0f)
 *   3. RVA 0x00F201FE (.text)  - Path A left-controller clamp immediate (175.0f)
 *   4. RVA 0x00F20261 (.text)  - Path B thumbstick/treadmill clamp immediate (175.0f)
 *
 * Optional reciprocal constant for obstacle-proximity slowdown:
 *   5. RVA 0x03A3E0FC (.rdata) - float 1/175.0f (0x3BBB3EE7, 0.00571429f)
 *
 * Target binary SHA-256:
 *   1398bb5618e107cf1724b0d446e760415a91250a46717651a94c4a7479ef2c68
 */

#define VANILLA_SPEED_F32       175.0f
#define VANILLA_SPEED_BITS      0x432F0000u
#define VANILLA_INV_SPEED_BITS  0x3BBB3EE7u
#define DEFAULT_SPEED_F32       350.0f
#define MIN_SPEED_F32           25.0f
#define MAX_SPEED_F32           2500.0f
#define DEFAULT_PATCH_DELAY_MS  1500u

/* RVAs relative to RedMatter.exe image base */
#define RVA_RDATA_SPEED         0x03A3E17Cu
#define RVA_RDATA_INV_SPEED     0x03A3E0FCu
#define RVA_MOVSS_PATH_A        0x00F1FDF8u
#define RVA_MOVSS_PATH_B        0x00F20233u
#define RVA_CLAMP_PATH_A_RIGHT  0x00F1FF8Du
#define RVA_CLAMP_PATH_A_LEFT   0x00F201F8u
#define RVA_CLAMP_PATH_B_STICK  0x00F2025Fu

typedef struct PluginConfig {
    float max_walk_speed;
    bool scale_obstacle_brake_range;
    DWORD patch_delay_ms;
    bool enable_log;
} PluginConfig;

static HMODULE g_self_module = NULL;
static wchar_t g_ini_path[MAX_PATH] = {0};
static wchar_t g_log_path[MAX_PATH] = {0};
static bool g_log_enabled = true;

static void log_line(const char *fmt, ...) {
    if (!g_log_enabled || g_log_path[0] == L'\0') {
        return;
    }
    HANDLE h = CreateFileW(
        g_log_path,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }

    SYSTEMTIME st;
    GetLocalTime(&st);

    char buf[1024];
    int prefix_len = snprintf(
        buf, sizeof(buf),
        "[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
        st.wYear, st.wMonth, st.wDay,
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds
    );
    if (prefix_len < 0) {
        CloseHandle(h);
        return;
    }

    va_list args;
    va_start(args, fmt);
    int msg_len = vsnprintf(
        buf + prefix_len,
        sizeof(buf) - (size_t)prefix_len - 2,
        fmt,
        args
    );
    va_end(args);

    if (msg_len < 0) {
        CloseHandle(h);
        return;
    }

    size_t total = (size_t)prefix_len + (size_t)msg_len;
    if (total > sizeof(buf) - 3) {
        total = sizeof(buf) - 3;
    }
    buf[total++] = '\r';
    buf[total++] = '\n';

    DWORD written = 0;
    WriteFile(h, buf, (DWORD)total, &written, NULL);
    CloseHandle(h);
}

static void init_paths(HMODULE mod) {
    wchar_t mod_path[MAX_PATH];
    DWORD len = GetModuleFileNameW(mod, mod_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return;
    }

    /* Strip extension to build sibling .ini and .log paths */
    wchar_t *last_slash = wcsrchr(mod_path, L'\\');
    wchar_t *last_dot = wcsrchr(mod_path, L'.');
    if (last_dot != NULL && (last_slash == NULL || last_dot > last_slash)) {
        *last_dot = L'\0';
    }

    _snwprintf(g_ini_path, MAX_PATH, L"%ls.ini", mod_path);
    g_ini_path[MAX_PATH - 1] = L'\0';

    _snwprintf(g_log_path, MAX_PATH, L"%ls.log", mod_path);
    g_log_path[MAX_PATH - 1] = L'\0';
}

static bool parse_ini_bool(const wchar_t *section, const wchar_t *key, bool fallback) {
    wchar_t val[64];
    GetPrivateProfileStringW(
        section, key,
        fallback ? L"true" : L"false",
        val, 64, g_ini_path
    );
    if (_wcsicmp(val, L"1") == 0 || _wcsicmp(val, L"true") == 0 || _wcsicmp(val, L"yes") == 0) {
        return true;
    }
    if (_wcsicmp(val, L"0") == 0 || _wcsicmp(val, L"false") == 0 || _wcsicmp(val, L"no") == 0) {
        return false;
    }
    return fallback;
}

static float parse_ini_float(const wchar_t *section, const wchar_t *key, float fallback) {
    wchar_t val[64];
    wchar_t def_buf[64];
    _snwprintf(def_buf, 64, L"%.3f", fallback);
    def_buf[63] = L'\0';

    GetPrivateProfileStringW(section, key, def_buf, val, 64, g_ini_path);
    wchar_t *endptr = NULL;
    float parsed = wcstof(val, &endptr);
    if (endptr == val || !isfinite(parsed)) {
        return fallback;
    }
    return parsed;
}

static PluginConfig load_config(void) {
    PluginConfig cfg;
    cfg.max_walk_speed = DEFAULT_SPEED_F32;
    cfg.scale_obstacle_brake_range = false;
    cfg.patch_delay_ms = DEFAULT_PATCH_DELAY_MS;
    cfg.enable_log = true;

    if (g_ini_path[0] == L'\0') {
        return cfg;
    }

    cfg.enable_log = parse_ini_bool(L"General", L"EnableLog", true);
    g_log_enabled = cfg.enable_log;

    UINT delay = GetPrivateProfileIntW(L"General", L"PatchDelayMs", DEFAULT_PATCH_DELAY_MS, g_ini_path);
    if (delay > 60000u) {
        delay = 60000u;
    }
    cfg.patch_delay_ms = (DWORD)delay;

    float speed = parse_ini_float(L"Speed", L"MaxWalkSpeed", DEFAULT_SPEED_F32);
    if (speed < MIN_SPEED_F32) {
        speed = MIN_SPEED_F32;
    } else if (speed > MAX_SPEED_F32) {
        speed = MAX_SPEED_F32;
    }
    cfg.max_walk_speed = speed;
    cfg.scale_obstacle_brake_range = parse_ini_bool(L"Speed", L"ScaleObstacleBrakeRange", false);

    return cfg;
}

static bool bytes_match(const uint8_t *addr, const uint8_t *expected, size_t len) {
    return memcmp(addr, expected, len) == 0;
}

static bool patch_u32(uint8_t *addr, uint32_t new_val, bool flush_icache) {
    DWORD old_protect = 0;
    if (!VirtualProtect(addr, sizeof(uint32_t), PAGE_EXECUTE_READWRITE, &old_protect)) {
        log_line("ERROR: VirtualProtect(RWX) failed at %p (err=%lu)", (void *)addr, GetLastError());
        return false;
    }

    memcpy(addr, &new_val, sizeof(uint32_t));

    if (flush_icache) {
        FlushInstructionCache(GetCurrentProcess(), addr, sizeof(uint32_t));
    }

    DWORD dummy = 0;
    VirtualProtect(addr, sizeof(uint32_t), old_protect, &dummy);
    return true;
}

static bool verify_target_signatures(const uint8_t *base) {
    /* Verify the two movss xmm7, [rip+disp32] instructions referencing RVA 0x03A3E17C */
    static const uint8_t sig_movss_a[8] = {0xF3, 0x0F, 0x10, 0x3D, 0x7C, 0xE3, 0xB1, 0x02};
    static const uint8_t sig_movss_b[8] = {0xF3, 0x0F, 0x10, 0x3D, 0x41, 0xDF, 0xB1, 0x02};

    /* Verify the three hardcoded 175.0f clamp instructions */
    static const uint8_t sig_clamp_a_r[10] = {0xC7, 0x83, 0xF8, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2F, 0x43};
    static const uint8_t sig_clamp_a_l[10] = {0xC7, 0x83, 0xF8, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2F, 0x43};
    static const uint8_t sig_clamp_b[6]    = {0xC7, 0x07, 0x00, 0x00, 0x2F, 0x43};

    /* Verify .rdata 175.0f and 1/175.0f */
    uint32_t rdata_speed = 0;
    uint32_t rdata_inv = 0;
    memcpy(&rdata_speed, base + RVA_RDATA_SPEED, sizeof(uint32_t));
    memcpy(&rdata_inv, base + RVA_RDATA_INV_SPEED, sizeof(uint32_t));

    if (!bytes_match(base + RVA_MOVSS_PATH_A, sig_movss_a, sizeof(sig_movss_a))) {
        log_line("ERROR: Signature mismatch at RVA 0x%08X (Path A movss)", RVA_MOVSS_PATH_A);
        return false;
    }
    if (!bytes_match(base + RVA_MOVSS_PATH_B, sig_movss_b, sizeof(sig_movss_b))) {
        log_line("ERROR: Signature mismatch at RVA 0x%08X (Path B movss)", RVA_MOVSS_PATH_B);
        return false;
    }
    if (!bytes_match(base + RVA_CLAMP_PATH_A_RIGHT, sig_clamp_a_r, sizeof(sig_clamp_a_r))) {
        log_line("ERROR: Signature mismatch at RVA 0x%08X (Path A right clamp)", RVA_CLAMP_PATH_A_RIGHT);
        return false;
    }
    if (!bytes_match(base + RVA_CLAMP_PATH_A_LEFT, sig_clamp_a_l, sizeof(sig_clamp_a_l))) {
        log_line("ERROR: Signature mismatch at RVA 0x%08X (Path A left clamp)", RVA_CLAMP_PATH_A_LEFT);
        return false;
    }
    if (!bytes_match(base + RVA_CLAMP_PATH_B_STICK, sig_clamp_b, sizeof(sig_clamp_b))) {
        log_line("ERROR: Signature mismatch at RVA 0x%08X (Path B thumbstick clamp)", RVA_CLAMP_PATH_B_STICK);
        return false;
    }
    if (rdata_speed != VANILLA_SPEED_BITS) {
        log_line("ERROR: Expected 0x%08X (175.0f) at RVA 0x%08X, found 0x%08X",
                 VANILLA_SPEED_BITS, RVA_RDATA_SPEED, rdata_speed);
        return false;
    }
    if (rdata_inv != VANILLA_INV_SPEED_BITS) {
        log_line("ERROR: Expected 0x%08X (1/175) at RVA 0x%08X, found 0x%08X",
                 VANILLA_INV_SPEED_BITS, RVA_RDATA_INV_SPEED, rdata_inv);
        return false;
    }
    return true;
}

static DWORD WINAPI patch_worker(LPVOID unused) {
    (void)unused;

    init_paths(g_self_module);
    PluginConfig cfg = load_config();

    log_line("redmatter-speed loaded (target MaxWalkSpeed=%.2f cm/s, vanilla=%.2f cm/s, ScaleObstacleBrakeRange=%s, PatchDelayMs=%lu)",
             cfg.max_walk_speed,
             VANILLA_SPEED_F32,
             cfg.scale_obstacle_brake_range ? "true" : "false",
             (unsigned long)cfg.patch_delay_ms);

    if (cfg.patch_delay_ms > 0) {
        Sleep(cfg.patch_delay_ms);
    }

    uint8_t *base = (uint8_t *)GetModuleHandleW(NULL);
    if (base == NULL) {
        log_line("ERROR: GetModuleHandleW(NULL) returned NULL");
        return 1;
    }

    log_line("Main module base: %p", (void *)base);

    if (!verify_target_signatures(base)) {
        log_line("Aborting patch: binary does not match expected RedMatter.exe layout.");
        return 1;
    }

    uint32_t new_speed_bits = 0;
    memcpy(&new_speed_bits, &cfg.max_walk_speed, sizeof(uint32_t));

    bool ok = true;
    ok &= patch_u32(base + RVA_RDATA_SPEED, new_speed_bits, false);
    ok &= patch_u32(base + RVA_CLAMP_PATH_A_RIGHT + 6, new_speed_bits, true);
    ok &= patch_u32(base + RVA_CLAMP_PATH_A_LEFT + 6, new_speed_bits, true);
    ok &= patch_u32(base + RVA_CLAMP_PATH_B_STICK + 2, new_speed_bits, true);

    if (cfg.scale_obstacle_brake_range) {
        float new_inv = 1.0f / cfg.max_walk_speed;
        uint32_t new_inv_bits = 0;
        memcpy(&new_inv_bits, &new_inv, sizeof(uint32_t));
        ok &= patch_u32(base + RVA_RDATA_INV_SPEED, new_inv_bits, false);
        log_line("Patched obstacle brake reciprocal at RVA 0x%08X to %.8f (0x%08X)",
                 RVA_RDATA_INV_SPEED, new_inv, new_inv_bits);
    }

    if (ok) {
        log_line("SUCCESS: Patched all 4 smooth locomotion speed sites to %.2f cm/s (0x%08X, %.2fx vanilla).",
                 cfg.max_walk_speed, new_speed_bits, cfg.max_walk_speed / VANILLA_SPEED_F32);
    } else {
        log_line("WARNING: One or more patch writes failed; see errors above.");
    }

    return ok ? 0 : 1;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_self_module = (HMODULE)hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        HANDLE th = CreateThread(NULL, 0, patch_worker, NULL, 0, NULL);
        if (th != NULL) {
            CloseHandle(th);
        }
    }
    return TRUE;
}
