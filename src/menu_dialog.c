/*
 * menu_dialog.c -- a dialog drawn by the game (include/menu_dialog.h): the JSON-only menu
 * openswos/menuDialog (docs/MENUS.md section 10) -- a header, four button entries -- filled in
 * by its onInit (the title, the buttons used, where they stand, their neighbours) and the text
 * drawn by its onDraw, wrapped to the screen, under the header.
 *
 * The menu font has capitals, digits and . , : - ! only: the text is shown in capitals, its
 * brackets as dashes and its quotes and apostrophes left out, so a caller can write it as it
 * would for the OS's message box. SDL builds.
 */
#include "menu_dialog.h"
#include "portrait_menu.h"

#ifdef SWOS_SDL_BUILD

#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "text_render.h"        /* GetTextWidth, DrawMenuTextCentered */
#include "mod_api.h"            /* ModApi_MenuText / Visible / Nav / Select / SetMenuEntryRect */
#include "player_face3.h"
#include "sprites.h"
#include "blitter.h"

#include <stdio.h>
#include <string.h>

#define DIALOG_MENU "openswos/menuDialog"
#define PROFILE_MENU "openswos/playerProfile"
#define SEASON_MENU "openswos/seasonLoading"

enum { D_HEADER, D_BUTTON0, D_PROFILE_TEXT = 5 };   /* menuDialog.json's entries: the header, then the four buttons */
enum { PROFILE_PREV = 1, PROFILE_NEXT, PROFILE_EXIT, PROFILE_DETAILS };
enum {
    kTextY = 22,                /* the text's first line, under the header */
    kTextWidth = 300,           /* px a line may take */
    kLine = 9,                  /* px from one line to the next */
    kButtonBottom = 210,        /* the last button's y; the ones before it stand above it */
    kButtonStep = 19,
    kProfilePortraitTop = 72,
    kCareerTableOffset = 103,
    kCareerRowHeight = 15,
    kProfileFooterBottom = 28,
    kProfileFooterHeight = 29,
};

extern void *_charTables[];
extern void  SetExitMenuFlag(void);
extern uint8_t _currentMenu[];
extern uintptr_t _currentMenuPtr;

#ifdef SWOS_NATIVE_PORTRAIT
static int s_portraitTextScroll, s_portraitTextLimit;
#endif

static struct {
    char        title[48];
    char        text[1024];
    const char *button[MENU_DIALOG_MAX_BUTTONS];
    int32_t     count, def, chosen;
} D;

static const MenuDialog_ClubRow *clubRows;
static unsigned clubRowCount, profileSeasonGoals, profilePage, profilePages;
static const MenuDialog_ClubRow *clubTotal;
static const MenuDialog_PlayerDetails *profilePlayer;
static uint8_t *seasonMenu;
static const char *seasonStage;
static uint64_t stageStarted, lastPulse;
static unsigned seasonPulse;
extern uint64_t Platform_NowMs(void);

/* What the menu font can show: capitals; brackets as dashes; quotes left out. */
static void to_menu_font(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    for (; *src && n + 1 < cap; src++) {
        char c = *src;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        else if (c == '(' || c == ')' || c == '[' || c == ']')
            c = '-';
        else if (c == '\'' || c == '"')
            continue;
        else if (c == '\n')
            c = '|';
        dst[n++] = c;
    }
    dst[n] = '\0';
}

static void openswosDialog_OnInit(void)
{
    ModApi_MenuText(D_HEADER, D.title);
    for (int32_t i = 0; i < MENU_DIALOG_MAX_BUTTONS; i++) {
        const int32_t e = D_BUTTON0 + i, used = i < D.count;
        ModApi_MenuVisible(e, used);
        if (!used)
            continue;
        ModApi_MenuText(e, D.button[i]);
        ModApi_SetMenuEntryRect(e, -1, kButtonBottom - (D.count - 1 - i) * kButtonStep, -1, -1);
        ModApi_MenuNav(e, i > 0 ? e - 1 : -1, i + 1 < D.count ? e + 1 : -1);
    }
    if (D.count)
        ModApi_MenuSelect(D_BUTTON0 + (D.def >= 0 && D.def < D.count ? D.def : 0));
}

