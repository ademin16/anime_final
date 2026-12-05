// UNLUCK - Cai Viet hoa game Nintendo Switch ngay tren may (Atmosphere)
// libnx console UI + curl (HTTPS) + zlib zip extraction + mbedtls sha256.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h>
#include <curl/curl.h>
#include <zlib.h>
#include <mbedtls/sha256.h>

#define CATALOG_URL "https://unluck.sinomate.com.vn/catalog.json"
#define MAX_GAMES 32
#define APP_DIR "sdmc:/switch/unluck"
#define TMP_ZIP "sdmc:/switch/unluck/tmp.zip"

// ---------------------------------------------------------------- utils

static void ensure_dir(const char *path) {
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    // strip "sdmc:" prefix handling: mkdir works on full path incl. device
    for (char *p = buf + 5; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(buf, 0777);
            *p = '/';
        }
    }
    mkdir(buf, 0777);
}

static void ensure_parent_dirs(const char *filepath) {
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", filepath);
    char *slash = strrchr(buf, '/');
    if (slash) {
        *slash = 0;
        ensure_dir(buf);
    }
}

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static void fmt_size(char *out, size_t outsz, double bytes) {
    if (bytes >= 1024.0 * 1024.0) snprintf(out, outsz, "%.1f MB", bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024.0) snprintf(out, outsz, "%.1f KB", bytes / 1024.0);
    else snprintf(out, outsz, "%.0f B", bytes);
}

// ---------------------------------------------------------------- HTTP

struct MemBuf {
    char *data;
    size_t len;
    size_t cap;
};

static size_t mem_write_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    struct MemBuf *m = (struct MemBuf *)userp;
    if (m->len + realsize + 1 > m->cap) {
        size_t ncap = (m->len + realsize + 1) * 2 + 4096;
        char *np = realloc(m->data, ncap);
        if (!np) return 0;
        m->data = np;
        m->cap = ncap;
    }
    memcpy(m->data + m->len, contents, realsize);
    m->len += realsize;
    m->data[m->len] = 0;
    return realsize;
}

static char *http_get(const char *url, long *out_code) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    struct MemBuf m = {0};
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "UNLUCK-Switch/1.0");
    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    if (out_code) *out_code = code;
    if (res != CURLE_OK) {
        free(m.data);
        return NULL;
    }
    if (!m.data) {
        m.data = strdup("");
    }
    return m.data;
}

// download to file with progress bar on console
struct DlCtx {
    FILE *fp;
    curl_off_t last_print;
};

static size_t file_write_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    return fwrite(contents, size, nmemb, ((struct DlCtx *)userp)->fp);
}

static int progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)clientp; (void)ultotal; (void)ulnow;
    static curl_off_t last = -1;
    if (dlnow == last) return 0;
    last = dlnow;
    char cur[32], tot[32];
    fmt_size(cur, sizeof(cur), (double)dlnow);
    if (dltotal > 0) {
        fmt_size(tot, sizeof(tot), (double)dltotal);
        int pct = (int)(dlnow * 100 / dltotal);
        int bars = pct / 5;
        char bar[24];
        for (int i = 0; i < 20; i++) bar[i] = i < bars ? '#' : '-';
        bar[20] = 0;
        printf("\r  [%s] %3d%%  %s / %s   ", bar, pct, cur, tot);
    } else {
        printf("\r  Da tai: %s   ", cur);
    }
    consoleUpdate(NULL);
    return 0;
}

static int http_download(const char *url, const char *outfile) {
    ensure_parent_dirs(outfile);
    FILE *fp = fopen(outfile, "wb");
    if (!fp) return -1;
    CURL *curl = curl_easy_init();
    if (!curl) { fclose(fp); return -1; }
    struct DlCtx ctx = { fp, 0 };
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L); // no total timeout for big files
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "UNLUCK-Switch/1.0");
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    fclose(fp);
    printf("\n");
    if (res != CURLE_OK || code != 200) {
        remove(outfile);
        return -2;
    }
    return 0;
}

