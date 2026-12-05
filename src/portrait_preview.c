#include "portrait_menu.h"

#ifdef SWOS_NATIVE_PORTRAIT
#include "menu_load_json.h"
#include "menu_dialog.h"
#include "menu_system.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uintptr_t _currentMenuPtr;
#ifndef _WIN32
static const uint8_t *previewMenu;
static int stableFrame;
#endif

int PortraitPreview_StableFrame(void)
{
#ifdef _WIN32
    static int configured = -1;
    if (configured < 0)
        configured = getenv("SWOS_PORTRAIT_STABLE_FRAME") != NULL;
    return g_portraitEditorPath && (configured || PortraitPreview_IsFixture());
#else
    return stableFrame;
#endif
}

int PortraitPreview_IsFixture(void)
{
#ifdef _WIN32
    return g_portraitEditorPath && _currentMenuPtr && !Menu_IsMainMenu();
#else
    return previewMenu && _currentMenuPtr == (uintptr_t)previewMenu;
#endif
}

const char *PortraitPreview_Extra(unsigned index, uint8_t **packed)
{
    extern uint8_t _classicInternationalDrawMenu[], _pastWinnersMenu[], _diskMenu[], _diyCompetitionMenu[];
    extern uint8_t *WorldSearch_PackedMenu(void), *NationalSearch_PackedMenu(void), *ModernSearch_PackedMenu(void);
    extern const uint8_t *WorldWinners_MenuData(void);
    switch (index) {
    case 0: *packed = WorldSearch_PackedMenu(); return "search/world";
    case 1: *packed = NationalSearch_PackedMenu(); return "search/national";
    case 2: *packed = ModernSearch_PackedMenu(); return "search/modern";
    case 3: *packed = (uint8_t *)WorldWinners_MenuData(); return "worldWinnersMenu";
    case 4: *packed = _classicInternationalDrawMenu; return "classicInternationalDrawMenu";
    case 5: *packed = _pastWinnersMenu; return "pastWinnersMenu";
    case 6: *packed = _diskMenu; return "diskMenu";
    case 7: *packed = _diyCompetitionMenu; return "diyCompetitionMenu";
    case 8: *packed = MenuDialog_ProfileMenu(); return "openswos/playerProfile";
    case 9: *packed = MenuDialog_SeasonMenu(); return "openswos/seasonLoading";
    default: *packed = NULL; return NULL;
    }
}

int PortraitPreview_IsSearch(const uint8_t *packed)
{
    uint8_t *candidate;
    for (unsigned i = 0; i < 3; i++) {
        PortraitPreview_Extra(i, &candidate);
        if (packed == candidate)
            return 1;
    }
    return 0;
}

static void fixture_text(MenuEntry *entry, const char *label)
{
    entry->content = ENTRY_STRING;
    entry->fg = (uintptr_t)label;
    entry->stringFlags = 7;
}