static void playerProfile_OnInit(void)
{
    const int prev = D.button[0][0] ? PROFILE_PREV : -1;
    const int next = D.button[1][0] ? PROFILE_NEXT : -1;
    ModApi_MenuText(D_HEADER, profilePage == 1 ? "PLAYER PROFILE" : D.title);
    ModApi_MenuVisible(PROFILE_PREV, prev >= 0);
    ModApi_MenuVisible(PROFILE_NEXT, next >= 0);
    ModApi_MenuNav4(PROFILE_PREV, -1, next >= 0 ? next : PROFILE_EXIT, -1, PROFILE_EXIT);
    ModApi_MenuNav4(PROFILE_NEXT, prev, PROFILE_EXIT, -1, PROFILE_EXIT);
    ModApi_MenuNav4(PROFILE_EXIT, next >= 0 ? next : prev, -1, next >= 0 ? next : prev, -1);
    ModApi_MenuSelect(PROFILE_EXIT);
}

/* The text, wrapped ('|' a new paragraph), centred under the header. */
static void draw_text(const MenuEntry *area, int topOffset)
{
    const MenuEntry *header = CalcMenuEntryAddress(D_HEADER);
    const int32_t cx = area ? area->x + area->dwWidth / 2 : header->x + header->dwWidth / 2;
    const int width = area ? area->dwWidth : kTextWidth;
    if (width < 8)
        return;
    int32_t y = area ? area->y + topOffset : header->y + kTextY;
#ifdef SWOS_NATIVE_PORTRAIT
    const int portrait = g_portraitMenuTarget != NULL;
    int firstY = 0, endY = 0;
    if (portrait) {
        firstY = area ? y : header->y + header->dwHeight + 16;
        endY = area ? area->y + area->dwHeight :
            D.count ? CalcMenuEntryAddress(D_BUTTON0)->y - 12 : g_portraitMenuHeight - 28;
        y = firstY - s_portraitTextScroll;
    }
#endif
    const char *p = D.text;
    char line[128];
    while (*p) {
        int32_t n = 0, lastSpace = -1;
        if (*p == '|') {                /* an empty paragraph: half a line more */
            y += kLine / 2 + 1;
            p++;
            continue;
        }
        while (p[n] && p[n] != '|' && n < (int32_t)sizeof line - 1) {
            memcpy(line, p, (size_t)n + 1);
            line[n + 1] = '\0';
            if (GetTextWidth((uint8_t *)line, (uint8_t *)_charTables[0]) > width && n)
                break;
            if (p[n] == ' ')
                lastSpace = n;
            n++;
        }
        if (p[n] && p[n] != '|' && lastSpace > 0)
            n = lastSpace;              /* (break at the last space that fits) */
        memcpy(line, p, (size_t)n);
        line[n] = '\0';
#ifdef SWOS_NATIVE_PORTRAIT
        if (!portrait || (y >= firstY && y + kLine <= endY))
#endif
            DrawMenuTextCentered((uint16_t)cx, (uint16_t)y, 2, (uint8_t *)line, (uint8_t *)_charTables[0]);
        y += kLine;
        p += n;
        while (*p == ' ')
            p++;
        if (*p == '|') {                /* a paragraph ends: the gap, then the next */
            y += kLine / 2 + 1;
            p++;
        }
    }
#ifdef SWOS_NATIVE_PORTRAIT
    if (portrait) {
        s_portraitTextLimit = y + s_portraitTextScroll - endY;
        if (s_portraitTextLimit < 0)
            s_portraitTextLimit = 0;
        if (s_portraitTextScroll > s_portraitTextLimit)
            s_portraitTextScroll = s_portraitTextLimit;
        if (s_portraitTextLimit > 0) {
            char page[16];
            snprintf(page, sizeof page, "%d%%", 100 * s_portraitTextScroll / s_portraitTextLimit);
            DrawMenuTextRightAligned(PORTRAIT_MENU_WIDTH - 28, endY, 7,
                                     (uint8_t *)page, (uint8_t *)_charTables[0]);
        }
    }
#endif
}

