#include "portrait_menu.h"
#include "player_profile.h"

#ifdef SWOS_NATIVE_PORTRAIT
#include <SDL.h>
#ifdef SWOS_ANDROID_BUILD
#include <android/log.h>
#include <sys/stat.h>
#else
#include <windows.h>
#include <SDL_syswm.h>
#include "platform_sdl.h"
#include "swos_io.h"
extern int Platform_MouseToPicture(int wx, int wy, int *x, int *y);
#endif
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "menu_system.h"
#include "menu_load_json.h"
#include "mjson.h"
#include "sprites.h"
#include "build_info.h"

enum {
    X, Y, WIDTH, HEIGHT, VISIBLE, ALIGN, FONT, TOUCH_X, TOUCH_Y, TOUCH_W, TOUCH_H,
    FONT_SCALE, SPRITE_X, SPRITE_Y, ORDER, ROW_HEIGHT, ROW_GAP
};
static const char *const fields[] = {
    "x", "y", "w", "h", "visible", "align", "font", "touch_x", "touch_y", "touch_w", "touch_h",
    "font_scale", "sprite_x", "sprite_y", "order", "row_height", "row_gap"
};
enum { MAX_OVERRIDES = 512, LIST_OVERRIDE = MAX_OVERRIDES - 1, MAX_FILE_SIZE = 1024 * 1024 };
typedef struct {
    unsigned mask;
    int16_t value[sizeof fields / sizeof fields[0]];
} EntryOverride;

static EntryOverride entries[MAX_OVERRIDES];
static const uint8_t *loadedMenu;
static const uint8_t *searchMenu;
static const char *searchName;
static const char *loadedName;
static const char *source;
static uint32_t revision;
static int reportPending, reportFrameReady;
static const uint8_t *drawingMenu;
static const uint8_t *hitboxMenu;
static struct {
    int rect[4];
    int active;
} hitboxes[MAX_OVERRIDES];
#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
static struct {
    int original[4], base[4], final[4], text[4];
    int font, align, visible, drawn, hasOriginal, hasText;
    int sprite[4], hasSprite, spriteWidth, spriteHeight;
} diagnostic[MAX_OVERRIDES];
static unsigned textEntry = MAX_OVERRIDES;
#endif
#ifdef SWOS_ANDROID_BUILD
#define PORTRAIT_LOG(...) __android_log_print(ANDROID_LOG_INFO, "SWOSPortrait", __VA_ARGS__)
#else
#define PORTRAIT_LOG(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
const char *g_portraitEditorPath;
const char *g_portraitCapturePath;
const char *g_portraitStartMenu;
static char *editorJson;
static int editorLength, editorReadOnly, editorOriginal;
static int editorLoaded, editorDirty, editorHeight, editorEdited;
static WIN32_FILE_ATTRIBUTE_DATA editorDisk;
static int editorDiskExists;
static const char emptyLayout[] = "{\"version\":2,\"canvas\":{\"width\":336,\"height\":800},\"menus\":{}}\n";
static void editor_disk_state(void)
{
    editorDiskExists = GetFileAttributesExA(g_portraitEditorPath, GetFileExInfoStandard, &editorDisk);
}
#endif
static int original, height, enabled, rowShift;
static unsigned firstCell, cellCount;
int g_portraitGlyphScale = 100;
static const struct {
    const char *name;
    unsigned first, count;
} repeatedCells[] = {
    {"squadMenu", 46, 18}, {"playMatchMenu", 31, 6}, {"viewSquadMenu", 23, 12},
    {"transferMarketMenu", 14, 12}, {"buyOtherPlayersMenu", 19, 12},
    {"playerTransferMenu", 17, 12}, {"thirdPartyOfferMenu", 19, 12}, {"playerOffersMenu", 18, 12},
    {"contestMenu", 33, 11},
    {"diyLeagueTournamentMenu", 31, 9},
};

static int standings_cell(const char *menu, unsigned ordinal)
{
    return ordinal >= 31 && ordinal <= 39 && menu &&
        !strcmp(menu, "diyLeagueTournamentMenu");
}

static int read_entry(const char *json, int len, EntryOverride *entry,
                      const char *menu, int ordinal)
{
    int offset = 0, ko, kl, vo, vl, vt;
    while ((offset = mjson_next(json, len, offset, &ko, &kl, &vo, &vl, &vt))) {
        unsigned i = 0;
        for (; i < sizeof fields / sizeof fields[0]; i++)
            if (kl == (int)strlen(fields[i]) + 2 && !memcmp(json + ko + 1, fields[i], kl - 2))
                break;
        if (i == sizeof fields / sizeof fields[0] || vt != MJSON_TOK_NUMBER) {
            PORTRAIT_LOG("reject menu=%s ordinal=%d field=%.*s reason=unknown field or nonnumeric value",
                         menu, ordinal, kl, json + ko);
            return 0;
        }
        const unsigned listMask = (1u << X) | (1u << Y) | (1u << WIDTH) | (1u << HEIGHT) |
            (1u << ROW_HEIGHT) | (1u << ROW_GAP);
        if (ordinal == LIST_OVERRIDE ? !(listMask & (1u << i)) : i >= ROW_HEIGHT)
            return 0;
        const int scale = i >= FONT_SCALE && i <= SPRITE_Y;
        const int signedField = i == TOUCH_X || i == TOUCH_Y ||
            (i == Y && standings_cell(menu, ordinal));
        const int minimum = scale ? 25 : signedField ? -960 : 0;
        const int maximum = scale ? 400 : i == ALIGN ? 2 : i == VISIBLE || i == FONT ? 1 : 960;
        char *end;
        const long value = strtol(json + vo, &end, 10);
        if (end != json + vo + vl || value < minimum || value > maximum || (entry->mask & (1u << i))) {
            PORTRAIT_LOG("reject menu=%s ordinal=%d field=%s reason=invalid integer, range or duplicate",
                         menu, ordinal, fields[i]);
            return 0;
        }
        entry->mask |= 1u << i;
        entry->value[i] = (int16_t)value;
    }
    return entry->mask != 0;
}

static int layout_integer(const char *json, int len, const char *path, long *value)
{
    const char *token;
    int size;
    if (mjson_find(json, len, path, &token, &size) != MJSON_TOK_NUMBER)
        return 0;
    char *end;
    *value = strtol(token, &end, 10);
    return end == token + size;
}

extern char *Mobile_ReadApkAsset(const char *path, size_t *size);

static int read_layout(const char *path, const char *name, unsigned count, int packaged)
{
    Sint64 length = 0;
    char *json = NULL;
#ifdef SWOS_ANDROID_BUILD
    if (packaged) {
        size_t size;
        json = Mobile_ReadApkAsset(path, &size);
        length = (Sint64)size;
        path = "apk:assets/portrait-layout-packaged.json";
    } else
#endif
    {
#ifdef _WIN32
        if (editorLoaded && editorJson) {
            length = editorLength;
            json = malloc((size_t)length + 1);
            if (json)
                memcpy(json, editorJson, (size_t)length);
        } else
#endif
        {
        SDL_RWops *file = SDL_RWFromFile(path, "rb");
        if (file) {
            length = SDL_RWsize(file);
            if (length > 0 && length <= MAX_FILE_SIZE) {
                json = malloc((size_t)length + 1);
                if (json && SDL_RWread(file, json, 1, (size_t)length) != (size_t)length) {
                    free(json);
                    json = NULL;
                }
            }
            SDL_RWclose(file);
        }
        }
    }
    PORTRAIT_LOG("path=%s readable=%d bytes=%lld", path, json != NULL, (long long)length);
    if (!json || length <= 0 || length > MAX_FILE_SIZE) {
        PORTRAIT_LOG("reject path=%s reason=file unreadable or outside size limit", path);
        free(json);
        return 0;
    }
    json[length] = 0;
    int parsed = mjson(json, (int)length, NULL, NULL);
    if (parsed >= 0)
        while (parsed < length && isspace((unsigned char)json[parsed]))
            parsed++;
    if (parsed != length) {
        PORTRAIT_LOG("reject path=%s reason=JSON parse failure result=%d", path, parsed);
        free(json);
        return 0;
    }

    long version = 0, width = 0, designHeight = 0;
    const char *object;
    int objectLength;
    const int header = layout_integer(json, length, "$.version", &version) &&
        layout_integer(json, length, "$.canvas.width", &width) &&
        layout_integer(json, length, "$.canvas.height", &designHeight);
    PORTRAIT_LOG("path=%s schema=%ld canvas=%ldx%ld expected=%dx%d..%d menu=%s", path,
                 version, width, designHeight, PORTRAIT_MENU_WIDTH, PORTRAIT_MENU_MIN_HEIGHT,
                 PORTRAIT_MENU_MAX_HEIGHT, name);
    if (!header || (version != 1 && version != 2) || width != PORTRAIT_MENU_WIDTH ||
        designHeight < PORTRAIT_MENU_MIN_HEIGHT || designHeight > PORTRAIT_MENU_MAX_HEIGHT ||
        mjson_find(json, length, "$.menus", NULL, NULL) != MJSON_TOK_OBJECT) {
        PORTRAIT_LOG("reject path=%s reason=invalid schema, canvas or menu map", path);
        free(json);
        return 0;
    }
    uint32_t hash = UINT32_C(2166136261);
    for (int i = 0; i < length; i++)
        hash = (hash ^ (uint8_t)json[i]) * UINT32_C(16777619);
    char query[128];
    snprintf(query, sizeof query, "$.menus.%s", name);
    const int found = mjson_find(json, length, query, &object, &objectLength);
    if (found != MJSON_TOK_OBJECT && found != MJSON_TOK_INVALID) {
        PORTRAIT_LOG("reject menu=%s reason=expected entry map", name);
        free(json);
        return 0;
    }
    int accepted = 0, rejected = 0;
#ifdef SWOS_ANDROID_BUILD
    long revisionOfFixes = 0;
    const int stale = !packaged &&
        (!layout_integer(json, length, "$.androidLayoutRevision", &revisionOfFixes) || revisionOfFixes < 1);
#endif
    if (found == MJSON_TOK_OBJECT) {
        int offset = 0, ko, kl, vo, vl, vt;
        while ((offset = mjson_next(object, objectLength, offset, &ko, &kl, &vo, &vl, &vt))) {
            const char *key = object + ko + 1;
            unsigned ordinal = 0;
            int i = 0;
            while (i < kl - 2 && i < 3 && isdigit((unsigned char)key[i]))
                ordinal = ordinal * 10 + key[i++] - '0';
            const int list = kl == 6 && !memcmp(key, "list", 4);
            if (list)
                ordinal = LIST_OVERRIDE;
#ifdef SWOS_ANDROID_BUILD
            if (stale && ((!strcmp(name, "swosMainMenu") && (ordinal == 11 || ordinal == 12)) ||
                (!strcmp(name, "diyCupMenu") && ordinal >= 1 && ordinal <= 10) ||
                (!strcmp(name, "playerOffersMenu") && (ordinal == 9 || ordinal >= 30)) ||
                (!strcmp(name, "transferMarketMenu") && (ordinal == 2 || ordinal == 3 || ordinal == 31)) ||
                (!strcmp(name, "playMatchMenu") && (ordinal == 30 || ordinal == 69))))
                continue;
            if (!packaged && revisionOfFixes < 2 &&
                ((!strcmp(name, "careerOverMenu") && ordinal >= 4 && ordinal <= 8) ||
                 (!strcmp(name, "transferMarketMenu") && ordinal >= 2 && ordinal <= 7) ||
                 (!strcmp(name, "diyCupMenu") && ordinal >= 1 && ordinal <= 10) ||
                 (!strcmp(name, "playerOffersMenu") && (ordinal == 9 || ordinal >= 30)) ||
                 (!strcmp(name, "playMatchMenu") && (ordinal == 30 || ordinal == 69))))
                continue;
            if (!packaged && revisionOfFixes < 3 &&
                ((!strcmp(name, "playerOffersMenu") && ((ordinal >= 9 && ordinal <= 11) || ordinal >= 30)) ||
                 (!strcmp(name, "playMatchMenu") && ordinal == 11)))
                continue;
            if (!packaged && revisionOfFixes < 4 &&
                !strcmp(name, "buyOtherPlayersMenu") && ordinal == 2)
                continue;
#endif
            if (vt != MJSON_TOK_OBJECT || (!list && (!i || i != kl - 2 ||
                (i > 1 && key[0] == '0') || ordinal >= LIST_OVERRIDE || ordinal >= count)) ||
                entries[ordinal].mask) {
                PORTRAIT_LOG("reject menu=%s entry=%.*s reason=invalid or duplicate ordinal/object (count=%u)",
                             name, kl, object + ko, count);
                rejected++;
            } else if (read_entry(object + vo, vl, &entries[ordinal], name, ordinal)) {
                accepted++;
            } else {
                PORTRAIT_LOG("reject menu=%s ordinal=%u reason=empty or invalid override", name, ordinal);
                rejected++;
            }
        }
    }
    PORTRAIT_LOG("menu=%s match=%d accepted=%d rejected=%d revision=%08x",
                 name, found == MJSON_TOK_OBJECT, accepted, rejected, (unsigned)hash);
    if (rejected) {
        memset(entries, 0, sizeof entries);
        free(json);
        return 0;
    }
    revision = hash;
    enabled = accepted > 0;
    height = (int)designHeight;
    source = path;
    snprintf(query, sizeof query, "$.original.%s", name);
    long baseline = 0;
    original = (!strcmp(name, "swosMainMenu") || !strcmp(name, "careerMenu")) &&
        (version == 1 || (layout_integer(json, length, query, &baseline) && baseline == 1));
#ifdef _WIN32
    free(editorJson);
    editorJson = json;
    editorLength = (int)length;
    editorOriginal = original;
#else
    free(json);
#endif
    original = original && enabled;
    return 1;
}