// sha256 of a file, hex lowercase out (65 bytes incl NUL). 0 = ok.
static int sha256_file(const char *path, char out_hex[65]) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    unsigned char buf[32768];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        mbedtls_sha256_update(&ctx, buf, n);
    }
    fclose(fp);
    unsigned char digest[32];
    mbedtls_sha256_finish(&ctx, digest);
    mbedtls_sha256_free(&ctx);
    for (int i = 0; i < 32; i++) sprintf(out_hex + i * 2, "%02x", digest[i]);
    out_hex[64] = 0;
    return 0;
}

// ---------------------------------------------------------------- JSON (tiny, for our own catalog schema)

// Extract string value of "key" inside [begin,end). Returns 1 if found (value in out), 0 if null/absent.
static int json_str_in(const char *begin, const char *end, const char *key, char *out, size_t outsz) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = begin;
    size_t patlen = strlen(pat);
    while (p && p < end) {
        p = strstr(p, pat);
        if (!p || p >= end) return 0;
        const char *q = p + patlen;
        while (q < end && (*q == ' ' || *q == '\t' || *q == ':')) q++;
        if (q >= end) return 0;
        if (*q == '"') {
            q++;
            size_t i = 0;
            while (q < end && *q != '"') {
                if (*q == '\\' && q + 1 < end) q++;
                if (i + 1 < outsz) out[i++] = *q;
                q++;
            }
            out[i] = 0;
            return 1;
        }
        // null or number -> treat as absent
        return 0;
    }
    return 0;
}

// ---------------------------------------------------------------- catalog model

typedef struct {
    char id[64];
    char title[128];
    char titleId[20];
    char status[32];
    char patchUrl[512];
    char patchVersion[32];
    char sha256[80];
    int installed;
    char installedVersion[32];
} Game;

static Game games[MAX_GAMES];
static int game_count = 0;

static void marker_path(const Game *g, char *out, size_t n) {
    snprintf(out, n, "sdmc:/atmosphere/contents/%s/unluck.json", g->titleId);
}
static void manifest_path(const Game *g, char *out, size_t n) {
    snprintf(out, n, APP_DIR "/manifests/%s.txt", g->titleId);
}

static void refresh_install_state(Game *g) {
    char mp[256];
    marker_path(g, mp, sizeof(mp));
    g->installed = 0;
    g->installedVersion[0] = 0;
    FILE *fp = fopen(mp, "rb");
    if (fp) {
        char buf[1024] = {0};
        size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
        fclose(fp);
        buf[n] = 0;
        g->installed = 1;
        json_str_in(buf, buf + n, "patchVersion", g->installedVersion, sizeof(g->installedVersion));
    }
}

static int parse_catalog(const char *json) {
    game_count = 0;
    const char *p = strstr(json, "\"games\"");
    if (!p) return -1;
    // game objects contain "titleId"; use each titleId position as anchor,
    // and search backwards for the object start '{' preceding it.
    while (game_count < MAX_GAMES) {
        const char *anchor = strstr(p, "\"titleId\"");
        if (!anchor) break;
        // object start: last '{' before anchor within 600 chars
        const char *obj = anchor;
        int back = 0;
        while (obj > json && back < 700) {
            if (*obj == '{') break;
            obj--; back++;
        }
        // object end: matching next '}' after anchor (objects are flat)
        const char *objend = strchr(anchor, '}');
        if (!objend) break;
        Game *g = &games[game_count];
        memset(g, 0, sizeof(*g));
        json_str_in(obj, objend, "id", g->id, sizeof(g->id));
        json_str_in(obj, objend, "title", g->title, sizeof(g->title));
        json_str_in(obj, objend, "titleId", g->titleId, sizeof(g->titleId));
        json_str_in(obj, objend, "status", g->status, sizeof(g->status));
        json_str_in(obj, objend, "patchUrl", g->patchUrl, sizeof(g->patchUrl));
        json_str_in(obj, objend, "patchVersion", g->patchVersion, sizeof(g->patchVersion));
        json_str_in(obj, objend, "sha256", g->sha256, sizeof(g->sha256));
        if (g->titleId[0]) {
            refresh_install_state(g);
            game_count++;
        }
        p = objend;
    }
    return game_count > 0 ? 0 : -1;
}

