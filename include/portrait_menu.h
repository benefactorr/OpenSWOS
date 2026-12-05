#ifndef SWOS_PORTRAIT_MENU_H
#define SWOS_PORTRAIT_MENU_H

#if defined(SWOS_ANDROID_BUILD) || (defined(SWOS_SDL_BUILD) && defined(_WIN32))
#define SWOS_NATIVE_PORTRAIT 1
#endif

#ifdef SWOS_NATIVE_PORTRAIT
#include <stdint.h>

enum {
    PORTRAIT_MENU_WIDTH = 336,
    PORTRAIT_MENU_MIN_HEIGHT = 440,
    PORTRAIT_MENU_MAX_HEIGHT = 960
};

/* Set only while the native menu primitives are drawing the portrait menu. */
extern uint8_t *g_portraitMenuTarget;
extern int g_portraitMenuHeight;

/* Fixed-height rows leave any spare space after the list. */
#define PORTRAIT_LIST_CAPACITY(space, rowHeight, gap) (((space) + (gap)) / ((rowHeight) + (gap)))

static inline int PortraitList_RowY(int top, int row, int rowHeight, int gap)
{
    return top + row * (rowHeight + gap);
}

enum {
    PORTRAIT_CONTEST_ROWS = PORTRAIT_MENU_MAX_HEIGHT / 8,
    PORTRAIT_SEARCH_TOP = 117,
    PORTRAIT_SEARCH_FOOTER = 65,
    /* Query page size is independent of the number of currently visible rows. */
    PORTRAIT_SEARCH_ROWS = 25,
    PORTRAIT_MARKET_ROWS = 25,
    PORTRAIT_MARKET_EXTRA_FIRST = 32,
    PORTRAIT_BUY_EXTRA_FIRST = 31,
    PORTRAIT_BUY_ROWS = 64,
    PORTRAIT_VIEW_EXTRA_FIRST = 35,
    PORTRAIT_VIEW_EXTRA_ROWS = 15,
    CLASSIC_SEARCH_ROWS = 10
};
struct MenuEntry;
int PortraitPreview_IsFixture(void);
int PortraitPreview_StableFrame(void);
void PortraitPreview_Prepare(unsigned count);
const char *PortraitPreview_Extra(unsigned index, uint8_t **packed);
int PortraitPreview_IsSearch(const uint8_t *packed);
void PortraitPreview_Entry(struct MenuEntry *entry);
#if defined(SWOS_ANDROID_BUILD) && defined(SWOS_PORTRAIT_DEV)
int PortraitPreview_AndroidTick(void);
#endif
#ifdef _WIN32
#define PORTRAIT_REPLAY_MOUSE UINT32_C(0xfffffffe)
extern const char *g_portraitEditorPath;
extern const char *g_portraitCapturePath;
int PortraitEditor_Event(void *window, const void *event);
int PortraitEditor_Selection(void *window, unsigned ordinal, int rect[4]);
void PortraitEditor_Tick(void);
extern const char *g_portraitStartMenu;
int PortraitEditor_ConfirmClose(void);
int PortraitEditor_PixelZoom(void);
#endif
int PortraitOverrides_Load(const uint8_t *menu);
void PortraitOverrides_Poll(const uint8_t *menu);
int PortraitOverrides_ReportPending(void);
void PortraitOverrides_Presented(int ow, int oh, const float viewport[4], int frameReady);
void PortraitOverrides_SnapshotOriginal(void);
void PortraitOverrides_BeginFrame(void);
void PortraitOverrides_EndFrame(void);
void PortraitOverrides_TraceResolved(const struct MenuEntry *base, const struct MenuEntry *effective);
unsigned PortraitOverrides_TextEntry(unsigned ordinal);
void PortraitOverrides_TextSpan(int y, int left, int right);
#ifdef SWOS_ANDROID_BUILD
void Mobile_PortraitSurface(int metrics[8]);
void Mobile_PortraitExportDialog(int success);
void PortraitOverrides_RequestReport(void);
int PortraitOverrides_WriteReport(const char *path, int ow, int oh, const float viewport[4]);
#endif
void PortraitOverrides_TraceEntry(const struct MenuEntry *entry);
void PortraitOverrides_TraceText(unsigned ordinal, const uint8_t *text);
int PortraitOverrides_PrepareSearch(const uint8_t *menu, const char *name);
int PortraitOverrides_Original(void);
int PortraitOverrides_Height(void);
int PortraitOverrides_Apply(struct MenuEntry *entry);
void PortraitOverrides_RecordHitbox(const struct MenuEntry *entry);
int PortraitOverrides_Hitbox(unsigned ordinal, int rect[4]);
int PortraitOverrides_EntryVisible(unsigned ordinal);
int PortraitOverrides_FontScale(unsigned ordinal);
int PortraitOverrides_Order(unsigned ordinal);
int PortraitOverrides_RowShift(int shift);
void PortraitOverrides_PlayerList(int rect[4], int *rowHeight, int *gap);
void PortraitOverrides_DrawSprite(const struct MenuEntry *entry, unsigned index, int center);
extern int g_portraitGlyphScale;

static inline int PortraitScale(int size, int percent)
{
    return (size * percent + 50) / 100;
}
void MenuPortrait_InitSearch(int first, char (*labels)[75], void (*selectExtra)(struct MenuEntry *));
int MenuPortrait_SearchOrdinal(int first, int row);
int MenuPortrait_PlayerVisible(int ordinal);
int MenuPortrait_IsLastPageRow(int ordinal, int x);
int MenuPortrait_ScrollPlayers(int direction);
int MenuPortrait_PlayerGrab(int ordinal, int x);
int Platform_PortraitMenuActive(void);
int Platform_PortraitMenuHeight(void);
int Platform_PortraitMenuPreferred(void);
void Platform_SetMenuPresentation(uintptr_t menu, int supportsPortrait, int height);
void Platform_PublishPortraitMenu(const uint8_t *pixels);
#endif

#endif