#ifdef SWOS_PORTRAIT_DEV
static char developmentPath[1024];
static struct stat previousFile;
static int previousExists, observedDevelopmentFile, liveDevelopmentFile;

static int development_file(struct stat *info)
{
    const char *directory = SDL_AndroidGetInternalStoragePath();
    return directory && snprintf(developmentPath, sizeof developmentPath, "%s/portrait-layout.json",
                                directory) < (int)sizeof developmentPath &&
        stat(developmentPath, info) == 0;
}
/* A debug upload is a live preview for this game process. Bytes left by
 * another installation or process cannot mask the APK on cold start. */
static int observe_development_file(void)
{
    struct stat info;
    const int exists = development_file(&info);
    const int changed = observedDevelopmentFile && (exists != previousExists || (exists &&
        (info.st_ino != previousFile.st_ino || info.st_size != previousFile.st_size ||
         info.st_mtim.tv_sec != previousFile.st_mtim.tv_sec ||
         info.st_mtim.tv_nsec != previousFile.st_mtim.tv_nsec)));
    observedDevelopmentFile = 1;
    previousExists = exists;
    if (exists)
        previousFile = info;
    if (changed)
        liveDevelopmentFile = exists;
    return changed;
}
#endif

int PortraitOverrides_PrepareSearch(const uint8_t *menu, const char *name)
{
    searchMenu = menu;
    searchName = name;
    return 0;
}

int PortraitOverrides_Load(const uint8_t *menu)
{
    memset(entries, 0, sizeof entries);
    hitboxMenu = NULL;
    loadedMenu = menu;
    height = enabled = rowShift = original = 0;
    firstCell = cellCount = 0;
    revision = 0;
    source = "automatic";
    reportPending = 1;
    reportFrameReady = 0;
    drawingMenu = NULL;
    loadedName = menu == searchMenu ? searchName : MenuJson_PackedName(menu);
#ifdef SWOS_PORTRAIT_DEV
    observe_development_file();
#endif
    if (!loadedName)
        return 0;
    extern uint8_t _currentMenu[];
    const Menu *current = (const Menu *)_currentMenu;
    unsigned count = current->numEntries;
#ifdef _WIN32
    if (g_portraitEditorPath) {
        if (!editorLoaded)
            editor_disk_state();
        editorReadOnly = !read_layout(g_portraitEditorPath, loadedName, count, 0);
        if (editorReadOnly && !editorJson &&
            GetFileAttributesA(g_portraitEditorPath) == INVALID_FILE_ATTRIBUTES &&
            GetLastError() == ERROR_FILE_NOT_FOUND) {
            /* The document is replaced and freed by the executable CRT.
             * Windows SDL builds can use a different CRT in the DLL. */
            editorJson = malloc(sizeof emptyLayout);
            if (editorJson) {
                memcpy(editorJson, emptyLayout, sizeof emptyLayout);
                editorLength = sizeof emptyLayout - 1;
                editorReadOnly = 0;
                height = 800;
            }
        }
        editorLoaded = 1;
        if (editorHeight)
            height = editorHeight;
        else
            editorHeight = height ? height : 800;
    }
#else
#ifdef SWOS_PORTRAIT_DEV
    if (!liveDevelopmentFile || !read_layout(developmentPath, loadedName, count, 0))
#endif
        read_layout("portrait-layout-packaged.json", loadedName, count, 1);
#endif
    for (unsigned i = 0; enabled && i < sizeof repeatedCells / sizeof repeatedCells[0]; i++) {
        if (!strcmp(loadedName, repeatedCells[i].name)) {
            firstCell = repeatedCells[i].first;
            cellCount = repeatedCells[i].count;
            break;
        }
    }
    return enabled;
}

void PortraitOverrides_Poll(const uint8_t *menu)
{
#ifdef SWOS_PORTRAIT_DEV
    static uint32_t next;
    const uint32_t now = SDL_GetTicks();
    if ((int32_t)(now - next) < 0)
        return;
    next = now + 250;
    if (observe_development_file())
        PortraitOverrides_Load(menu);
#else
    (void)menu;
#endif
}

int PortraitOverrides_ReportPending(void)
{
    extern uintptr_t _currentMenuPtr;
    return reportPending && reportFrameReady && loadedMenu == (const uint8_t *)_currentMenuPtr;
}

void PortraitOverrides_SnapshotOriginal(void)
{
#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
    extern uint8_t _currentMenu[];
    const Menu *menu = (const Menu *)_currentMenu;
    memset(diagnostic, 0, sizeof diagnostic);
    for (unsigned i = 0; i < menu->numEntries && i < MAX_OVERRIDES; i++) {
        const MenuEntry *e = CalcMenuEntryAddress((uint16_t)i);
        int *r = diagnostic[i].original;
        r[0] = (int16_t)e->x; r[1] = (int16_t)e->y;
        r[2] = e->dwWidth; r[3] = e->dwHeight;
        diagnostic[i].hasOriginal = 1;
    }
#endif
}

void PortraitOverrides_BeginFrame(void)
{
    drawingMenu = loadedMenu;
    reportFrameReady = 0;
    hitboxMenu = loadedMenu;
    for (unsigned i = 0; i < MAX_OVERRIDES; i++)
        hitboxes[i].active = 0;
#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
#ifndef _WIN32
    if (!reportPending)
        return;
#endif
    for (unsigned i = 0; i < MAX_OVERRIDES; i++)
        diagnostic[i].drawn = diagnostic[i].hasText = diagnostic[i].hasSprite = 0;
#endif
}

void PortraitOverrides_EndFrame(void)
{
    extern uintptr_t _currentMenuPtr;
    reportFrameReady = drawingMenu && drawingMenu == loadedMenu &&
        drawingMenu == (const uint8_t *)_currentMenuPtr;
}

unsigned PortraitOverrides_TextEntry(unsigned ordinal)
{
#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
    const unsigned previous = textEntry;
#ifdef _WIN32
    textEntry = ordinal;
#else
    textEntry = reportPending ? ordinal : MAX_OVERRIDES;
#endif
    return previous;
#else
    (void)ordinal;
    return MAX_OVERRIDES;
#endif
}

void PortraitOverrides_TextSpan(int y, int left, int right)
{
#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
    if (textEntry >= MAX_OVERRIDES)
        return;
    int *r = diagnostic[textEntry].text;
    if (!diagnostic[textEntry].hasText) {
        r[0] = left; r[1] = y; r[2] = right; r[3] = y + 1;
        diagnostic[textEntry].hasText = 1;
    } else {
        if (left < r[0]) r[0] = left;
        if (y < r[1]) r[1] = y;
        if (right > r[2]) r[2] = right;
        if (y + 1 > r[3]) r[3] = y + 1;
    }
#else
    (void)y; (void)left; (void)right;
#endif
}

void PortraitOverrides_TraceResolved(const MenuEntry *base, const MenuEntry *effective)
{
#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
    unsigned i = base->ordinal;
    if (i >= MAX_OVERRIDES
#ifndef _WIN32
        || !reportPending
#endif
    )
        return;
    const int b[] = {(int16_t)base->x, (int16_t)base->y, base->dwWidth, base->dwHeight};
    const int f[] = {(int16_t)effective->x, (int16_t)effective->y, effective->dwWidth, effective->dwHeight};
    memcpy(diagnostic[i].base, b, sizeof b);
    memcpy(diagnostic[i].final, f, sizeof f);
    diagnostic[i].drawn = 1;
    diagnostic[i].visible = !effective->isInvisible;
    diagnostic[i].align = effective->stringFlags & 0x8000 ? 1 : effective->stringFlags & 0x4000 ? 2 : 0;
    diagnostic[i].font = (effective->stringFlags & STR_FLAGS_MASK) >> 4;
#else
    (void)base; (void)effective;
#endif
}

#ifdef SWOS_ANDROID_BUILD
void PortraitOverrides_RequestReport(void)
{
    reportPending = 1;
    reportFrameReady = 0;
}

int PortraitOverrides_WriteReport(const char *path, int ow, int oh, const float vp[4])
{
    FILE *file = fopen(path, "wb");
    if (!file)
        return 0;
    int m[8] = {0};
    Mobile_PortraitSurface(m);
    fprintf(file, "apk_revision=%s\nlayout_fnv1a32=%08x\nmenu=%s\ncanvas=%d,%d\n"
                  "output=%d,%d\nviewport=%.3f,%.3f,%.3f,%.3f\n"
                  "device=%d,%d\nsafe_insets=%d,%d,%d,%d\nsurface_origin=%d,%d\n",
            Build_Id(), (unsigned)revision, loadedName ? loadedName : "(unregistered)",
            PORTRAIT_MENU_WIDTH, g_portraitMenuHeight, ow, oh, vp[0], vp[1], vp[2], vp[3],
            m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]);
    for (unsigned i = 0; i < MAX_OVERRIDES; i++) {
        if (!diagnostic[i].drawn)
            continue;
        const int *r = diagnostic[i].final, *t = diagnostic[i].text, *p = diagnostic[i].sprite;
        const int *touch = hitboxes[i].rect;
        fprintf(file, "entry=%u visible=%d rect=%d,%d,%d,%d font=%d font_scale=%d "
                      "text_ltrb=%d,%d,%d,%d text_valid=%d sprite=%d,%d,%d,%d sprite_valid=%d "
                      "touch=%d,%d,%d,%d touch_valid=%d\n",
                i, diagnostic[i].visible, r[0], r[1], r[2], r[3], diagnostic[i].font,
                PortraitOverrides_FontScale(i), t[0], t[1], t[2], t[3], diagnostic[i].hasText,
                p[0], p[1], p[2], p[3], diagnostic[i].hasSprite,
                touch[0], touch[1], touch[2], touch[3], hitboxes[i].active);
    }
    const int failed = ferror(file);
    return fclose(file) == 0 && !failed;
}
#endif