// ---------------------------------------------------------------- zip extraction

static u16 rd16(const unsigned char *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const unsigned char *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

// inflate raw stream from src into out file. 0 = ok.
static int inflate_to_file(const unsigned char *src, size_t srclen, u32 method, FILE *out) {
    if (method == 0) {
        return fwrite(src, 1, srclen, out) == srclen ? 0 : -1;
    }
    if (method != 8) return -2;
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return -3;
    zs.next_in = (Bytef *)src;
    zs.avail_in = (uInt)srclen;
    unsigned char chunk[32768];
    int ret = Z_OK;
    while (ret == Z_OK) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        ret = inflate(&zs, 0);
        size_t have = sizeof(chunk) - zs.avail_out;
        if (have && fwrite(chunk, 1, have, out) != have) { ret = Z_ERRNO; break; }
        if (ret == Z_STREAM_END) break;
        if (ret != Z_OK && ret != Z_BUF_ERROR) break;
        if (ret == Z_BUF_ERROR && zs.avail_in == 0) break;
    }
    inflateEnd(&zs);
    return ret == Z_STREAM_END ? 0 : -4;
}

// Extract zip at zippath; only entries under prefix (e.g. "atmosphere/contents/<tid>/").
// Writes manifest lines (sdmc: paths of files created). Returns count of files, or -1 on error.
static int extract_zip(const char *zippath, const char *prefix, FILE *manifest) {
    FILE *fp = fopen(zippath, "rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long fsize = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsize <= 0 || fsize > 512L * 1024 * 1024) { fclose(fp); return -1; }
    unsigned char *data = malloc((size_t)fsize);
    if (!data) { fclose(fp); return -1; }
    if (fread(data, 1, (size_t)fsize, fp) != (size_t)fsize) { free(data); fclose(fp); return -1; }
    fclose(fp);

    // find EOCD
    long eocd = -1;
    for (long i = fsize - 22; i >= 0 && i >= fsize - 22 - 65536; i--) {
        if (rd32(data + i) == 0x06054b50) { eocd = i; break; }
    }
    if (eocd < 0) { free(data); return -1; }
    u16 total = rd16(data + eocd + 10);
    u32 cdoff = rd32(data + eocd + 16);

    size_t preflen = strlen(prefix);
    int extracted = 0;
    u32 off = cdoff;
    for (int i = 0; i < total; i++) {
        if (off + 46 > (u32)fsize || rd32(data + off) != 0x02014b50) break;
        u16 method = rd16(data + off + 10);
        u32 csize = rd32(data + off + 20);
        u16 nlen = rd16(data + off + 28);
        u16 elen = rd16(data + off + 30);
        u16 clen = rd16(data + off + 32);
        u32 lhoff = rd32(data + off + 42);
        char name[1024];
        if (nlen >= (u16)sizeof(name)) { free(data); return -1; }
        memcpy(name, data + off + 46, nlen);
        name[nlen] = 0;
        off += 46 + nlen + elen + clen;

        // normalize backslashes
        for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
        // safety: reject absolute or parent traversal, enforce prefix
        if (name[0] == '/' || strstr(name, "..")) continue;
        if (strncmp(name, prefix, preflen) != 0) continue;
        size_t nl = strlen(name);
        if (nl == 0 || name[nl - 1] == '/') continue; // directory entry

        // local header
        if (lhoff + 30 > (u32)fsize || rd32(data + lhoff) != 0x04034b50) { free(data); return -1; }
        u16 lnlen = rd16(data + lhoff + 26);
        u16 lelen = rd16(data + lhoff + 28);
        u32 doff = lhoff + 30 + lnlen + lelen;
        if (doff + csize > (u32)fsize) { free(data); return -1; }

        char outpath[1200];
        snprintf(outpath, sizeof(outpath), "sdmc:/%s", name);
        ensure_parent_dirs(outpath);
        FILE *out = fopen(outpath, "wb");
        if (!out) { free(data); return -1; }
        int r = inflate_to_file(data + doff, csize, method, out);
        fclose(out);
        if (r != 0) { remove(outpath); free(data); return -1; }
        if (manifest) fprintf(manifest, "%s\n", outpath);
        extracted++;
        printf("\r  Giai nen: %d file   ", extracted);
        consoleUpdate(NULL);
    }
    printf("\n");
    free(data);
    return extracted;
}

// ---------------------------------------------------------------- actions

static void wait_press_b(PadState *pad) {
    printf("\n  Nhan B de quay lai.\n");
    consoleUpdate(NULL);
    while (appletMainLoop()) {
        padUpdate(pad);
        if (padGetButtonsDown(pad) & HidNpadButton_B) break;
    }
}

static void do_install(Game *g, PadState *pad) {
    consoleClear();
    printf("=== Cai Viet hoa: %s ===\n\n", g->title);
    if (!g->patchUrl[0]) {
        printf("  Game nay chua phat hanh goi cai qua app.\n");
        wait_press_b(pad);
        return;
    }
    printf("  Dang tai goi Viet hoa...\n");
    consoleUpdate(NULL);
    ensure_dir(APP_DIR);
    ensure_dir(APP_DIR "/manifests");
    int r = http_download(g->patchUrl, TMP_ZIP);
    if (r != 0) {
        printf("  LOI: tai that bai (kiem tra Wi-Fi).\n");
        wait_press_b(pad);
        return;
    }
    if (g->sha256[0]) {
        printf("  Dang kiem tra SHA-256...\n");
        consoleUpdate(NULL);
        char hex[65];
        if (sha256_file(TMP_ZIP, hex) != 0 || strcasecmp(hex, g->sha256) != 0) {
            printf("  LOI: SHA-256 khong khop. Da huy cai dat.\n");
            remove(TMP_ZIP);
            wait_press_b(pad);
            return;
        }
        printf("  SHA-256 khop.\n");
    }
    char prefix[128];
    snprintf(prefix, sizeof(prefix), "atmosphere/contents/%s/", g->titleId);
    char manpath[256];
    manifest_path(g, manpath, sizeof(manpath));
    FILE *man = fopen(manpath, "wb");
    printf("  Dang giai nen...\n");
    consoleUpdate(NULL);
    int n = extract_zip(TMP_ZIP, prefix, man);
    if (man) fclose(man);
    remove(TMP_ZIP);
    if (n < 0) {
        printf("  LOI: giai nen that bai.\n");
        remove(manpath);
        wait_press_b(pad);
        return;
    }
    // marker
    char mp[256];
    marker_path(g, mp, sizeof(mp));
    ensure_parent_dirs(mp);
    FILE *mf = fopen(mp, "wb");
    if (mf) {
        fprintf(mf, "{\"app\":\"UNLUCK\",\"titleId\":\"%s\",\"patchVersion\":\"%s\"}\n",
                g->titleId, g->patchVersion);
        fclose(mf);
    }
    refresh_install_state(g);
    printf("\n  XONG! Da cai %d file.\n", n);
    printf("  Mo game va chon dung o ngon ngu theo huong dan tren web UNLUCK.\n");
    wait_press_b(pad);
}

static void do_uninstall(Game *g, PadState *pad) {
    consoleClear();
    printf("=== Go Viet hoa: %s ===\n\n", g->title);
    if (!g->installed) {
        printf("  Game nay chua cai Viet hoa bang UNLUCK.\n");
        wait_press_b(pad);
        return;
    }
    char manpath[256];
    manifest_path(g, manpath, sizeof(manpath));
    int removed = 0;
    FILE *man = fopen(manpath, "rb");
    if (man) {
        char line[1200];
        while (fgets(line, sizeof(line), man)) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] && remove(line) == 0) removed++;
        }
        fclose(man);
        remove(manpath);
    }
    char mp[256];
    marker_path(g, mp, sizeof(mp));
    remove(mp);
    refresh_install_state(g);
    printf("  Da go %d file. Game tro ve nguyen trang.\n", removed);
    wait_press_b(pad);
}