static void seasonLoading_OnInit(void)
{
    ModApi_MenuText(D_HEADER, "PREPARING NEW SEASON");
    for (int i = 0; i < MENU_DIALOG_MAX_BUTTONS; ++i)
        ModApi_MenuVisible(D_BUTTON0 + i, 0);
}

static void openswosDialog_OnDraw(void)
{
    if (!profilePlayer && ((const Menu *)_currentMenu)->numEntries <= D_PROFILE_TEXT)
        draw_text(NULL, 0);
}

static unsigned fit_column(uint8_t *label, unsigned width)
{
    size_t length = strlen((const char *)label);
    unsigned pixels = GetTextWidth(label, _charTables[0]);
    while (pixels > width && length) {
        label[--length] = 0;
        pixels = GetTextWidth(label, _charTables[0]);
    }
    return pixels;
}

static void draw_column(const char *text, unsigned anchor, unsigned y, unsigned width,
                        int rightAligned, int heading)
{
    uint8_t label[32];
    to_menu_font((char *)label, sizeof label, text);
    const unsigned pixels = fit_column(label, width);
    DrawMenuTextRightAligned(rightAligned ? anchor : anchor + pixels, y,
                             heading ? 7 : 2, label, _charTables[0]);
}

static void draw_player_details(const MenuEntry *entry)
{
    const unsigned x = entry->x, y = entry->y, width = entry->dwWidth;
    const unsigned center = x + width / 2;
    uint8_t name[24], age[20];
    to_menu_font((char *)name, sizeof name, profilePlayer->name);
    snprintf((char *)age, sizeof age, "AGE %s", profilePlayer->age);
    if (profilePage > 1)
        return;
    if (width >= 12) {
        const unsigned nameWidth = fit_column(name, width - 12);
        const unsigned left = x + (width - nameWidth - 12) / 2;
        DrawSprite16Pixels(Face_MenuIcon(profilePlayer->face), left, y);
        DrawMenuText(left + 12, y, 2, name, _charTables[0]);
    }
    DrawMenuTextCentered(center, y + kLine + 2, 2, age, _charTables[0]);

    const unsigned col[] = {0, width * 32 / 100, width * 49 / 100, width * 84 / 100, width};
    const char *headings[] = {"NATIONALITY", "POSITION", "CLUB", "VALUE"};
    const char *fields[] = {profilePlayer->nationality, profilePlayer->position,
                            profilePlayer->club, profilePlayer->value};
    for (unsigned c = 0; c < 4; ++c) {
        const int right = c == 3;
        const unsigned span = col[c + 1] - col[c];
        const unsigned anchor = x + col[c + right];
        const unsigned available = span > 4 ? span - 4 : 0;
        draw_column(headings[c], anchor, y + 25, available, right, 1);
        draw_column(fields[c], anchor, y + 40, available, right, 0);
    }
    const char *attributes[] = {"PASS", "PWR", "HEAD", "TCKL", "CTRL", "SPD", "FIN", "TOTAL"};
    const unsigned count = sizeof attributes / sizeof attributes[0];
    for (unsigned c = 0; c < count; ++c) {
        const unsigned left = width * c / count;
        const unsigned span = width * (c + 1) / count - left;
        const unsigned available = span > 4 ? span - 4 : 0;
        char rating[12];
        const char *value = profilePlayer->totalRating;
        if (c + 1 < count) {
            snprintf(rating, sizeof rating, "%u", profilePlayer->ratings[c]);
            value = rating;
        }
        draw_column(attributes[c], x + left, y + 57, available, 0, 1);
        draw_column(value, x + left, y + 72, available, 0, 0);
    }
    char goals[32];
    snprintf(goals, sizeof goals, "CURRENT SEASON GOALS %u", profileSeasonGoals);
    DrawMenuTextCentered(center, y + 88, 2, (uint8_t *)goals, _charTables[0]);
}