static void report_geometry(int ow, int oh, const float vp[4], int frameReady)
{
#if defined(SWOS_PORTRAIT_DEV) || defined(_WIN32)
    int m[8] = {0};
#ifdef SWOS_ANDROID_BUILD
    Mobile_PortraitSurface(m);
#else
    m[0] = ow; m[1] = oh;
#endif
    const double sx = vp[2] / PORTRAIT_MENU_WIDTH, sy = vp[3] / g_portraitMenuHeight;
    const double dx = m[6] + vp[0], dy = m[7] + vp[1];
    PORTRAIT_LOG("capture menu=%s revision=%08x canvas=%d,%d output=%d,%d device=%d,%d "
                 "frame=%d insets=%d,%d,%d,%d origin=%d,%d viewport=%.3f,%.3f,%.3f,%.3f scale=%.8f,%.8f offset=%.3f,%.3f",
                 loadedName ? loadedName : "(unregistered)", (unsigned)revision,
                 PORTRAIT_MENU_WIDTH, g_portraitMenuHeight, ow, oh,
                 m[0], m[1], frameReady, m[2], m[3], m[4], m[5], m[6], m[7],
                 vp[0], vp[1], vp[2], vp[3], sx, sy, dx, dy);
    for (unsigned i = 0; i < MAX_OVERRIDES; i++) {
        if (!diagnostic[i].drawn && !diagnostic[i].hasOriginal)
            continue;
        const int *o = diagnostic[i].original, *b = diagnostic[i].base;
        const int *f = diagnostic[i].final, *g = diagnostic[i].text;
        const int noTouch[4] = {0};
        const int *t = hitboxes[i].active ? hitboxes[i].rect : noTouch;
        char overrides[320] = "-";
        size_t at = 0;
        for (unsigned field = 0; field < sizeof fields / sizeof fields[0]; field++) {
            if (entries[i].mask & (1u << field))
                at += snprintf(overrides + at, sizeof overrides - at, "%s%s:%d",
                               at ? "," : "", fields[field], entries[i].value[field]);
        }
        PORTRAIT_LOG("resolved entry=%u original=%d,%d,%d,%d:%d override=%s base=%d,%d,%d,%d "
                     "logical=%d,%d,%d,%d screen=%.3f,%.3f,%.3f,%.3f font=%d "
                     "text=%d,%d,%d,%d:%d touch=%d,%d,%d,%d visible=%d drawn=%d",
                     i, o[0], o[1], o[2], o[3], diagnostic[i].hasOriginal, overrides,
                     b[0], b[1], b[2], b[3], f[0], f[1], f[2], f[3],
                     dx + f[0]*sx, dy + f[1]*sy, f[2]*sx, f[3]*sy, diagnostic[i].font,
                     g[0], g[1], g[2]-g[0], g[3]-g[1], diagnostic[i].hasText,
                     t[0], t[1], t[2], t[3], diagnostic[i].visible, diagnostic[i].drawn);
    }
#else
    (void)ow; (void)oh; (void)vp; (void)frameReady;
#endif
}

void PortraitOverrides_Presented(int ow, int oh, const float viewport[4], int frameReady)
{
    if (!PortraitOverrides_ReportPending())
        return;
    report_geometry(ow, oh, viewport, frameReady);
    reportPending = 0;
    PORTRAIT_LOG("presented revision=%08x menu=%s custom=%d baseline=%s definition=%s source=%s",
                 (unsigned)revision, loadedName ? loadedName : "(unregistered)", enabled,
                 original ? "original" : "automatic", MenuJson_PackedSource(loadedMenu), source);
}

void PortraitOverrides_TraceEntry(const MenuEntry *entry)
{
#ifdef SWOS_PORTRAIT_DEV
    if (reportPending && loadedName)
        PORTRAIT_LOG("geometry menu=%s height=%d baseline=%s entry=%u x=%d y=%d w=%u h=%u "
                     "boxed=%d background=%u frame=%u align=%u font=%u color=%u bgSprite=%d fgSprite=%d visible=%d",
                     loadedName, g_portraitMenuHeight, original ? "original" : "automatic",
                     entry->ordinal, (int16_t)entry->x, (int16_t)entry->y,
                     entry->dwWidth, entry->dwHeight, entry->background != NO_BACKGROUND,
                     entry->background == ENTRY_FRAME_AND_BACK_COLOR ? entry->bgColor & 15u : 0u,
                     entry->background == ENTRY_FRAME_AND_BACK_COLOR ? (entry->bgColor >> 4) & 15u : 0u,
                     entry->stringFlags & 0x8000 ? 1u : entry->stringFlags & 0x4000 ? 2u : 0u,
                     (entry->stringFlags & STR_FLAGS_MASK) >> 4, entry->stringFlags & 15u,
                     entry->background == ENTRY_SPRITE1 ? (int)entry->bgColor : -1,
                     entry->content == ENTRY_SPRITE2 ? (int)entry->fgWord : -1, !entry->isInvisible);
#else
    (void)entry;
#endif
}

void PortraitOverrides_TraceText(unsigned ordinal, const uint8_t *text)
{
#ifdef SWOS_PORTRAIT_DEV
    if (!reportPending || !loadedName)
        return;
    static const char digits[] = "0123456789abcdef";
    char encoded[193];
    unsigned i = 0;
    for (; i < (sizeof encoded - 1) / 2 && text[i]; i++) {
        encoded[i * 2] = digits[text[i] >> 4];
        encoded[i * 2 + 1] = digits[text[i] & 15];
    }
    encoded[i * 2] = 0;
    PORTRAIT_LOG("label menu=%s height=%d baseline=%s entry=%u hex=%s",
                 loadedName, g_portraitMenuHeight, original ? "original" : "automatic", ordinal, encoded);
#else
    (void)ordinal;
    (void)text;
#endif
}

static int active(void)
{
    extern uintptr_t _currentMenuPtr;
    return enabled && loadedMenu == (const uint8_t *)_currentMenuPtr;
}

int PortraitOverrides_Original(void)
{
    extern uintptr_t _currentMenuPtr;
    return original && loadedMenu == (const uint8_t *)_currentMenuPtr;
}
int PortraitOverrides_Height(void)
{
    extern uintptr_t _currentMenuPtr;
    return loadedMenu == (const uint8_t *)_currentMenuPtr ? height : 0;
}

static int get(const EntryOverride *edit, int key, int fallback)
{
    return edit->mask & (1u << key) ? edit->value[key] : fallback;
}

static int value_for(unsigned ordinal, int key, int fallback)
{
    return active() && ordinal < MAX_OVERRIDES ? get(&entries[ordinal], key, fallback) : fallback;
}

void PortraitOverrides_PlayerList(int rect[4], int *rowHeight, int *gap)
{
    if (active() && entries[LIST_OVERRIDE].mask) {
        for (unsigned i = 0; i < 4; i++)
            rect[i] = value_for(LIST_OVERRIDE, i, rect[i]);
        *rowHeight = value_for(LIST_OVERRIDE, ROW_HEIGHT, *rowHeight);
        *gap = value_for(LIST_OVERRIDE, ROW_GAP, *gap);
        if (*rowHeight < 1) *rowHeight = 1;
        if (rect[0] + rect[2] > PORTRAIT_MENU_WIDTH)
            rect[2] = PORTRAIT_MENU_WIDTH - rect[0];
        if (rect[1] + rect[3] > g_portraitMenuHeight)
            rect[3] = g_portraitMenuHeight - rect[1];
        if (rect[2] < 0) rect[2] = 0;
        if (rect[3] < 0) rect[3] = 0;
    }
#ifdef _WIN32
    diagnostic[LIST_OVERRIDE].visible = diagnostic[LIST_OVERRIDE].drawn = 1;
    diagnostic[LIST_OVERRIDE].font = *rowHeight;
    diagnostic[LIST_OVERRIDE].align = *gap;
    memcpy(diagnostic[LIST_OVERRIDE].final, rect, 4 * sizeof rect[0]);
#endif
}

int PortraitOverrides_FontScale(unsigned ordinal)
{
    return value_for(ordinal, FONT_SCALE, 100);
}

int PortraitOverrides_EntryVisible(unsigned ordinal)
{
    return value_for(ordinal, VISIBLE, 1);
}

int PortraitOverrides_Order(unsigned ordinal)
{
    return value_for(ordinal, ORDER, ordinal);
}

int PortraitOverrides_RowShift(int shift)
{
    const int previous = rowShift;
    rowShift = shift;
    return previous;
}

void PortraitOverrides_DrawSprite(const MenuEntry *entry, unsigned index, int center)
{
    extern uint8_t *_spriteGraphicsPtr;
    SpriteGraphics **table = (SpriteGraphics **)_spriteGraphicsPtr;
    const SpriteGraphics *sprite = table ? table[index] : NULL;
    if (!sprite)
        return;
    const int sx = value_for(entry->ordinal, SPRITE_X, 100);
    const int sy = value_for(entry->ordinal, SPRITE_Y, 100);
    const int w = PortraitScale(sprite->pixWidth, sx);
    const int h = PortraitScale(sprite->nlines, sy);
    const int x = (int16_t)entry->x + (center ? entry->dwWidth / 2 - w / 2 : 0);
    const int y = (int16_t)entry->y + (center ? entry->dwHeight / 2 - h / 2 : 0);
    if (entry->ordinal < MAX_OVERRIDES) {
        const unsigned i = entry->ordinal;
        const int bounds[] = {x, y, w, h};
        memcpy(diagnostic[i].sprite, bounds, sizeof bounds);
        diagnostic[i].hasSprite = 1;
        diagnostic[i].spriteWidth = sprite->pixWidth;
        diagnostic[i].spriteHeight = sprite->nlines;
    }
    PlayerProfile_Face(entry->ordinal, index, x, y, w, h);
    if (sx == 100 && sy == 100) {
        DrawSprite16Pixels(index, x, y);
        return;
    }
    const int pitch = sprite->wquads * 16;
    const uint8_t *pixels = (const uint8_t *)(uintptr_t)sprite->sprData;
    if (!pixels || !w || !h)
        return;
    for (int row = y < 0 ? -y : 0; row < h && row + y < g_portraitMenuHeight; row++) {
        const uint8_t *source = pixels + (row * sprite->nlines / h) * pitch;
        uint8_t *target = g_portraitMenuTarget + (row + y) * PORTRAIT_MENU_WIDTH;
        for (int col = x < 0 ? -x : 0; col < w && col + x < PORTRAIT_MENU_WIDTH; col++) {
            const uint8_t pixel = source[col * sprite->pixWidth / w];
            if (pixel)
                target[col + x] = pixel;
        }
    }
}

int PortraitOverrides_Apply(MenuEntry *entry)
{
    if (!active() || entry->ordinal >= MAX_OVERRIDES)
        return 0;
    const EntryOverride *edit = &entries[entry->ordinal];
    const int component = entry->ordinal >= firstCell && entry->ordinal < firstCell + cellCount;
    if (!edit->mask && !(component && rowShift))
        return 0;
    entry->x = get(edit, X, entry->x) + (component ? rowShift : 0);
    entry->y = component ? entry->y + get(edit, Y, 0) : get(edit, Y, entry->y);
    entry->dwWidth = get(edit, WIDTH, entry->dwWidth);
    entry->dwHeight = get(edit, HEIGHT, entry->dwHeight);
    // Dynamic callbacks still decide if a slot has any data to show.
    if (!get(edit, VISIBLE, 1))
        entry->isInvisible = 1;
    const int align = get(edit, ALIGN, -1);
    if (align >= 0)
        entry->stringFlags = (entry->stringFlags & 0x3fffu) | (align == 1 ? 0x8000u : align == 2 ? 0x4000u : 0);
    const int font = get(edit, FONT, -1);
    if (font >= 0)
        entry->stringFlags = (entry->stringFlags & ~STR_FLAGS_MASK) | (font << 4);
    return 1;
}

