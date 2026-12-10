/*
 * duosteam_dpapi_seal.c — Zero-secret Win64 DPAPI sealing helper for DuoSteam
 *
 * Bridges DuoSteam's authenticated SteamClient refresh token (session.vault)
 * into Valve Steam.exe's official Windows DPAPI ConnectCache credential store
 * inside the shared persistent steam-real-prefix — eliminating any second login
 * while keeping all authentication 100% within official Valve Steam flows.
 *
 * Protocol (stdin -> stdout, zero secrets on argv/env/disk):
 *   Line 1 (stdin): optional entropy UTF-8 string (e.g. Steam account_name)
 *   Line 2 (stdin): plaintext UTF-8 string (e.g. SteamClient refresh_token)
 *   Output (stdout): lowercase hex DPAPI blob (CRYPTPROTECT_UI_FORBIDDEN)
 *
 * Build (MinGW-w64):
 *   x86_64-w64-mingw32-gcc -O2 -s -Wall -Wextra \
 *       toolkit/perf/duosteam_dpapi_seal.c -lcrypt32 \
 *       -o overlay/usr/local/libexec/duosteam-dpapi-seal.exe
 */
#include <windows.h>
#include <wincrypt.h>
#include <stdio.h>
#include <string.h>

static int read_line_trimmed(char *buf, size_t cap) {
    if (!fgets(buf, (int)cap, stdin)) {
        return -1;
    }
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
    return (int)len;
}

int main(void) {
    char entropy[512];
    char secret[8192];
    int elen = read_line_trimmed(entropy, sizeof(entropy));
    int slen = read_line_trimmed(secret, sizeof(secret));
    if (elen < 0 || slen <= 0) {
        SecureZeroMemory(entropy, sizeof(entropy));
        SecureZeroMemory(secret, sizeof(secret));
        return 2;
    }

    DATA_BLOB in_blob;
    in_blob.pbData = (BYTE *)secret;
    in_blob.cbData = (DWORD)slen;

    DATA_BLOB ent_blob;
    ent_blob.pbData = (BYTE *)entropy;
    ent_blob.cbData = (DWORD)elen;

    DATA_BLOB out_blob;
    out_blob.pbData = NULL;
    out_blob.cbData = 0;

    BOOL ok = CryptProtectData(
        &in_blob,
        NULL,
        elen > 0 ? &ent_blob : NULL,
        NULL,
        NULL,
        CRYPTPROTECT_UI_FORBIDDEN,
        &out_blob
    );

    SecureZeroMemory(entropy, sizeof(entropy));
    SecureZeroMemory(secret, sizeof(secret));

    if (!ok || !out_blob.pbData || out_blob.cbData == 0) {
        fprintf(stderr, "CryptProtectData failed: %lu\n", (unsigned long)GetLastError());
        return 1;
    }

    for (DWORD i = 0; i < out_blob.cbData; ++i) {
        printf("%02x", out_blob.pbData[i]);
    }
    putchar('\n');
    fflush(stdout);

    SecureZeroMemory(out_blob.pbData, out_blob.cbData);
    LocalFree(out_blob.pbData);
    return 0;
}