void MenuDialog_ProfileText(MenuEntry *entry)
{
    if (entry->isInvisible)
        return;
    if ((uintptr_t)seasonMenu == _currentMenuPtr) {
        uint8_t dots[] = ". . .";
        dots[(seasonPulse % 3) * 2] = 'O';
        unsigned center = entry->x + entry->dwWidth / 2;
        DrawMenuTextCentered(center, entry->y, 2, (uint8_t *)(seasonStage ? seasonStage : "PREPARING COMPETITIONS"), _charTables[0]);
        DrawMenuTextCentered(center, entry->y + 2 * kLine, 7, dots, _charTables[0]);
        DrawMenuTextCentered(center, entry->y + 4 * kLine, 2,
                             (uint8_t *)"PLEASE WAIT WHILE THE NEW SEASON IS PREPARED", _charTables[0]);
        return;
    }
    if (!profilePlayer)
        return;
    draw_player_details(entry);
    const unsigned x = entry->x, width = entry->dwWidth;
    const unsigned col[] = {x, x + width * 32 / 100, x + width * 84 / 100, x + width};
    const char *headings[] = {"SEASON", "CLUB", "APPS", "GOALS"};
    const unsigned top = entry->y + (profilePage <= 1 ? kCareerTableOffset : 17);
    for (unsigned line = 0; line <= clubRowCount; ++line) {
        const MenuDialog_ClubRow *row = line ? &clubRows[line - 1] : NULL;
        const char *fields[] = {row ? row->season : NULL, row ? row->club : NULL,
                                row ? row->apps : NULL, row ? row->goals : NULL};
        for (unsigned c = 0; c < 4; ++c)
            draw_column(line ? fields[c] : headings[c], col[c], top + line * kCareerRowHeight,
                        c == 0 ? col[1] - col[0] - 3 :
                        c == 1 ? col[2] - col[1] - 40 : 40, c >= 2, !line);
    }
    const unsigned separator = top + (clubRowCount + 1) * kCareerRowHeight;
    FillRectangle(x, separator, width, 1, 7);
    draw_column("TOTAL", col[0], separator + 5, 40, 0, 1);
    draw_column(clubTotal->apps, col[2], separator + 5, 40, 1, 0);
    draw_column(clubTotal->goals, col[3], separator + 5, 40, 1, 0);
    const MenuEntry *exit = CalcMenuEntryAddress(PROFILE_EXIT);
    char page[22];
    snprintf(page, sizeof page, "%u/%u", profilePage, profilePages);
    DrawMenuTextRightAligned(x + width, exit->y - 10, 2, (uint8_t *)page, _charTables[0]);
}

#ifdef SWOS_NATIVE_PORTRAIT
int MenuDialog_PortraitScroll(int direction)
{
    if (s_portraitTextLimit <= 0)
        return 0;
    s_portraitTextScroll += 5 * kLine * direction;
    if (s_portraitTextScroll < 0)
        s_portraitTextScroll = 0;
    if (s_portraitTextScroll > s_portraitTextLimit)
        s_portraitTextScroll = s_portraitTextLimit;
    return 1;
}

int MenuDialog_IsPortraitScreen(const Menu *menu)
{
    return menu->onDraw == openswosDialog_OnDraw;
}

void MenuDialog_PortraitLayout(Menu *menu, int height)
{
    const int count = menu->onInit == seasonLoading_OnInit ? 0 : D.count;
    const int step = 36;
    const int bottom = height - kProfileFooterBottom;
    MenuEntry *header = CalcMenuEntryAddress(D_HEADER);
    header->x = (PORTRAIT_MENU_WIDTH - 280) / 2;
    header->y = 26;
    header->dwWidth = 280;
    header->dwHeight = 24;
    if (menu->onInit == playerProfile_OnInit) {
        const int margin = 14, gap = 8, buttonHeight = kProfileFooterHeight;
        const int buttonWidth = (PORTRAIT_MENU_WIDTH - 2 * margin - 2 * gap) / 3;
        const int buttonY = bottom - buttonHeight;
        for (int i = 0; i < 3; ++i) {
            MenuEntry *button = CalcMenuEntryAddress(PROFILE_PREV + i);
            button->x = margin + i * (buttonWidth + gap);
            button->y = buttonY;
            button->dwWidth = buttonWidth;
            button->dwHeight = buttonHeight;
        }
        MenuEntry *area = CalcMenuEntryAddress(PROFILE_DETAILS);
        area->x = margin;
        area->y = kProfilePortraitTop;
        area->dwWidth = PORTRAIT_MENU_WIDTH - 2 * margin;
        area->dwHeight = buttonY - area->y - 12;
        return;
    }
    if (menu->numEntries > D_PROFILE_TEXT) {
        MenuEntry *area = CalcMenuEntryAddress(D_PROFILE_TEXT);
        area->x = 18;
        area->y = 72;
        area->dwWidth = PORTRAIT_MENU_WIDTH - 36;
        area->dwHeight = bottom - step * count - 84;
    }
    for (int i = 0; i < count; i++) {
        MenuEntry *button = CalcMenuEntryAddress(D_BUTTON0 + i);
        button->x = header->x;
        button->y = bottom - (count - i) * step;
        button->dwWidth = 280;
        button->dwHeight = 29;
    }
}
#endif