void PortraitOverrides_RecordHitbox(const MenuEntry *entry)
{
    const unsigned i = entry->ordinal;
    if (i >= MAX_OVERRIDES || entry != CalcMenuEntryAddress((uint16_t)i))
        return;
    hitboxes[i].active = !entry->isInvisible && !entry->isDisabled && entry->onSelect;
    int *rect = hitboxes[i].rect;
    rect[0] = (int16_t)entry->x + value_for(i, TOUCH_X, 0);
    rect[1] = (int16_t)entry->y + value_for(i, TOUCH_Y, 0);
    rect[2] = value_for(i, TOUCH_W, entry->dwWidth);
    rect[3] = value_for(i, TOUCH_H, entry->dwHeight);
}

int PortraitOverrides_Hitbox(unsigned ordinal, int rect[4])
{
    extern uintptr_t _currentMenuPtr;
    if (hitboxMenu != (const uint8_t *)_currentMenuPtr ||
        ordinal >= MAX_OVERRIDES || !hitboxes[ordinal].active)
        return 0;
    memcpy(rect, hitboxes[ordinal].rect, sizeof hitboxes[ordinal].rect);
    return 1;
}
#ifdef _WIN32
enum { EDIT_HISTORY = 48 };
static EntryOverride history[EDIT_HISTORY][MAX_OVERRIDES];
static EntryOverride beforeDrag[MAX_OVERRIDES];
static int historyIndex, historyCount;
static int selected = -1, dragging, resizing, resizeTarget = -1, rangeTarget = -1, dragX, dragY;
static unsigned selection[MAX_OVERRIDES], selectionOrder;
static int dragGeometry[MAX_OVERRIDES][4];
static int outlines = 1, pixelZoom, grid = 1;
static int pendingMenu = -1;
static int navigation[128], navigationCount, navigationIndex;
static HWND browser, browserSearch, browserList, inspector, inspectorList, inspectorFields[13];
static HWND alignmentPanel, alignmentMode, alignmentInfo;
static const char *editorStatus = "F1 controls";
static int numberField = -1, numberLength;
static void inspector_update(void);
static char number[8];

static void editor_refresh(void)
{
    enabled = 0;
    for (unsigned i = 0; i < MAX_OVERRIDES; i++)
        enabled |= entries[i].mask != 0;
    original = editorOriginal && enabled;
    reportPending = 1;
    reportFrameReady = 0;
}

static void editor_checkpoint(void)
{
    if (!historyCount) {
        memcpy(history[0], entries, sizeof entries);
        historyCount = 1;
        return;
    }
    if (!memcmp(history[historyIndex], entries, sizeof entries))
        return;
    if (historyIndex == EDIT_HISTORY - 1) {
        memmove(history, history + 1, sizeof history - sizeof history[0]);
        historyIndex--;
    }
    editorDirty = editorEdited = 1;
    memcpy(history[++historyIndex], entries, sizeof entries);
    historyCount = historyIndex + 1;
    editor_refresh();
}

static void editor_value(int ordinal, int field, int value)
{
    EntryOverride *e = &entries[ordinal];
    const int scale = field >= FONT_SCALE && field <= SPRITE_Y;
    const int relativeY = field == Y && standings_cell(loadedName, ordinal);
    const int low = scale ? 25 : field == TOUCH_X || field == TOUCH_Y || relativeY ? -960 : 0;
    const int high = scale ? 400 : field == FONT || field == VISIBLE ? 1 : field == ALIGN ? 2 : 960;
    if (relativeY)
        value -= diagnostic[ordinal].base[Y];
    e->mask |= 1u << field;
    e->value[field] = value < low ? low : value > high ? high : value;
}

/* Replace only the changed JSON token so unrelated menu data stays byte-for-byte intact. */
static int editor_replace(const char *start, const char *end, const char *replacement)
{
    size_t prefix = start - editorJson, suffix = editorJson + editorLength - end;
    size_t n = strlen(replacement), size = prefix + n + suffix;
    if (size > MAX_FILE_SIZE)
        return 0;
    char *result = malloc(size + 1);
    if (!result)
        return 0;
    memcpy(result, editorJson, prefix);
    memcpy(result + prefix, replacement, n);
    memcpy(result + prefix + n, end, suffix);
    result[size] = 0;
    free(editorJson);
    editorJson = result;
    editorLength = (int)size;
    return 1;
}

static int editor_stage(void)
{
    if (!editorEdited)
        return 1;
    if (editorReadOnly || !loadedName || !editorJson)
        return 0;
    const char *map, *object;
    int mapLen, objectLen;
    if (mjson_find(editorJson, editorLength, "$.menus", &map, &mapLen) != MJSON_TOK_OBJECT)
        return 0;
    char path[128];
    snprintf(path, sizeof path, "$.menus.%s", loadedName);
    int present = mjson_find(editorJson, editorLength, path, &object, &objectLen) == MJSON_TOK_OBJECT;
    const char *start = present ? object : map + mapLen - 1;
    const char *end = present ? object + objectLen : start;
    char *replacement = malloc(MAX_FILE_SIZE + 1);
    if (!replacement)
        return 0;
    char *out = replacement;
    if (!present) {
        int ko, kl, vo, vl, vt;
        out += sprintf(out, "%s\n    \"%s\": ",
                       mjson_next(map, mapLen, 0, &ko, &kl, &vo, &vl, &vt) ? "," : "", loadedName);
    }
    *out++ = '{';
    int wrote = 0;
    for (unsigned i = 0; i < MAX_OVERRIDES; i++) {
        if (!entries[i].mask)
            continue;
        if (i == LIST_OVERRIDE)
            out += sprintf(out, "%s\n      \"list\": {", wrote ? "," : "");
        else
            out += sprintf(out, "%s\n      \"%u\": {", wrote ? "," : "", i);
        wrote = 1;
        int separator = 0;
        for (unsigned field = 0; field < sizeof fields / sizeof fields[0]; field++) {
            if (entries[i].mask & (1u << field)) {
                out += sprintf(out, "%s\"%s\": %d", separator ? ", " : "", fields[field], entries[i].value[field]);
                separator = 1;
            }
        }
        *out++ = '}';
    }
    if (wrote)
        out += sprintf(out, "\n    ");
    *out++ = '}';
    *out = 0;
    int ok = editor_replace(start, end, replacement);
    free(replacement);
    if (ok) editorEdited = 0;
    return ok;
}

static int editor_write(const char *path, int checkDisk)
{
    if (!editor_stage() || editorReadOnly || !editorJson)
        return 0;
    WIN32_FILE_ATTRIBUTE_DATA disk;
    int exists = GetFileAttributesExA(path, GetFileExInfoStandard, &disk);
    if (checkDisk && (exists != editorDiskExists || (exists &&
        (CompareFileTime(&disk.ftLastWriteTime, &editorDisk.ftLastWriteTime) ||
         disk.nFileSizeLow != editorDisk.nFileSizeLow || disk.nFileSizeHigh != editorDisk.nFileSizeHigh))))
        return 0;
    int parsed = mjson(editorJson, editorLength, NULL, NULL);
    if (parsed < 0)
        return 0;
    while (parsed < editorLength && isspace((unsigned char)editorJson[parsed]))
        parsed++;
    if (parsed != editorLength)
        return 0;

    char tmp[1024], backup[1024];
    if (snprintf(tmp, sizeof tmp, "%s.%lu.tmp", path, (unsigned long)GetCurrentProcessId()) >= (int)sizeof tmp ||
        snprintf(backup, sizeof backup, "%s.bak", path) >= (int)sizeof backup)
        return 0;
    FILE *out = fopen(tmp, "wb");
    if (!out)
        return 0;
    const int failed = fwrite(editorJson, 1, editorLength, out) != (size_t)editorLength;
    if (fclose(out) || failed || (exists && !CopyFileA(path, backup, FALSE)) ||
        !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove(tmp);
        return 0;
    }
    if (checkDisk) {
        editorDirty = 0;
        editor_disk_state();
    }
    return 1;
}

static int editor_save(void)
{
    return editor_write(g_portraitEditorPath, 1);
}

static void editor_set_height(int value)
{
    if (value < PORTRAIT_MENU_MIN_HEIGHT || value > PORTRAIT_MENU_MAX_HEIGHT || !editorJson)
        return;
    const char *token;
    int size;
    char encoded[16];
    snprintf(encoded, sizeof encoded, "%d", value);
    if (mjson_find(editorJson, editorLength, "$.canvas.height", &token, &size) == MJSON_TOK_NUMBER &&
        editor_replace(token, token + size, encoded)) {
        height = editorHeight = value;
        editorDirty = 1;
        editor_refresh();
    }
}

int PortraitEditor_ConfirmClose(void)
{
    if (dragging)
        editor_checkpoint();
    if (!editorDirty)
        return 1;
    int answer = MessageBoxA(NULL, "Save portrait layout changes before closing?", "SWOS Portrait",
                             MB_YESNOCANCEL | MB_ICONQUESTION);
    if (answer == IDYES && !editor_save()) {
        MessageBoxA(NULL, "Save failed. The editor is still open.", "SWOS Portrait", MB_OK | MB_ICONERROR);
        return 0;
    }
    return answer == IDYES || answer == IDNO;
}

static void editor_title(SDL_Window *window, const char *message)
{
    char title[240];
    editorStatus = message;
    char suffix[144];
    snprintf(suffix, sizeof suffix, "%s%s%s | %d px | %s", editorDirty ? "* " : "",
             loadedName ? loadedName : "SWOS", PortraitPreview_IsFixture() ? " [preview data]" : "",
             editorHeight, message);
    message = suffix;
    if (numberField >= 0)
        snprintf(title, sizeof title, "SWOS Portrait | Entry %d | %s = %s | Enter to apply",
                 selected, fields[numberField], number);
    else if (selected >= 0) {
        const int *r = diagnostic[selected].final;
        snprintf(title, sizeof title, "SWOS Portrait | #%d  x %d  y %d  w %d  h %d  font %d | %s",
                 selected, r[0], r[1], r[2], r[3], diagnostic[selected].font, message);
    } else
        snprintf(title, sizeof title, "SWOS Portrait Editor | %s", message);
    if (strcmp(SDL_GetWindowTitle(window), title))
        SDL_SetWindowTitle(window, title);
}

int PortraitEditor_Selection(void *win, unsigned ordinal, int rect[4])
{
    if (!ordinal) {
        editor_title(win, editorStatus);
        inspector_update();
    }
    if (!outlines || !selection[ordinal] || !diagnostic[ordinal].drawn)
        return 0;
    const unsigned selected = ordinal;
    memcpy(rect, diagnostic[selected].hasSprite ? diagnostic[selected].sprite :
           diagnostic[selected].final, sizeof diagnostic[selected].final);
    if ((rect[2] <= 0 || rect[3] <= 0) && diagnostic[selected].hasText) {
        const int *text = diagnostic[selected].text;
        rect[0] = text[0];
        rect[1] = text[1];
        rect[2] = text[2] - text[0];
        rect[3] = text[3] - text[1];
    }
    return rect[2] > 0 && rect[3] > 0;
}

static int within(const int r[4], int x, int y)
{
    return x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3];
}