void PortraitPreview_Prepare(unsigned count)
{
    const char *name = MenuJson_PackedName((const uint8_t *)_currentMenuPtr);
    if (!name)
        return;
    if (!strcmp(name, "openswos/seasonLoading"))
        MenuDialog_SeasonFixture();
    if (!strcmp(name, "openswos/playerProfile"))
        MenuDialog_ProfileFixture();
    if (!strcmp(name, "careerMenu") && count >= 14) {
        fixture_text(CalcMenuEntryAddress(7), "ENGLAND");
    }
    if (!strcmp(name, "diyLeagueTournamentMenu") && count >= 42) {
        MenuEntry *title = CalcMenuEntryAddress(0);
        fixture_text(title, "LEAGUE STANDINGS");
        title->y = 14;
        MenuEntry *table = CalcMenuEntryAddress(16);
        table->y = 52;
        table->bgColor = 0;
        for (unsigned i = 11; i <= 15; i++)
            CalcMenuEntryAddress(i)->isInvisible = 1;
        for (unsigned i = 17; i < 24; i++)
            CalcMenuEntryAddress(i)->isInvisible = 1;
        for (unsigned i = 40; i < 42; i++)
            CalcMenuEntryAddress(i)->isInvisible = 1;
    }
    if (!strcmp(name, "selectNationalTeamMenu") && count >= 39) {
        fixture_text(CalcMenuEntryAddress(0), "NATIONAL SQUAD");
        fixture_text(CalcMenuEntryAddress(1), "ENGLAND");
        CalcMenuEntryAddress(2)->isInvisible = 1;
        CalcMenuEntryAddress(5)->isInvisible = 1;
        for (unsigned i = 25; i < count; i++)
            CalcMenuEntryAddress(i)->isInvisible = 1;
    }
    if (!strcmp(name, "nationalTeamAddPlayerMenu") && count >= 5)
        fixture_text(CalcMenuEntryAddress(4), "PLAYER SEARCH");
    if (!strcmp(name, "classicInternationalDrawMenu") && count >= 15) {
        static const char *const entrants[] = {
            "01  ARGENTINA", "02  BRAZIL", "03  ENGLAND", "04  FRANCE",
            "05  GERMANY", "06  ITALY", "07  JAPAN", "08  MOROCCO",
            "09  SPAIN", "10  URUGUAY"
        };
        CalcMenuEntryAddress(0)->fg = (uintptr_t)"WORLD CUP FINALISTS 1/4";
        for (unsigned i = 0; i < sizeof entrants / sizeof entrants[0]; i++)
            CalcMenuEntryAddress(i + 1)->fg = (uintptr_t)entrants[i];
    }
    if (!strcmp(name, "showPlayerMarketMenu") && count >= PORTRAIT_MARKET_EXTRA_FIRST) {
        const MenuEntry template = *CalcMenuEntryAddress(19);
        for (unsigned i = PORTRAIT_MARKET_EXTRA_FIRST; i < count; i++) {
            MenuEntry *entry = CalcMenuEntryAddress((uint16_t)i);
            *entry = template;
            entry->ordinal = i;
        }
    }
    if (!strcmp(name, "transferMarketMenu") && count > 31) {
        MenuEntry *manual = CalcMenuEntryAddress(31);
        manual->fg = (uintptr_t)"AI TRANSFER MARKET";
        manual->isInvisible = 0;
    }
    if (!strcmp(name, "playerOffersMenu") && count >= 32)
        CalcMenuEntryAddress(9)->fg = (uintptr_t)"$250,000";
    if (PortraitPreview_IsSearch((const uint8_t *)_currentMenuPtr) &&
        count >= PORTRAIT_SEARCH_ROWS + 5) {
        static char unusedLabels[PORTRAIT_SEARCH_ROWS][75];
        const int first = count - PORTRAIT_SEARCH_ROWS - 4;
        MenuPortrait_InitSearch(first, unusedLabels, NULL);
        for (int row = 0; row < PORTRAIT_SEARCH_ROWS; row++) {
            MenuEntry *entry = CalcMenuEntryAddress((uint16_t)MenuPortrait_SearchOrdinal(first, row));
            PortraitPreview_Entry(entry);
        }
    }
    for (unsigned i = 0; i < count; i++) {
        MenuEntry *entry = CalcMenuEntryAddress((uint16_t)i);
        if ((!strcmp(name, "transferMarketMenu") && ((i >= 9 && i <= 13) || (i >= 26 && i <= 30))) ||
            (!strcmp(name, "showPlayerMarketMenu") &&
                ((i >= 10 && i <= 19) || i >= PORTRAIT_MARKET_EXTRA_FIRST)) ||
            (!strcmp(name, "playMatchMenu") && i >= 13 && i <= 29) ||
            (!strcmp(name, "clubBusinessMenu") && i >= 2 && i <= 21)) {
            entry->isInvisible = 0;
            entry->isDisabled = 0;
        }
    }
}