static void chose(int32_t i) { D.chosen = i; SetExitMenuFlag(); }
static void openswosDialog_b0_OnSelect(void) { chose(0); }
static void openswosDialog_b1_OnSelect(void) { chose(1); }
static void openswosDialog_b2_OnSelect(void) { chose(2); }
static void openswosDialog_b3_OnSelect(void) { chose(3); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(openswosDialog_OnInit),
    HANDLER(playerProfile_OnInit),
    HANDLER(seasonLoading_OnInit),
    HANDLER(openswosDialog_OnDraw),
    HANDLER(MenuDialog_ProfileText),
    HANDLER(openswosDialog_b0_OnSelect),
    HANDLER(openswosDialog_b1_OnSelect),
    HANDLER(openswosDialog_b2_OnSelect),
    HANDLER(openswosDialog_b3_OnSelect),
};
#undef HANDLER

static void register_handlers(void)
{
    static int32_t registered;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
}

uint8_t *MenuDialog_ProfileMenu(void)
{
    register_handlers();
    return MenuJson_Load(PROFILE_MENU);
}

void MenuDialog_ProfileFixture(void)
{
    static const unsigned ratings[] = {5, 6, 4, 2, 5, 6, 7};
    static const MenuDialog_PlayerDetails fixture = {
        "ALEXANDER MONTGOMERY", "25", "NORTHERN IRELAND", "M",
        "SHEFFIELD WEDNESDAY", "\x9c" "185.75M", 0, ratings, "35"
    };
    static const MenuDialog_ClubRow rows[] = {
        {"2026/27", "SHEFFIELD WED.", "28", "12"},
        {"2025/26", "SHEFFIELD WED.", "34", "17"},
        {"2024/25", "PARTIZAN", "21", "6"}
    };
    static const MenuDialog_ClubRow total = {.apps = "83", .goals = "35"};
    profilePlayer = &fixture;
    profileSeasonGoals = 12;
    profilePage = 1;
    profilePages = 2;
    clubRows = rows;
    clubRowCount = sizeof rows / sizeof rows[0];
    clubTotal = &total;
    D.button[0] = "";
    D.button[1] = "NEXT";
    D.button[3] = "EXIT";
    D.count = 4;
    playerProfile_OnInit();
}

static int32_t show_dialog(const char *asset, const char *title, const char *text,
                           const char *const *buttons, int32_t count, int32_t defaultButton)
{
    static char buttonText[MENU_DIALOG_MAX_BUTTONS][32];
    register_handlers();
    if (count < 1)
        count = 0;
    if (count > MENU_DIALOG_MAX_BUTTONS)
        count = MENU_DIALOG_MAX_BUTTONS;
    to_menu_font(D.title, sizeof D.title, title ? title : "");
    to_menu_font(D.text, sizeof D.text, text ? text : "");
    for (int32_t i = 0; i < count; i++) {
        to_menu_font(buttonText[i], sizeof buttonText[i], buttons[i] ? buttons[i] : "");
        D.button[i] = buttonText[i];
    }
    D.count = count;
    D.def = defaultButton;
    D.chosen = -1;
#ifdef SWOS_NATIVE_PORTRAIT
    s_portraitTextScroll = s_portraitTextLimit = 0;
#endif
    uint8_t *menu = MenuJson_Load(asset);
    if (!menu) {
        fprintf(stderr, "[dialog] cannot show %s: \"%s\"\n", asset, D.title);
        return -1;
    }
    if (!strcmp(asset, PROFILE_MENU))
        ShowMenuPreservingParent(menu);
    else
        ShowMenu(menu);
    fprintf(stderr, "[dialog] %s: %s\n", D.title, D.chosen >= 0 ? D.button[D.chosen] : "(esc)");
    return D.chosen;
}