static int editor_contains(int i, int x, int y)
{
    if (i == LIST_OVERRIDE || !diagnostic[i].drawn || !diagnostic[i].visible)
        return 0;
    const int *t = diagnostic[i].text;
    const int textBox[] = {t[0], t[1], t[2] - t[0], t[3] - t[1]};
    return within(diagnostic[i].final, x, y) ||
        (diagnostic[i].hasSprite && within(diagnostic[i].sprite, x, y)) ||
        (diagnostic[i].hasText && within(textBox, x, y));
}

static int editor_pick(int x, int y, int cycle)
{
    int top = -1, next = -1, depth = -1, nextDepth = -1;
    for (int i = 0; i < MAX_OVERRIDES; i++) {
        if (!editor_contains(i, x, y))
            continue;
        const int layer = PortraitOverrides_Order(i) * MAX_OVERRIDES + i;
        if (layer > depth) {
            depth = layer;
            top = i;
        }
        if (selected >= 0 && layer < PortraitOverrides_Order(selected) * MAX_OVERRIDES + selected &&
            layer > nextDepth) {
            nextDepth = layer;
            next = i;
        }
    }
    return cycle && next >= 0 ? next : top;
}

enum { REGISTRY_CAPACITY = 384, BROWSER_SEARCH = 140, BROWSER_LIST, BROWSER_OPEN,
       INSPECTOR_LIST, INSPECTOR_APPLY, INSPECTOR_RESET, INSPECTOR_FIELD = 160,
       INSPECTOR_ZOOM = 180, INSPECTOR_HEIGHT, INSPECTOR_GRID, INSPECTOR_TOOL,
       INSPECTOR_ARRANGE, INSPECTOR_EXPORT, INSPECTOR_IMPORT,
       ALIGNMENT_MODE = 200, ALIGNMENT_ACTION };
enum { PANEL_INSPECTOR, PANEL_BROWSER, PANEL_ALIGNMENT };
enum { ALIGN_LEFT, ALIGN_HCENTER, ALIGN_RIGHT, ALIGN_TOP, ALIGN_VCENTER, ALIGN_BOTTOM,
       DISTRIBUTE_H, DISTRIBUTE_V, MATCH_WIDTH, MATCH_HEIGHT };
static const char *const alignmentTools[] = {
    "Align left", "Align horizontal centres", "Align right", "Align top",
    "Align vertical centres", "Align bottom", "Distribute horizontally",
    "Distribute vertically", "Match width", "Match height"
};
static struct {
    char name[64];
    uint8_t *packed;
    int category;
} registry[REGISTRY_CAPACITY];
static int registryCount, activeMenu = -1, reloadPending, panelUpdating;
static HWND inspectorInfo, inspectorTools, inspectorHeight, inspectorGrid;
static WNDPROC listProc, searchProc, inspectorListProc;
static const int propertyFields[] = {
    X, Y, WIDTH, HEIGHT, FONT, ALIGN, VISIBLE, TOUCH_X, TOUCH_Y, TOUCH_W, TOUCH_H, ROW_HEIGHT, ROW_GAP
};
static const char *const groups[] = {
    "Career and finance", "Squad and teams", "Transfers and searches",
    "Competitions and history", "Match and tactics", "Settings", "Other"
};

static void editor_select(int i)
{
    memset(selection, 0, sizeof selection);
    selected = i;
    selectionOrder = 0;
    if (i >= 0)
        selection[i] = ++selectionOrder;
}

static void editor_primary(void)
{
    selected = -1;
    for (int i = 0; i < MAX_OVERRIDES; i++)
        if (selection[i] && (selected < 0 || selection[i] < selection[selected]))
            selected = i;
}

static void editor_include(int i)
{
    if (!selection[i])
        selection[i] = ++selectionOrder;
}

static void inspector_sync_selection(void)
{
    if (!inspectorList)
        return;
    const int count = (int)SendMessageA(inspectorList, LB_GETCOUNT, 0, 0);
    for (int row = 0; row < count; row++) {
        const int ordinal = (int)SendMessageA(inspectorList, LB_GETITEMDATA, row, 0);
        if (ordinal >= 0 && ordinal < MAX_OVERRIDES)
            SendMessageA(inspectorList, LB_SETSEL, selection[ordinal] != 0, row);
    }
}

static void editor_cycle(int direction)
{
    int i = selected < 0 ? (direction > 0 ? -1 : 0) : selected;
    for (unsigned count = 0; count < MAX_OVERRIDES; count++) {
        i = (i + MAX_OVERRIDES + direction) % MAX_OVERRIDES;
        if (diagnostic[i].drawn) {
            editor_select(i);
            break;
        }
    }
}

static void editor_transform(int ordinal, const int rect[4], int dx, int dy, int resize,
                             const EntryOverride *baseline)
{
    const int sw = diagnostic[ordinal].spriteWidth, sh = diagnostic[ordinal].spriteHeight;
    if (resize && diagnostic[ordinal].hasSprite && sw > 0 && sh > 0) {
        if (dx) editor_value(ordinal, SPRITE_X, get(&baseline[ordinal], SPRITE_X, 100) + dx * 100 / sw);
        if (dy) editor_value(ordinal, SPRITE_Y, get(&baseline[ordinal], SPRITE_Y, 100) + dy * 100 / sh);
        return;
    }
    const int field = resize ? WIDTH : X;
    if (dx) editor_value(ordinal, field, rect[field] + dx);
    if (dy) editor_value(ordinal, field + 1, rect[field + 1] + dy);
}

static int category(const char *name)
{
    char lower[64];
    unsigned i;
    for (i = 0; name[i] && i + 1 < sizeof lower; i++)
        lower[i] = (char)tolower((unsigned char)name[i]);
    lower[i] = 0;
    if (strstr(lower,"career") || strstr(lower,"finance") || strstr(lower,"business") || strstr(lower,"job")) return 0;
    if (strstr(lower,"transfer") || strstr(lower,"search") || strstr(lower,"market") || strstr(lower,"offer") || strstr(lower,"buy")) return 2;
    if (strstr(lower,"squad") || strstr(lower,"team") || strstr(lower,"player")) return 1;
    if (strstr(lower,"league") || strstr(lower,"cup") || strstr(lower,"season") || strstr(lower,"contest") ||
        strstr(lower,"winner") || strstr(lower,"result") || strstr(lower,"fixture") || strstr(lower,"competition")) return 3;
    if (strstr(lower,"match") || strstr(lower,"tactic") || strstr(lower,"friendly") || strstr(lower,"stadium")) return 4;
    if (strstr(lower,"options") || strstr(lower,"settings") || strstr(lower,"control") || strstr(lower,"audio") || strstr(lower,"video")) return 5;
    return 6;
}

static void registry_add(const char *name, uint8_t *packed)
{
    if (!name || strlen(name) >= sizeof registry[0].name)
        return;
    for (const char *c = name; *c; c++)
        if (!isalnum((unsigned char)*c) && *c != '_' && *c != '/')
            return;
    for (int i = 0; i < registryCount; i++)
        if (!strcmp(name, registry[i].name))
            return;
    if (registryCount == REGISTRY_CAPACITY)
        return;
    strcpy(registry[registryCount].name, name);
    registry[registryCount].packed = packed;
    registry[registryCount++].category = category(name);
}

static void registry_scan(const char *directory, unsigned depth)
{
    if (depth > 8)
        return;
    char relative[128], where[1024];
    snprintf(relative, sizeof relative, "data_json/menus/%s*", directory);
    const char *pattern = swos_data_path(relative, where, sizeof where);
    WIN32_FIND_DATAA item;
    HANDLE find = FindFirstFileA(pattern, &item);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do {
        if (item.cFileName[0] == '.' || item.cFileName[0] == '_')
            continue;
        char id[128];
        if (snprintf(id, sizeof id, "%s%s", directory, item.cFileName) >= (int)sizeof id - 1)
            continue;
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            strcat(id, "/");
            registry_scan(id, depth + 1);
        } else {
            char *ext = strrchr(id, '.');
            if (ext && !_stricmp(ext, ".json")) {
                *ext = 0;
                registry_add(id, NULL);
            }
        }
    } while (FindNextFileA(find, &item));
    FindClose(find);
}

static void registry_init(void)
{
    if (registryCount)
        return;
    for (int i = 0; i < MenuJson_StaticCount(); i++)
        registry_add(MenuJson_StaticName(i), MenuJson_StaticMenu(i));
    for (unsigned i = 0; ; i++) {
        uint8_t *packed;
        const char *name = PortraitPreview_Extra(i, &packed);
        if (!name)
            break;
        registry_add(name, packed);
    }
    registry_scan("", 0);
    for (int i = 0; loadedName && i < registryCount; i++)
        if (!strcmp(registry[i].name, loadedName))
            activeMenu = i;
    const char *requested = g_portraitStartMenu;
    char last[64], session[1024];
    int size = snprintf(session, sizeof session, "%s.menu", g_portraitEditorPath);
    if (!requested && size > 0 && size < (int)sizeof session) {
        FILE *file = fopen(session, "rb");
        if (file) {
            if (fgets(last, sizeof last, file))
                requested = last;
            fclose(file);
        }
    }
    if (requested)
        for (int i = 0; i < registryCount; i++)
            if (!strcmp(registry[i].name, requested))
                pendingMenu = i;
    const char *report = getenv("SWOS_PORTRAIT_REGISTRY");
    FILE *catalog = report ? fopen(report, "wb") : NULL;
    if (catalog) {
        fputs("identifier\tcategory\tdefinition\n", catalog);
        for (int i = 0; i < registryCount; i++)
            fprintf(catalog, "%s\t%s\t%s\n", registry[i].name, groups[registry[i].category],
                    registry[i].packed ? "packed" : "installed JSON");
        fclose(catalog);
    }
    if (activeMenu >= 0) {
        navigation[0] = activeMenu;
        navigationCount = 1;
    }
}

static int includes(const char *value, const char *needle)
{
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *value; value++)
        if (!_strnicmp(value, needle, n))
            return 1;
    return 0;
}

static void browser_fill(void)
{
    char query[80], label[196], path[128];
    GetWindowTextA(browserSearch, query, sizeof query);
    SendMessageA(browserList, LB_RESETCONTENT, 0, 0);
    for (int g = 0; g < (int)(sizeof groups / sizeof groups[0]); g++) {
        for (int i = 0; i < registryCount; i++) {
            const char *name = registry[i].name, *object;
            int length;
            if (registry[i].category != g || (!includes(name, query) && !includes(groups[g], query)))
                continue;
            snprintf(path, sizeof path, "$.menus.%s", name);
            int overridden = editorJson && mjson_find(editorJson, editorLength, path, &object, &length) == MJSON_TOK_OBJECT;
            if (overridden) {
                int ko, kl, vo, vl, vt;
                overridden = mjson_next(object, length, 0, &ko, &kl, &vo, &vl, &vt) != 0;
            }
            if (i == activeMenu && editorEdited)
                overridden = enabled;
            snprintf(label, sizeof label, "%s  |  %s%s", groups[g], name, overridden ? "  [overrides]" : "");
            LRESULT row = SendMessageA(browserList, LB_ADDSTRING, 0, (LPARAM)label);
            if (row >= 0) {
                SendMessageA(browserList, LB_SETITEMDATA, row, i);
                if (i == activeMenu)
                    SendMessageA(browserList, LB_SETCURSEL, row, 0);
            }
        }
    }
    if (SendMessageA(browserList, LB_GETCURSEL, 0, 0) == LB_ERR)
        SendMessageA(browserList, LB_SETCURSEL, 0, 0);
}