// ---------------------------------------------------------------- UI

static int load_catalog(void) {
    long code = 0;
    char *json = http_get(CATALOG_URL, &code);
    if (!json || code != 200) {
        free(json);
        return -1;
    }
    int r = parse_catalog(json);
    free(json);
    return r;
}

static void draw_list(int cursor, int load_err) {
    consoleClear();
    printf("\x1b[1;31mUNLUCK\x1b[0m  -  Viet hoa game Nintendo Switch\n");
    printf("unluck.sinomate.com.vn\n");
    printf("------------------------------------------------------------\n");
    if (load_err) {
        printf("\n  Khong tai duoc danh sach game (kiem tra Wi-Fi).\n");
        printf("  Nhan Y de thu lai, + de thoat.\n");
        consoleUpdate(NULL);
        return;
    }
    for (int i = 0; i < game_count; i++) {
        Game *g = &games[i];
        const char *st;
        if (!g->patchUrl[0]) st = "Chua phat hanh goi cai";
        else if (g->installed && g->patchVersion[0] && strcmp(g->installedVersion, g->patchVersion) == 0) st = "Da cai (ban moi nhat)";
        else if (g->installed) st = "Da cai - co ban moi";
        else st = "San sang cai";
        printf(" %s %-34s [%s]\n", i == cursor ? ">" : " ", g->title, st);
        if (i == cursor) {
            printf("      Ma game: %s | Ban dich: %s\n", g->titleId, g->patchVersion[0] ? g->patchVersion : "-");
        }
    }
    printf("------------------------------------------------------------\n");
    printf(" Len/Xuong: chon | A: Cai/Cap nhat | X: Go | Y: Tai lai DS | +: Thoat\n");
    consoleUpdate(NULL);
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    consoleInit(NULL);
    socketInitializeDefault();
    curl_global_init(CURL_GLOBAL_DEFAULT);
    ensure_dir(APP_DIR);
    ensure_dir(APP_DIR "/manifests");

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    printf("UNLUCK - dang tai danh sach game...\n");
    consoleUpdate(NULL);
    int load_err = load_catalog() != 0;
    int cursor = 0;

    while (appletMainLoop()) {
        draw_list(cursor, load_err);
        bool redraw = false;
        while (appletMainLoop() && !redraw) {
            padUpdate(&pad);
            u64 down = padGetButtonsDown(&pad);
            if (down & HidNpadButton_Plus) goto exit_app;
            if (down & HidNpadButton_Down) {
                if (!load_err && cursor < game_count - 1) cursor++;
                redraw = true;
            }
            if (down & HidNpadButton_Up) {
                if (!load_err && cursor > 0) cursor--;
                redraw = true;
            }
            if (down & HidNpadButton_Y) {
                printf("\n  Dang tai lai danh sach...\n");
                consoleUpdate(NULL);
                load_err = load_catalog() != 0;
                if (cursor >= game_count) cursor = game_count > 0 ? game_count - 1 : 0;
                redraw = true;
            }
            if (!load_err && game_count > 0 && (down & HidNpadButton_A)) {
                do_install(&games[cursor], &pad);
                redraw = true;
            }
            if (!load_err && game_count > 0 && (down & HidNpadButton_X)) {
                do_uninstall(&games[cursor], &pad);
                redraw = true;
            }
            // also allow stick navigation
            HidAnalogStickState stick = padGetStickPos(&pad, 0);
            if (stick.y > 20000) { if (cursor > 0) cursor--; redraw = true; }
            else if (stick.y < -20000) { if (!load_err && cursor < game_count - 1) cursor++; redraw = true; }
            if (redraw) {
                // small debounce for stick repeats
                svcSleepThread(120000000ULL);
            }
        }
    }
exit_app:
    curl_global_cleanup();
    socketExit();
    consoleExit(NULL);
    return 0;
}