int32_t MenuDialog_Show(const char *title, const char *text, const char *const *buttons,
                        int32_t count, int32_t defaultButton)
{
    return show_dialog(DIALOG_MENU, title, text, buttons, count, defaultButton);
}

unsigned MenuDialog_ProfileRowsPerPage(int firstPage)
{
#ifdef SWOS_NATIVE_PORTRAIT
    if (Platform_PortraitMenuPreferred()) {
        int height = PortraitOverrides_Height();
        if (!height)
            height = Platform_PortraitMenuHeight();
        const int footer = height - kProfileFooterBottom - kProfileFooterHeight;
        const int tableOffset = firstPage ? kCareerTableOffset : 17;
        const int rows = (footer - kProfilePortraitTop - tableOffset - 26) / kCareerRowHeight - 1;
        if (rows > 0)
            return rows < MENU_DIALOG_MAX_CLUB_ROWS ? (unsigned)rows : MENU_DIALOG_MAX_CLUB_ROWS;
    }
#endif
    return firstPage ? 3 : 9;
}

int MenuDialog_ShowPlayerProfile(const MenuDialog_PlayerDetails *player, unsigned seasonGoals,
                                 const MenuDialog_ClubRow *rows, unsigned rowCount,
                                 const MenuDialog_ClubRow *total, unsigned page, unsigned pages)
{
    const char *buttons[] = {page > 1 ? "PREV" : "", page < pages ? "NEXT" : "", "", "EXIT"};
    profilePage = page;
    profilePages = pages;
    profilePlayer = player;
    profileSeasonGoals = seasonGoals;
    clubRows = rows;
    clubRowCount = rowCount;
    clubTotal = total;
    int result = show_dialog(PROFILE_MENU, page == 1 ? "PLAYER PROFILE" : player->name, "", buttons, 4, 3);
    profilePlayer = NULL;
    clubRows = NULL;
    clubTotal = NULL;
    return result;
}

uint8_t *MenuDialog_SeasonMenu(void)
{
    register_handlers();
    if (!seasonMenu)
        seasonMenu = MenuJson_Load(SEASON_MENU);
    return seasonMenu;
}

void MenuDialog_SeasonFixture(void)
{
    seasonLoading_OnInit();
}

void MenuDialog_SeasonPulse(void)
{
    if (!seasonStage || _currentMenuPtr != (uintptr_t)seasonMenu)
        return;
    uint64_t now = Platform_NowMs();
    if (now - lastPulse >= 125) {
        lastPulse = now;
        ++seasonPulse;
        DrawMenu();
    }
}

void MenuDialog_SeasonStage(const char *stage)
{
    if (!seasonStage)
        return;
    uint64_t now = Platform_NowMs();
    fprintf(stderr, "[season] %s: %llu ms\n", seasonStage,
            (unsigned long long)(now - stageStarted));
    seasonStage = stage;
    stageStarted = now;
    if (_currentMenuPtr == (uintptr_t)seasonMenu)
        DrawMenu();
}

void MenuDialog_RunSeasonTransition(void (*work)(void))
{
    if (seasonStage)
        return;
    uint8_t *menu = MenuDialog_SeasonMenu();
    seasonStage = "SAVING SEASON STATISTICS";
    stageStarted = lastPulse = Platform_NowMs();
    seasonPulse = 0;
    extern uint16_t _quitToDos;
    if ((!menu || !ShowMenuWhileWorking(menu, work)) && !_quitToDos)
        work();
    fprintf(stderr, "[season] %s: %llu ms\n", seasonStage,
            (unsigned long long)(Platform_NowMs() - stageStarted));
    seasonStage = NULL;
}

#endif /* SWOS_SDL_BUILD */