static void browser_open(void)
{
    LRESULT row = SendMessageA(browserList, LB_GETCURSEL, 0, 0);
    if (row == LB_ERR)
        return;
    LRESULT i = SendMessageA(browserList, LB_GETITEMDATA, row, 0);
    if (i < 0 || i >= registryCount)
        return;
    pendingMenu = (int)i;
    ShowWindow(browser, SW_HIDE);
}

static int inspector_supports(int field)
{
    if (selected < 0)
        return 0;
    if (field <= HEIGHT)
        return 1;
    if (selected == LIST_OVERRIDE)
        return field == ROW_HEIGHT || field == ROW_GAP;
    if (field >= ROW_HEIGHT)
        return 0;
    const MenuEntry *entry = CalcMenuEntryAddress((uint16_t)selected);
    if (field >= TOUCH_X && field <= TOUCH_H)
        return entry->onSelect != NULL;
    if (field == FONT || field == ALIGN) {
        if (entry->content == ENTRY_MULTI_LINE_TEXT)
            return field == FONT;
        return entry->content == ENTRY_STRING || entry->content == ENTRY_STRING_TABLE ||
            entry->content == ENTRY_NUMBER;
    }
    return 1;
}

static void inspector_update(void)
{
    if (alignmentInfo && IsWindowVisible(alignmentPanel)) {
        char anchor[100];
        if (selected == LIST_OVERRIDE)
            snprintf(anchor, sizeof anchor, "First selected: Player list");
        else if (selected >= 0)
            snprintf(anchor, sizeof anchor, "First selected: #%d", selected);
        else
            snprintf(anchor, sizeof anchor, "Select elements on the canvas or in the inspector");
        char current[100];
        GetWindowTextA(alignmentInfo, current, sizeof current);
        if (strcmp(anchor, current))
            SetWindowTextA(alignmentInfo, anchor);
    }
    if (!inspector || !IsWindowVisible(inspector))
        return;
    char label[180];
    panelUpdating = 1;
    for (unsigned i = 0; i < sizeof propertyFields / sizeof propertyFields[0]; i++) {
        if (GetFocus() == inspectorFields[i])
            continue;
        int field = propertyFields[i];
        int allowed = inspector_supports(field);
        EnableWindow(inspectorFields[i], allowed);
        if (!allowed) {
            SetWindowTextA(inspectorFields[i], "");
            continue;
        }
        const int *r = diagnostic[selected].final;
        int value = field <= HEIGHT ? r[field] :
            field == FONT || field == ROW_HEIGHT ? diagnostic[selected].font :
            field == VISIBLE ? diagnostic[selected].visible :
            field == TOUCH_W ? get(&entries[selected], field, r[2]) :
            field == TOUCH_H ? get(&entries[selected], field, r[3]) :
            field == TOUCH_X || field == TOUCH_Y ? get(&entries[selected], field, 0) :
            diagnostic[selected].align;
        snprintf(label, sizeof label, "%d", value);
        if (entries[selected].mask & (1u << field))
            snprintf(label + strlen(label), sizeof label - strlen(label), " *");
        char current[48];
        GetWindowTextA(inspectorFields[i], current, sizeof current);
        if (strcmp(current, label))
            SetWindowTextA(inspectorFields[i], label);
    }
    if (selected == LIST_OVERRIDE) {
        snprintf(label, sizeof label, "%s | Player list | * overridden", loadedName);
    } else if (selected >= 0) {
        const MenuEntry *e = CalcMenuEntryAddress((uint16_t)selected);
        const char *type = e->content == ENTRY_SPRITE2 || e->background == ENTRY_SPRITE1 ? "sprite" :
            e->content == ENTRY_STRING ? "text" : e->content == ENTRY_FUNC2 ? "callback" : "box";
        snprintf(label, sizeof label, "%s | #%d %s | * overridden", loadedName, selected, type);
    } else
        snprintf(label, sizeof label, "%s | Select an element", loadedName ? loadedName : "");
    SetWindowTextA(inspectorInfo, label);
    panelUpdating = 0;
}

static void inspector_fill(void)
{
    if (!inspector)
        return;
    SendMessageA(inspectorList, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < MAX_OVERRIDES; i++) {
        if (!diagnostic[i].drawn)
            continue;
        char label[100];
        if (i == LIST_OVERRIDE) snprintf(label, sizeof label, "Player list");
        else snprintf(label, sizeof label, "#%d%s", i, diagnostic[i].visible ? "" : " (hidden)");
        LRESULT row = SendMessageA(inspectorList, LB_ADDSTRING, 0, (LPARAM)label);
        if (row >= 0)
            SendMessageA(inspectorList, LB_SETITEMDATA, row, i);
    }
    inspector_sync_selection();
    inspector_update();
}

static void inspector_apply(int reset)
{
    if (selected < 0)
        return;
    for (unsigned i = 0; i < sizeof propertyFields / sizeof propertyFields[0]; i++) {
        int field = propertyFields[i];
        if (!IsWindowEnabled(inspectorFields[i]))
            continue;
        char text[24], *end;
        GetWindowTextA(inspectorFields[i], text, sizeof text);
        long value = strtol(text, &end, 10);
        if (reset ? !*text : end != text && !*end && value >= -960 && value <= 960) {
            if (reset)
                entries[selected].mask &= ~(1u << field);
            else
                editor_value(selected, field, (int)value);
        }
    }
    editor_checkpoint();
    inspector_update();
}

static void arrange(int tool)
{
    if (tool < ALIGN_LEFT || tool > MATCH_HEIGHT || selected < 0 || dragging)
        return;
    const int distribute = tool == DISTRIBUTE_H || tool == DISTRIBUTE_V;
    const int match = tool == MATCH_WIDTH || tool == MATCH_HEIGHT;
    const int axis = tool == DISTRIBUTE_V || tool == MATCH_HEIGHT ||
        (tool >= ALIGN_TOP && tool <= ALIGN_BOTTOM);
    int list[MAX_OVERRIDES], count = 0, lo = INT_MAX, hi = INT_MIN;
    const int *anchor = diagnostic[selected].final;
    for (int i = 0; i < MAX_OVERRIDES; i++) {
        if (!selection[i] || !diagnostic[i].drawn)
            continue;
        const int *r = diagnostic[i].final;
        if (r[axis] < lo) lo = r[axis];
        if (r[axis] + r[axis + 2] > hi) hi = r[axis] + r[axis + 2];
        int at = count++;
        while (at && diagnostic[list[at - 1]].final[axis] > r[axis]) {
            list[at] = list[at - 1];
            at--;
        }
        list[at] = i;
    }
    if (count < (distribute ? 3 : 2))
        return;
    editor_checkpoint();
    if (distribute) {
        int position = diagnostic[list[0]].final[axis] + diagnostic[list[0]].final[axis + 2];
        int space = diagnostic[list[count - 1]].final[axis] - position;
        for (int i = 1; i < count - 1; i++)
            space -= diagnostic[list[i]].final[axis + 2];
        for (int i = 1; i < count - 1; i++) {
            const int *rect = diagnostic[list[i]].final;
            const int next = position + space * i / (count - 1);
            if (next != rect[axis])
                editor_value(list[i], axis, next);
            position += rect[axis + 2];
        }
    } else {
        const int boundingBox = alignmentMode &&
            SendMessageA(alignmentMode, CB_GETCURSEL, 0, 0) == 1;
        if (!boundingBox) {
            lo = anchor[axis];
            hi = lo + anchor[axis + 2];
        }
        const int field = match ? axis + 2 : axis;
        for (int i = 0; i < count; i++) {
            if (list[i] == selected && (match || !boundingBox))
                continue;
            const int *rect = diagnostic[list[i]].final;
            int next = lo;
            if (match)
                next = anchor[field];
            else if (tool == ALIGN_RIGHT || tool == ALIGN_BOTTOM)
                next = hi - rect[axis + 2];
            else if (tool == ALIGN_HCENTER || tool == ALIGN_VCENTER)
                next = lo + (hi - lo - rect[axis + 2]) / 2;
            if (next != rect[field])
                editor_value(list[i], field, next);
        }
    }
    editor_checkpoint();
    inspector_update();
}

static LRESULT CALLBACK browser_child(HWND win, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_KEYDOWN && w == VK_RETURN) {
        browser_open();
        return 0;
    }
    if (msg == WM_KEYDOWN && w == VK_ESCAPE) {
        ShowWindow(browser, SW_HIDE);
        return 0;
    }
    if (win == browserSearch && msg == WM_KEYDOWN && w == VK_DOWN) {
        SetFocus(browserList);
        return 0;
    }
    return CallWindowProcA(win == browserList ? listProc : searchProc, win, msg, w, l);
}

static int import_preset(const char *path)
{
    SDL_RWops *file = SDL_RWFromFile(path, "rb");
    if (!file)
        return 0;
    Sint64 len = SDL_RWsize(file);
    char *incoming = len > 0 && len <= MAX_FILE_SIZE ? malloc((size_t)len + 1) : NULL;
    int read = incoming && SDL_RWread(file, incoming, 1, (size_t)len) == (size_t)len;
    SDL_RWclose(file);
    if (!read) {
        free(incoming);
        return 0;
    }
    incoming[len] = 0;
    char *previous = editorJson;
    int previousLength = editorLength;
    EntryOverride snapshot[MAX_OVERRIDES];
    memcpy(snapshot, entries, sizeof entries);
    editorJson = incoming;
    editorLength = (int)len;
    extern uint8_t _currentMenu[];
    if (!loadedName || !read_layout(path, loadedName, ((Menu *)_currentMenu)->numEntries, 0)) {
        editorJson = previous;
        editorLength = previousLength;
        memcpy(entries, snapshot, sizeof entries);
        free(incoming);
        return 0;
    }
    source = g_portraitEditorPath;
    free(previous);
    editorReadOnly = editorEdited = 0;
    editorDirty = 1;
    editorHeight = height;
    historyCount = historyIndex = 0;
    editor_checkpoint();
    editor_refresh();
    return 1;
}

static WNDPROC numberProc;
static int inspector_alignment_key(UINT msg, WPARAM key)
{
    if (msg != WM_KEYDOWN || key != VK_F7)
        return 0;
    SDL_Event event = {0};
    event.type = SDL_KEYDOWN;
    event.key.keysym.sym = SDLK_F7;
    event.key.keysym.mod = GetKeyState(VK_SHIFT) < 0 ? KMOD_SHIFT : KMOD_NONE;
    SDL_PushEvent(&event);
    return 1;
}

static LRESULT CALLBACK inspector_list_keys(HWND win, UINT msg, WPARAM w, LPARAM l)
{
    if (inspector_alignment_key(msg, w))
        return 0;
    return CallWindowProcA(inspectorListProc, win, msg, w, l);
}

static LRESULT CALLBACK inspector_number(HWND win, UINT msg, WPARAM w, LPARAM l)
{
    if (inspector_alignment_key(msg, w))
        return 0;
    if (msg == WM_KEYDOWN && w == VK_TAB) {
        for (int i = 0; i < 13; i++) {
            if (inspectorFields[i] != win) continue;
            const int step = GetKeyState(VK_SHIFT) < 0 ? 12 : 1;
            for (int j = 1; j <= 13; j++) {
                HWND next = inspectorFields[(i + j * step) % 13];
                if (IsWindowEnabled(next)) {
                    SetFocus(next);
                    SendMessageA(next, EM_SETSEL, 0, -1);
                    break;
                }
            }
            break;
        }
        return 0;
    }
    if (msg == WM_KEYDOWN && w == VK_RETURN) {
        inspector_apply(0);
        SetFocus(inspectorList);
        return 0;
    }
    return CallWindowProcA(numberProc, win, msg, w, l);
}