void PortraitPreview_Entry(MenuEntry *entry)
{
    static char labels[256][64];
    const char *name = MenuJson_PackedName((const uint8_t *)_currentMenuPtr);
    unsigned i = entry->ordinal;
    if (!name || i >= sizeof labels / sizeof labels[0])
        return;
    char *label = labels[i];
    int row = -1;
    if (!strncmp(name, "search/", 7)) {
        extern uint8_t _currentMenu[];
        const int first = ((Menu *)_currentMenu)->numEntries - PORTRAIT_SEARCH_ROWS - 4;
        if (i >= (unsigned)first && i < (unsigned)(first + CLASSIC_SEARCH_ROWS))
            row = i - first;
        if (i >= (unsigned)(first + CLASSIC_SEARCH_ROWS + 4))
            row = i - first - 4;
    } else if (!strcmp(name, "squadMenu")) {
        if (i >= 28 && i <= 44) row = i - 28;
        if (i >= 64 && i <= 71) row = i - 47;
    } else if (!strcmp(name, "selectNationalTeamMenu") && i >= 8 && i <= 24) {
        row = i - 8;
    } else if (!strcmp(name, "playMatchMenu") && i >= 13 && i <= 29) {
        row = i - 13;
    } else if (!strcmp(name, "showPlayerMarketMenu")) {
        if (i >= 10 && i <= 19) row = i - 10;
        if (i >= PORTRAIT_MARKET_EXTRA_FIRST) row = i - PORTRAIT_MARKET_EXTRA_FIRST + 10;
    } else if (!strcmp(name, "transferMarketMenu")) {
        if (i >= 9 && i <= 13) row = i - 9;
        if (i >= 26 && i <= 30) row = i - 21;
    }
    if (row >= 0 && row < 25) {
        static const char *const surnames[] = {
            "ADAMS", "BAKER", "CARLSON", "DIAZ", "EVANS", "FISCHER", "GARCIA",
            "HUGHES", "ITO", "JACKSON", "KIM", "LARSEN", "MARTIN", "NIELSEN",
            "OKAFOR", "PATEL", "QUINN", "ROSSI", "SILVA", "TAYLOR", "ULRICH",
            "VELOSO", "WILSON", "YILMAZ", "ZIELINSKI"
        };
        snprintf(label, 64, "%2d  %-12s  %s", row + 1, surnames[row],
                 row < 2 ? "GK" : row < 10 ? "DF" : row < 19 ? "MF" : "FW");
        fixture_text(entry, label);
    } else if ((!strcmp(name, "worldWinnersMenu") && i >= 1 && i <= 14) ||
               (!strcmp(name, "pastWinnersMenu") && i >= 1 && i <= 10)) {
        snprintf(label, 64, "%u/%02u       %s", 1995 + i, (1996 + i) % 100,
                 i % 3 == 0 ? "NORTHBRIDGE" : i % 3 == 1 ? "EAST CITY" : "UNITED");
        if (!strcmp(name, "pastWinnersMenu"))
            entry->fg = (uintptr_t)label;
        else
            fixture_text(entry, label);
    } else if (!strcmp(name, "pastWinnersMenu") && i == 0) {
        entry->fg = (uintptr_t)"PAST WINNERS";
    } else if (!strcmp(name, "clubBusinessMenu") && i >= 12 && i <= 21) {
        snprintf(label, 64, "%u,000", (i - 11) * 37);
        fixture_text(entry, label);
    }
}

#if defined(SWOS_ANDROID_BUILD) && defined(SWOS_PORTRAIT_DEV)
/* Private debug-only fixture selector. Ordinary launches never set it. */
int PortraitPreview_AndroidTick(void)
{
    static int checked;
    if (!checked && Menu_IsMainMenu()) {
        checked = 1;
        char path[1024], name[64];
        const char *dir = SDL_AndroidGetInternalStoragePath();
        if (!dir || snprintf(path, sizeof path, "%s/portrait-preview-menu.txt", dir) >= (int)sizeof path)
            return 0;
        FILE *file = fopen(path, "rb");
        if (!file)
            return 0;
        const int got = fgets(name, sizeof name, file) != NULL;
        fclose(file);
        remove(path);
        if (!got)
            return 0;
        name[strcspn(name, "\r\n")] = 0;
        stableFrame = 1;
        if (!strcmp(name, "swosMainMenu"))
            return 0;
        for (int i = 0; i < MenuJson_StaticCount(); i++) {
            if (!strcmp(MenuJson_StaticName(i), name)) {
                previewMenu = MenuJson_StaticMenu(i);
                break;
            }
        }
        for (unsigned i = 0; !previewMenu; i++) {
            uint8_t *candidate;
            const char *id = PortraitPreview_Extra(i, &candidate);
            if (!id)
                break;
            if (!strcmp(id, name))
                previewMenu = candidate;
        }
        if (previewMenu)
            ActivateMenu((uint8_t *)previewMenu);
    }
    if (!PortraitPreview_IsFixture())
        return 0;
    DrawMenu();
    return 1;
}
#endif
#endif