static LRESULT CALLBACK panel_proc(HWND win, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_CLOSE) {
        ShowWindow(win, SW_HIDE);
        return 0;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(w), event = HIWORD(w);
        if (id == BROWSER_SEARCH && event == EN_CHANGE && browserList) browser_fill();
        if (id == BROWSER_OPEN || (id == BROWSER_LIST && event == LBN_DBLCLK)) browser_open();
        if (id == INSPECTOR_LIST && event == LBN_SELCHANGE) {
            const int count = (int)SendMessageA(inspectorList, LB_GETCOUNT, 0, 0);
            const int caret = (int)SendMessageA(inspectorList, LB_GETCARETINDEX, 0, 0);
            for (int i = 0; i < count; i++) {
                const int row = caret >= 0 && caret < count ? (caret + i) % count : i;
                const int ordinal = (int)SendMessageA(inspectorList, LB_GETITEMDATA, row, 0);
                if (ordinal < 0 || ordinal >= MAX_OVERRIDES)
                    continue;
                if (SendMessageA(inspectorList, LB_GETSEL, row, 0) > 0)
                    editor_include(ordinal);
                else
                    selection[ordinal] = 0;
            }
            editor_primary();
            inspector_update();
        }
        if (id >= INSPECTOR_FIELD && id < INSPECTOR_FIELD + 13 && event == EN_CHANGE &&
            !panelUpdating && selected >= 0 && GetFocus() == (HWND)l) {
            char text[24], *end;
            GetWindowTextA((HWND)l, text, sizeof text);
            long value = strtol(text, &end, 10);
            if (end != text && !*end && value >= -960 && value <= 960) {
                editor_value(selected, propertyFields[id - INSPECTOR_FIELD], (int)value);
                editor_checkpoint();
            }
        }
        if (id == INSPECTOR_APPLY || id == INSPECTOR_RESET) inspector_apply(id == INSPECTOR_RESET);
        if (id == INSPECTOR_ZOOM) pixelZoom = !pixelZoom;
        if (id == INSPECTOR_ARRANGE) arrange((int)SendMessageA(inspectorTools, CB_GETCURSEL, 0, 0));
        if (id >= ALIGNMENT_ACTION && id < ALIGNMENT_ACTION + MATCH_HEIGHT + 1)
            arrange(id - ALIGNMENT_ACTION);
        if (id == INSPECTOR_ARRANGE ||
            (id >= ALIGNMENT_ACTION && id < ALIGNMENT_ACTION + MATCH_HEIGHT + 1)) {
            HWND owner = GetWindow(win, GW_OWNER);
            if (owner)
                SetActiveWindow(owner);
        }
        if (id == INSPECTOR_HEIGHT || id == INSPECTOR_GRID) {
            char text[16];
            GetWindowTextA(id == INSPECTOR_HEIGHT ? inspectorHeight : inspectorGrid, text, sizeof text);
            int value = atoi(text);
            if (id == INSPECTOR_HEIGHT) editor_set_height(value);
            else if (value >= 1 && value <= 128) grid = value;
        }
        if (id == INSPECTOR_EXPORT || id == INSPECTOR_IMPORT) {
            char file[1024];
            int size = snprintf(file, sizeof file, "%s.preset.json", g_portraitEditorPath);
            if (size < 0 || size >= (int)sizeof file)
                return 0;
            if (id == INSPECTOR_IMPORT && editorDirty &&
                MessageBoxA(win, "Replace the unsaved layout with this preset?", "SWOS Portrait",
                            MB_YESNO | MB_ICONWARNING) != IDYES)
                return 0;
            int ok = id == INSPECTOR_EXPORT ? editor_write(file, 0) : import_preset(file);
            MessageBoxA(win, ok ? file : "Preset operation failed.", "SWOS Portrait", MB_OK);
            inspector_update();
        }
        return 0;
    }
    return DefWindowProcA(win, msg, w, l);
}

static HWND control(HWND parent, const char *type, const char *text, DWORD style,
                    int x, int y, int w, int h, int id)
{
    HWND child = CreateWindowExA(0, type, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                 parent, (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    return child;
}

static void editor_show_panel(SDL_Window *window, int kind)
{
    static int registered;
    if (!registered) {
        WNDCLASSA cls = {0};
        cls.lpfnWndProc = panel_proc;
        cls.hInstance = GetModuleHandleA(NULL);
        cls.hCursor = LoadCursor(NULL, IDC_ARROW);
        cls.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        cls.lpszClassName = "SWOSPortraitPanel";
        registered = RegisterClassA(&cls) != 0;
    }
    if (!registered) return;
    const int chooseMenu = kind == PANEL_BROWSER;
    const int align = kind == PANEL_ALIGNMENT;
    HWND *panel = align ? &alignmentPanel : chooseMenu ? &browser : &inspector;
    if (!*panel) {
        SDL_SysWMinfo native;
        SDL_VERSION(&native.version);
        HWND owner = SDL_GetWindowWMInfo(window, &native) ? native.info.win.window : NULL;
        *panel = CreateWindowExA(WS_EX_TOOLWINDOW, "SWOSPortraitPanel",
            align ? "Align and Distribute" : chooseMenu ? "SWOS Menu Browser" : "SWOS Element Inspector",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT,
            align ? 490 : chooseMenu ? 630 : 490, align ? 320 : chooseMenu ? 580 : 585,
            owner, NULL, GetModuleHandleA(NULL), NULL);
        if (!*panel) return;
        if (align) {
            control(*panel, "STATIC", "Align relative to", 0, 12, 15, 135, 22, 0);
            alignmentMode = control(*panel, "COMBOBOX", "", CBS_DROPDOWNLIST,
                                    152, 11, 295, 100, ALIGNMENT_MODE);
            SendMessageA(alignmentMode, CB_ADDSTRING, 0, (LPARAM)"First selected element");
            SendMessageA(alignmentMode, CB_ADDSTRING, 0, (LPARAM)"Selection bounding box");
            SendMessageA(alignmentMode, CB_SETCURSEL, 0, 0);
            for (unsigned i = 0; i < sizeof alignmentTools / sizeof alignmentTools[0]; i++)
                control(*panel, "BUTTON", alignmentTools[i], 0, 12 + (i % 2) * 222,
                        48 + (i / 2) * 43, 213, 33, ALIGNMENT_ACTION + i);
            alignmentInfo = control(*panel, "STATIC", "", 0, 12, 262, 435, 22, 0);
        } else if (chooseMenu) {
            control(browser, "STATIC", "Search by menu name or category", 0, 12, 10, 540, 20, 0);
            browserSearch = control(browser, "EDIT", "", WS_BORDER | ES_AUTOHSCROLL, 12, 32, 580, 25, BROWSER_SEARCH);
            browserList = control(browser, "LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 12, 65, 580, 420, BROWSER_LIST);
            control(browser, "BUTTON", "Open menu", 0, 12, 493, 140, 30, BROWSER_OPEN);
            listProc = (WNDPROC)SetWindowLongPtrA(browserList, GWLP_WNDPROC, (LONG_PTR)browser_child);
            searchProc = (WNDPROC)SetWindowLongPtrA(browserSearch, GWLP_WNDPROC, (LONG_PTR)browser_child);
        } else {
            inspectorInfo = control(inspector, "STATIC", "", 0, 10, 10, 440, 22, 0);
            inspectorList = control(inspector, "LISTBOX", "", LBS_NOTIFY | LBS_EXTENDEDSEL | WS_BORDER | WS_VSCROLL,
                                    10, 37, 150, 330, INSPECTOR_LIST);
            inspectorListProc = (WNDPROC)SetWindowLongPtrA(inspectorList, GWLP_WNDPROC,
                                                         (LONG_PTR)inspector_list_keys);
            for (unsigned i = 0; i < sizeof propertyFields / sizeof propertyFields[0]; i++) {
                control(inspector, "STATIC", fields[propertyFields[i]], 0, 175, 38 + 27*i, 94, 22, 0);
                inspectorFields[i] = control(inspector, "EDIT", "", WS_BORDER, 270, 37 + 27*i, 145, 23, INSPECTOR_FIELD+i);
                numberProc = (WNDPROC)SetWindowLongPtrA(inspectorFields[i], GWLP_WNDPROC, (LONG_PTR)inspector_number);
            }
            control(inspector, "BUTTON", "Apply edited fields", 0, 170, 395, 140, 25, INSPECTOR_APPLY);
            control(inspector, "BUTTON", "Reset cleared fields", 0, 313, 395, 140, 25, INSPECTOR_RESET);
            inspectorTools = control(inspector, "COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 10, 430, 215, 180, INSPECTOR_TOOL);
            for (unsigned i = 0; i < sizeof alignmentTools / sizeof alignmentTools[0]; i++)
                SendMessageA(inspectorTools, CB_ADDSTRING, 0, (LPARAM)alignmentTools[i]);
            SendMessageA(inspectorTools, CB_SETCURSEL, 0, 0);
            control(inspector, "BUTTON", "Arrange selection", 0, 237, 430, 175, 25, INSPECTOR_ARRANGE);
            inspectorHeight = control(inspector, "EDIT", "800", WS_BORDER | ES_NUMBER, 10, 465, 65, 24, 0);
            control(inspector, "BUTTON", "Canvas height", 0, 80, 465, 120, 24, INSPECTOR_HEIGHT);
            inspectorGrid = control(inspector, "EDIT", "1", WS_BORDER | ES_NUMBER, 218, 465, 60, 24, 0);
            control(inspector, "BUTTON", "Grid spacing", 0, 282, 465, 130, 24, INSPECTOR_GRID);
            control(inspector, "BUTTON", "Fit / 100%", 0, 10, 500, 120, 25, INSPECTOR_ZOOM);
            control(inspector, "BUTTON", "Export preset", 0, 145, 500, 120, 25, INSPECTOR_EXPORT);
            control(inspector, "BUTTON", "Import preset", 0, 278, 500, 120, 25, INSPECTOR_IMPORT);
        }
    }
    if (chooseMenu) {
        registry_init();
        browser_fill();
    }
    ShowWindow(*panel, SW_SHOW);
    SetForegroundWindow(*panel);
    if (chooseMenu) SetFocus(browserSearch);
    else if (!align) inspector_fill();
}

static void editor_reload(void)
{
    if (editorDirty && MessageBoxA(NULL, "Discard all unsaved layout changes and reload from disk?",
                                   "SWOS Portrait", MB_YESNO | MB_ICONWARNING) != IDYES)
        return;
    editorLoaded = editorDirty = editorEdited = editorHeight = 0;
    free(editorJson);
    editorJson = NULL;
    reloadPending = 1;
}

int PortraitEditor_PixelZoom(void) { return pixelZoom; }

static void editor_activate_menu(uint8_t *menu)
{
    if (dragging) {
        dragging = 0;
        SDL_CaptureMouse(SDL_FALSE);
    }
    numberField = -1;
    historyIndex = historyCount = 0;
    editor_select(-1);
    /* ActivateMenu presents a frame and can pump Win32 input. Remove the
     * old inspector ordinals before the shared menu buffer is unpacked. */
    if (inspectorList)
        SendMessageA(inspectorList, LB_RESETCONTENT, 0, 0);
    inspector_update();
    ActivateMenu(menu);
    inspector_fill();
}

void PortraitEditor_Tick(void)
{
    registry_init();
    if (reloadPending) {
        reloadPending = 0;
        extern uintptr_t _currentMenuPtr;
        editor_activate_menu((uint8_t *)_currentMenuPtr);
    }
    if (pendingMenu < 0)
        return;
    int next = pendingMenu;
    pendingMenu = -1;
    if (next == activeMenu || !editor_stage())
        return;
    uint8_t *menu = registry[next].packed ? registry[next].packed : MenuJson_Load(registry[next].name);
    if (!menu) {
        editorStatus = "Menu definition unavailable";
        return;
    }
    registry[next].packed = menu;
    activeMenu = next;
    char session[1024];
    int size = snprintf(session, sizeof session, "%s.menu", g_portraitEditorPath);
    if (size > 0 && size < (int)sizeof session) {
        FILE *file = fopen(session, "wb");
        if (file) {
            fputs(registry[next].name, file);
            fclose(file);
        }
    }
    if (!navigationCount || navigation[navigationIndex] != next) {
        if (navigationIndex == (int)(sizeof navigation / sizeof navigation[0]) - 1) {
            memmove(navigation, navigation + 1, sizeof navigation - sizeof navigation[0]);
            navigationIndex--;
        }
        navigation[++navigationIndex] = next;
        navigationCount = navigationIndex + 1;
    }
    editor_activate_menu(menu);
}

int PortraitEditor_Event(void *win, const void *event)
{
    SDL_Window *window = win;
    const SDL_Event *ev = event;
    if (!Platform_PortraitMenuActive())
        return 0;
    if (!historyCount)
        editor_checkpoint();
    if (ev->type == SDL_WINDOWEVENT && ev->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
        dragging = 0;
        SDL_CaptureMouse(SDL_FALSE);
        editor_checkpoint();
    }
    if (ev->type == SDL_MOUSEBUTTONDOWN) {
        int x, y;
        if (Platform_MouseToPicture(ev->button.x, ev->button.y, &x, &y)) {
            if (ev->button.which == PORTRAIT_REPLAY_MOUSE)
                PORTRAIT_LOG("editor input outside viewport window=%d,%d", ev->button.x, ev->button.y);
            return 1;
        }
        const int cycle = ev->button.button == SDL_BUTTON_RIGHT;
        const SDL_Keymod modifiers = SDL_GetModState();
        const int target = !cycle && !(modifiers & (KMOD_CTRL | KMOD_SHIFT)) &&
            selected >= 0 && editor_contains(selected, x, y) ? selected : editor_pick(x, y, cycle);
        if (ev->button.which == PORTRAIT_REPLAY_MOUSE)
            PORTRAIT_LOG("editor input select=%d logical=%d,%d", target, x, y);
        const int wasSelected = target >= 0 && selection[target];
        const int toggle = !cycle && (modifiers & KMOD_CTRL);
        if (toggle && target >= 0) {
            if (selection[target])
                selection[target] = 0;
            else
                editor_include(target);
            editor_primary();
        }
        rangeTarget = ev->button.button == SDL_BUTTON_LEFT && !toggle &&
            (modifiers & KMOD_SHIFT) && target >= 0 && selected >= 0 && selected != LIST_OVERRIDE
            ? target : -1;
        if (!toggle && rangeTarget < 0 && (cycle || target < 0 || !selection[target])) {
            editor_select(target);
        }
        inspector_sync_selection();
        inspector_update();
        if (!toggle && selected >= 0 && target >= 0 && ev->button.button == SDL_BUTTON_LEFT) {
            dragging = 1;
            resizing = !!(modifiers & KMOD_SHIFT);
            resizeTarget = resizing && !wasSelected ? target : -1;
            dragX = x;
            dragY = y;
            for (int i = 0; i < MAX_OVERRIDES; i++)
                memcpy(dragGeometry[i], diagnostic[i].final, sizeof dragGeometry[i]);
            memcpy(beforeDrag, entries, sizeof entries);
            if (ev->button.which != PORTRAIT_REPLAY_MOUSE)
                SDL_CaptureMouse(SDL_TRUE);
        }
        editor_title(window, "F1 controls");
        return 1;
    }
    if (ev->type == SDL_MOUSEMOTION && dragging) {
        int x, y;
        if (!Platform_MouseToPicture(ev->motion.x, ev->motion.y, &x, &y)) {
            if (ev->motion.which == PORTRAIT_REPLAY_MOUSE)
                PORTRAIT_LOG("editor input drag logical=%d,%d", x, y);
            memcpy(entries, beforeDrag, sizeof entries);
            if (x != dragX || y != dragY) {
                rangeTarget = -1;
                if (resizeTarget >= 0) {
                    editor_select(resizeTarget);
                    resizeTarget = -1;
                    inspector_sync_selection();
                    inspector_update();
                }
                for (int i = 0; i < MAX_OVERRIDES; i++) {
                    if (!selection[i])
                        continue;
                    int dx = x - dragX, dy = y - dragY;
                    if (grid > 1) {
                        dx = (dx >= 0 ? dx + grid / 2 : dx - grid / 2) / grid * grid;
                        dy = (dy >= 0 ? dy + grid / 2 : dy - grid / 2) / grid * grid;
                    }
                    editor_transform(i, dragGeometry[i], dx, dy, resizing, beforeDrag);
                }
            }
            editor_refresh();
        }
        return 1;
    }
    if (ev->type == SDL_MOUSEBUTTONUP) {
        if (dragging && rangeTarget >= 0 && selected >= 0) {
            const int first = selected < rangeTarget ? selected : rangeTarget;
            const int last = selected > rangeTarget ? selected : rangeTarget;
            for (int i = first; i <= last; i++)
                if (diagnostic[i].drawn && diagnostic[i].visible)
                    editor_include(i);
            inspector_sync_selection();
            inspector_update();
        }
        rangeTarget = -1;
        dragging = 0;
        SDL_CaptureMouse(SDL_FALSE);
        editor_checkpoint();
        editor_title(window, "F1 controls");
        return 1;
    }
    if (ev->type == SDL_MOUSEWHEEL) {
        MenuPortrait_ScrollPlayers(ev->wheel.y < 0 ? 1 : -1);
        return 1;
    }
    if (ev->type != SDL_KEYDOWN)
        return ev->type == SDL_KEYUP || ev->type == SDL_TEXTINPUT;
    if (dragging)
        return 1;
    const SDL_Keycode key = ev->key.keysym.sym;
    const int ctrl = ev->key.keysym.mod & KMOD_CTRL;
    const int shift = ev->key.keysym.mod & KMOD_SHIFT;
    const int alt = ev->key.keysym.mod & KMOD_ALT;
    if (numberField >= 0) {
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            if (key != SDLK_ESCAPE && numberLength && selected >= 0 &&
                (selected != LIST_OVERRIDE || numberField <= HEIGHT))
                editor_value(selected, numberField, atoi(number));
            numberField = -1;
        } else if (key == SDLK_BACKSPACE && numberLength) {
            number[--numberLength] = 0;
        } else if (key >= SDLK_0 && key <= SDLK_9 && numberLength < 3) {
            number[numberLength++] = '0' + key - SDLK_0;
            number[numberLength] = 0;
        }
    } else if (key == SDLK_F2 || key == SDLK_F3) {
        editor_show_panel(window, key == SDLK_F2 ? PANEL_BROWSER : PANEL_INSPECTOR);
    } else if (key == SDLK_F4) {
        outlines = !outlines;
    } else if (key == SDLK_F5) {
        if (shift || !editorDirty)
            editor_reload();
        else
            editor_refresh();
    } else if (key == SDLK_F6) {
        static const int presets[] = {640, 720, 800, 960};
        unsigned i = 0;
        while (i < sizeof presets / sizeof presets[0] && presets[i] <= editorHeight)
            i++;
        editor_set_height(presets[i % (sizeof presets / sizeof presets[0])]);
    } else if (key == SDLK_F7) {
        if (shift)
            pixelZoom = !pixelZoom;
        else
            editor_show_panel(window, PANEL_ALIGNMENT);
    } else if (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN) {
        MenuPortrait_ScrollPlayers(key == SDLK_PAGEUP ? -1 : 1);
    } else if (key == SDLK_TAB) {
        editor_cycle(shift ? -1 : 1);
    } else if (ctrl && key == SDLK_a) {
        for (int i = 0; i < LIST_OVERRIDE; i++)
            if (diagnostic[i].drawn)
                editor_include(i);
        selection[LIST_OVERRIDE] = 0;
        editor_primary();
    } else if (key == SDLK_ESCAPE) {
        editor_select(-1);
    } else if (alt && (key == SDLK_LEFT || key == SDLK_RIGHT) && ((!shift && selected < 0) || ctrl)) {
        int next = navigationIndex + (key == SDLK_LEFT ? -1 : 1);
        if (next >= 0 && next < navigationCount) {
            navigationIndex = next;
            pendingMenu = navigation[next];
        }
    } else if (key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_UP || key == SDLK_DOWN) {
        const int step = alt ? (shift ? 5 : 1) : ctrl ? 10 : shift ? 5 : 1;
        const int dx = key == SDLK_LEFT ? -step : key == SDLK_RIGHT ? step : 0;
        const int dy = key == SDLK_UP ? -step : key == SDLK_DOWN ? step : 0;
        for (int i = 0; i < MAX_OVERRIDES; i++)
            if (selection[i])
                editor_transform(i, diagnostic[i].final, dx, dy, alt, entries);
    } else if (key == SDLK_F1) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "SWOS Portrait Editor",
            "F2 menus | F3 inspector | F4 outlines | F5 refresh | F6 canvas | F7 align\n"
            "Shift+F7 toggles zoom. Ctrl+click toggles entries. Shift+click adds a range.\n"
            "Shift+F5 reloads from disk.\n"
            "Arrows move; Shift 5, Ctrl 10. Alt+arrows resize; Alt+Shift resizes by 5.\n"
            "Tab selects; Ctrl+A selects all; Escape clears. Alt+Left/Right navigate with no selection.\n"
            "Click to select. Drag to move. Shift+drag to resize. Right-click to cycle overlapping entries.\n"
            "X/Y/W/H set geometry. F sets font (0 small, 1 large). G sets glyph scale.\n"
            "U/I set sprite width/height scale. Type a value, then press Enter.\n"
            "Ctrl+Z / Ctrl+Y undo/redo. Delete resets the entry. Shift+Delete resets the menu.\n"
            "Ctrl+S saves the portrait JSON. Close the window to exit.", window);
    } else if (ctrl && key == SDLK_s) {
        editor_title(window, editor_save() ? "Saved" : "Save failed");
        return 1;
    } else if (ctrl && (key == SDLK_z || key == SDLK_y)) {
        const int next = historyIndex + (key == SDLK_z && !shift ? -1 : 1);
        if (next >= 0 && next < historyCount) {
            editorDirty = editorEdited = 1;
            historyIndex = next;
            memcpy(entries, history[next], sizeof entries);
            editor_refresh();
        }
    } else if (key == SDLK_DELETE && (shift || selected >= 0)) {
        if (MessageBoxA(NULL, shift ? "Clear all overrides for this menu?" :
                        "Clear overrides for the selected elements?", "SWOS Portrait",
                        MB_YESNO | MB_ICONQUESTION) == IDYES)
            for (int i = 0; i < MAX_OVERRIDES; i++)
                if (shift || selection[i])
                    memset(&entries[i], 0, sizeof entries[i]);
    } else if (selected >= 0) {
        switch (key) {
        case SDLK_x: numberField = X; break;
        case SDLK_y: numberField = Y; break;
        case SDLK_w: numberField = WIDTH; break;
        case SDLK_h: numberField = HEIGHT; break;
        case SDLK_f: numberField = FONT; break;
        case SDLK_g: numberField = FONT_SCALE; break;
        case SDLK_u: numberField = SPRITE_X; break;
        case SDLK_i: numberField = SPRITE_Y; break;
        }
        numberLength = 0;
        number[0] = 0;
    }
    editor_checkpoint();
    inspector_sync_selection();
    inspector_update();
    editor_title(window, "F1 controls");
    return 1;
}
#endif

#endif
