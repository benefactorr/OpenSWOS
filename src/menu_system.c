#include "menu_load_json.h"
/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifdef SWOS_SDL_BUILD
#include "portrait_menu.h"
#include "player_profile.h"
#include "menu_dialog.h"
#include <stdio.h>   /* SWOS_MENU_NAV_LOG */
#include <stdlib.h>
#endif
#include "menu_system.h"
#include "display.h"
#include "game_utils.h"
#include "fade.h"
#include "text_render.h"
#include "build_info.h"  /* the build stamp drawn on the main menu */
#include "menus.h"       /* SWOSMainMenuInit -- identifies the main menu, see below */
#include "sprites.h"
#include "blitter.h"

/* ---- Callback function pointer type ---- */
typedef void (*VoidFunc)(void);
/* VoidFuncD1D2 removed: FUNC1/FUNC2 callbacks now use CallMenuFuncWithXY */


/* ---- External globals (all live in SWOS2.s) ---- */
extern uint8_t _currentMenu[];
extern MenuEntry _menuEntries[];
extern uintptr_t _currentMenuPtr;
extern volatile uint16_t _menuStatus;
extern uint16_t _menuFade;
extern volatile uint16_t _exitMenu;
extern volatile uint16_t _seasonUpdateInProgress;

#include "swos_types.h"
#include "swos_platform.h"   /* HLOG (real on SDL, no-op on Amiga) — don't rely on
                               the transitive display.h chain, which is stale on the
                               Amiga side and breaks the HLOG calls below */
#include "auto_skip_debug.h"
#include "input.h"  /* pauseSkipRequested -- SPACE / second controller button */
#include <string.h>  /* memcpy in UnpackMenu — Amiga string.h is partial,
                      * include early so the prototype is in scope before
                      * the first call site. */

/* ---- Blitter register write macros ----
 * GCC m68k 15.1.0 decomposes `volatile uint16_t = N` struct-member
 * stores into byte-pair `move.b` instructions in some contexts. For
 * hardware-trigger registers (writing `bltsize` starts the blitter),
 * the decomposed write triggers the blit mid-update with a half-formed
 * size — fill/copy operations either do nothing or write garbage.
 * Same macros as in blitter.c / sprites.c / scroll_blit.c.  */
#if defined(__m68k__) || defined(__amigaos__) || defined(__amigaos4__)
#define BLT_W(reg, val)                                                     \
    do {                                                                    \
        uint16_t _v = (uint16_t)(val);                                      \
        volatile uint16_t *_p = &(reg);                                     \
        __asm__ volatile ("move.w %0,(%1)" : : "d"(_v), "a"(_p) : "memory");\
    } while (0)
#define BLT_L(reg, val)                                                     \
    do {                                                                    \
        uint32_t _v = (uint32_t)(val);                                      \
        volatile uint32_t *_p = &(reg);                                     \
        __asm__ volatile ("move.l %0,(%1)" : : "d"(_v), "a"(_p) : "memory");\
    } while (0)
#else
#define BLT_W(reg, val) ((void)((reg) = (uint16_t)(val)))
#define BLT_L(reg, val) ((void)((reg) = (uint32_t)(val)))
#endif

/* Season-update menu hold: on Amiga, the slow CPU + blitter naturally
 * stretched each cup/league result menu render to ~0.5-1 s. On x86 the
 * controlMask=0xFFFF auto-fire dispatches in the first MenuProc iteration,
 * so the season-transition chain visually skips in milliseconds. Hold each
 * menu for SEASON_UPDATE_MENU_HOLD_FRAMES iterations (50 Hz pacing) so the
 * user can read each result like on the original.
 *
 * Counter resets in ActivateMenu (per-menu boundary); MenuProc gates the
 * auto-fire dispatch behind it when seasonUpdateInProgress is set. Only
 * applies to controlMask==0xFFFF entries — every other dispatch path
 * (normal fire-only, navigation, etc.) is unaffected. */
#define SEASON_UPDATE_MENU_HOLD_FRAMES 50
static uint16_t s_seasonUpdateHoldCounter;

/* SDL-only: latched once SPACE / second controller button is pressed
 * during a season update, so the user can press once and let go — the
 * skip persists across every remaining menu in the chain. Auto-clears
 * when seasonUpdateInProgress drops back to 0. */
static uint16_t s_seasonSkipLatched;
extern uint16_t _menuCursorFrame;
extern uint16_t _menuTextBlinkCounter;
extern uint16_t _controlMask;
extern volatile uint16_t _fire;
extern volatile uint16_t _shortFire;
extern uint8_t _left;
extern uint8_t _right;
extern uint8_t _up;
extern uint8_t _down;
extern int16_t _menuControlsDirection;
extern int16_t _menuControlsDirection2;
extern uint16_t _kColorTableShine[];
extern uint16_t _nextEntryDirectionOffsets[];
extern uint32_t _magicValue;
extern uint16_t _panicReasonCode;
extern uint32_t _irqCookieObfuscated;
extern char *_errorMessagePtr;
extern uint16_t _forceDrawTransparentMenuItems;

/* MenuCheckControls globals */
extern volatile uint16_t _currentKey;
extern uint16_t _lastFrameTicks;
extern int16_t _fireCounter;
extern uint16_t _player1ClearFlag;
extern uint16_t _player2ClearFlag;
extern uint16_t _twoPlayers;
extern uint16_t _fireResetFlag;
extern uint8_t _pl1Fire;
extern uint8_t _pl1ShortFire;
extern int16_t _pl1FireCounter;
extern uint16_t _pl1SkipFireCounter;
extern int16_t _pl1Direction;
extern uint8_t _pl1Left;
extern uint8_t _pl1Right;
extern uint8_t _pl1Up;
extern uint8_t _pl1Down;
extern uint8_t _pl2Fire;
extern uint8_t _pl2ShortFire;
extern int16_t _pl2FireCounter;
extern uint16_t _pl2SkipFireCounter;
extern int16_t _pl2Direction;
extern uint8_t _pl2Left;
extern uint8_t _pl2Right;
extern uint8_t _pl2Up;
extern uint8_t _pl2Down;
extern int16_t _lastControls;
extern uint16_t _controlsHeldTimer;
extern uint16_t _longFireTime;
extern uint16_t _longFireFlag;
extern uint32_t _allowShorterMenuItemsWithFrames;

/* Flags word (MENU_FLAGS_MARKER) of the menu UnpackMenu last unpacked. */
static uint16_t s_menuFlags;
#ifdef SWOS_SDL_BUILD
extern void DrawManagementIdentity(MenuEntry *entry);
#endif

/* UnpackMenu globals */
extern uint16_t _menuX;
extern uint16_t _menuY;
extern uint8_t _templateMenuEntry[];
extern uint32_t _menuFreeSpace;
extern uint32_t _menuDataOffset;
extern uint16_t _deadVar03;
extern uint8_t *_spriteGraphicsPtr;

/* Platform quit flag: set by Platform_RequestQuit on SDL_QUIT / ESC /
 * X button click. ShowMenu loops check it to break out of nested menus. */
extern uint16_t _quitToDos;

#ifdef SWOS_DEBUG_AUTOSKIP
/* Map a packed-menu pointer to a human name for the autoskip log. */
extern uint8_t _diyCupMenu[], _diyLeagueTournamentMenu[], _chairmanMemosMenu[];
extern uint8_t _careerMenu[], _contestMenu[], _careerOverMenu[], _continueMenu[];
extern uint8_t _continueAbortMenu[], _chooseTeamsMenu[], _selectFilesMenu[];
extern uint8_t _designDiyCupMenu[], _designDiyLeagueMenu[], _clubBusinessMenu[];
extern uint8_t _topGoalScorersMenu[], _competitionTopGoalScorersMenu[];
extern uint8_t _squadMenu[], _competitionStatsMenu[], _viewCompetitionsMenu[];
extern uint8_t _managementRecordMenu[];
extern uint8_t _offersMenu[];
extern uint8_t _swosMainMenu[];
extern uint8_t _gotJobOfferMenu[];
static const char *swos_autoskip_menu_name(const void *p)
{
    if (p == _diyCupMenu) return "diyCupMenu";
    if (p == _diyLeagueTournamentMenu) return "diyLeagueTournamentMenu";
    if (p == _chairmanMemosMenu) return "chairmanMemosMenu";
    if (p == _careerMenu) return "careerMenu";
    if (p == _contestMenu) return "contestMenu";
    if (p == _careerOverMenu) return "careerOverMenu";
    if (p == _continueMenu) return "continueMenu";
    if (p == _continueAbortMenu) return "continueAbortMenu";
    if (p == _chooseTeamsMenu) return "chooseTeamsMenu";
    if (p == _selectFilesMenu) return "selectFilesMenu";
    if (p == _designDiyCupMenu) return "designDiyCupMenu";
    if (p == _designDiyLeagueMenu) return "designDiyLeagueMenu";
    if (p == _clubBusinessMenu) return "clubBusinessMenu";
    if (p == _topGoalScorersMenu) return "topGoalScorersMenu";
    if (p == _competitionTopGoalScorersMenu) return "competitionTopGoalScorersMenu";
    if (p == _squadMenu) return "squadMenu";
    if (p == _competitionStatsMenu) return "competitionStatsMenu";
    if (p == _viewCompetitionsMenu) return "viewCompetitionsMenu";
    if (p == _managementRecordMenu) return "managementRecordMenu";
    if (p == _offersMenu) return "offersMenu";
    if (p == _swosMainMenu) return "swosMainMenu";
    if (p == _gotJobOfferMenu) return "gotJobOfferMenu";
    return "unknown";
}
#else
static inline const char *swos_autoskip_menu_name(const void *p) { (void)p; return ""; }
#endif

/* GetKey globals */
extern volatile uint16_t _keyCount;
extern volatile uint8_t _keyBuffer[];
extern uint8_t _keycodeLut[];

/* BlitterCopyOverlayToScreen globals */
extern volatile uintptr_t _frontbufferBasePtr;
extern uint8_t _frontbufferBase[];
extern uint8_t _frontbufferBaseAlt[];
extern uint8_t _frontbufferMaskBuffer[];

/* DrawMenuItemOuterFrame data */
extern uint8_t _outerFrameColorsTable[];

/* DrawMenuItem data */
extern void *_charTables[];
extern uint8_t _numbersBuffer[];
extern uint32_t _smallCharsTable[];

/* diyLeagueScratchBuffer boundary marker */
extern volatile uint8_t _diyLeagueScratchBuffer[];

/* loc_1215BC label (anti-tamper jump target in RestorePreviousMenu stub) */
extern void loc_1215BC(void);

/* ---- External asm functions (C-to-asm bridges still needed) ---- */
/* DrawSprite16Pixels declared in sprites.h */

/* External C functions (already ported) */
extern void WaitForVSync(void);
extern void FadeIn(void);
extern void BlitterCopyPanelToScreen2(void);
extern void Player1StatusProc(void);
extern void Player2StatusProc(void);
extern void PanicHaltLoop(void);

/* ---- String constant for stack overflow ---- */
extern uint8_t _aStackOverflow[];


/* ================================================================
 * CalcMenuEntryAddress
 * ================================================================ */
__attribute__((used, externally_visible))
MenuEntry *CalcMenuEntryAddress(uint16_t ordinal)
{
    return (MenuEntry *)(_currentMenu + MENU_HEADER_SIZE + (uint32_t)ordinal * MENUENTRY_STRIDE);
}

/* ================================================================
 * SetExitMenuFlag
 * ================================================================ */
__attribute__((used, externally_visible))
void SetExitMenuFlag(void)
{
    SWOS_AUTOSKIP_LOG("SetExitMenuFlag: caller=%p exitMenu now 1",
                      __builtin_return_address(0));
    _exitMenu = 1;
}

/* ================================================================
 * SetCurrentEntry
 * ================================================================ */
__attribute__((used, externally_visible))
void SetCurrentEntry(uint16_t index)
{
    MenuEntry *entry = CalcMenuEntryAddress(index);
    Menu *menu = (Menu *)_currentMenu;
    menu->selectedEntry = entry;
    SWOS_AUTOSKIP_LOG("SetCurrentEntry(%u) caller=%p ctrlMask=0x%04x onSelect=%p",
                      (unsigned)index, __builtin_return_address(0),
                      (unsigned)entry->controlMask,
                      (void *)(uintptr_t)entry->onSelect);
}

/* ================================================================
 * Int2Ascii — convert uint16 to decimal ASCII string
 * ================================================================ */
__attribute__((used, externally_visible))
void Int2Ascii(uint16_t value, uint8_t *out)
{
    uint16_t d0 = value;
    uint16_t q;

    if (d0 >= 1000) {
        q = d0 / 1000;
        *out++ = (uint8_t)(q + '0');
        d0 = d0 % 1000;
    }
    if (value >= 100) {
        q = d0 / 100;
        *out++ = (uint8_t)(q + '0');
        d0 = d0 % 100;
    }
    if (value >= 10) {
        q = d0 / 10;
        *out++ = (uint8_t)(q + '0');
        d0 = d0 % 10;
    }
    *out++ = (uint8_t)(d0 + '0');
    *out = 0;
}

/* ================================================================
 * GetKey — read from keyboard buffer, lookup via keycodeLut
 *
 * PC-relative data (keyCount, keyBuffer, keycodeLut) accessed as
 * globals since they are now exported via xdef.
 * ================================================================ */
__attribute__((used, externally_visible))
uint16_t GetKey(void)
{
    uint16_t d0;

    d0 = 0;

    _currentKey = _keyCount;
    if (_keyCount == 0)
        return 0;

read_next_key:
    /* Disable keyboard interrupt */
    _custom->intena = 8;

    d0 = (uint16_t)_keyBuffer[0];

    /* Shift buffer down (9 bytes) */
    _keyBuffer[0] = _keyBuffer[1];
    _keyBuffer[1] = _keyBuffer[2];
    _keyBuffer[2] = _keyBuffer[3];
    _keyBuffer[3] = _keyBuffer[4];
    _keyBuffer[4] = _keyBuffer[5];
    _keyBuffer[5] = _keyBuffer[6];
    _keyBuffer[6] = _keyBuffer[7];
    _keyBuffer[7] = _keyBuffer[8];
    _keyBuffer[8] = _keyBuffer[9];

    _keyCount--;

    /* Re-enable keyboard interrupt */
    _custom->intena = 0x8008;

    d0 = (uint16_t)_keycodeLut[d0];
    if (d0 == 0x3F) {
        /* Invalid key — skip and try next */
        if (_keyCount != 0)
            goto read_next_key;
        d0 = 0;
    }

    _currentKey = d0;
    return d0;
}

/* ================================================================
 * BlitterCopyOverlayToScreen — hardware blitter copy
 * ================================================================ */
#ifdef SWOS_SDL_BUILD
/* SDL build: the Amiga blitter is a no-op (writes go to a stub
 * Custom chip struct), so the original asm-style routine below would
 * silently do nothing. Replace with a plain memcpy of the full
 * interleaved frontbuffer. The source-select logic mirrors the asm:
 * if `frontbufferBasePtr` is currently the primary buffer, the source
 * is the alt buffer; otherwise source = primary. Either way we copy
 * onto whatever `frontbufferBasePtr` currently points at. */
#include <string.h>
__attribute__((used, externally_visible))
void BlitterCopyOverlayToScreen(void)
{
    /* Called at the end of DrawMenu (and at the end of LoadFileEx).
     * By that point WaitForVSync has already swapped buffers, so
     * `frontbufferBasePtr` points at the POST-swap buffer (the one the
     * SDL renderer will now read from), while the OTHER buffer still
     * holds the freshly-drawn menu. We propagate the drawing forward
     * so the newly-active buffer shows the same content on the next
     * render tick. Full-frame copy matches the Amiga
     * BLTSIZE_OVERLAY_TO_SCREEN variant used inside LoadFile; the
     * BLTSIZE_OVERLAY_PANEL (30-row) variant Amiga-DrawMenu uses
     * works there because the bitplane pointers still point at the
     * just-drawn buffer post-swap -- on our SDL renderer that
     * isn't true, so we need the full sync. */
    uint8_t *src = (_frontbufferBasePtr != (uintptr_t)_frontbufferBaseAlt)
                       ? _frontbufferBaseAlt
                       : _frontbufferBase;
    uint8_t *dst = (uint8_t *)_frontbufferBasePtr;
    if (src && dst && src != dst)
        memcpy(dst, src, FRONTBUFFER_SIZE_TOTAL_BYTES);
}
#else
__attribute__((used, externally_visible))
void BlitterCopyOverlayToScreen(void)
{
    uint32_t srcAddr;

    /* Enable blitter DMA */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;

    /* Wait for blitter idle (dummy read + busy-wait) */
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY())
        ;

    /* Disable blitter DMA for setup */
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

    /* Setup blitter registers */
    BLT_W(_custom->bltalwm, BLT_FWM_ALL);
    BLT_W(_custom->bltafwm, BLT_FWM_ALL);
    BLT_W(_custom->bltcon1, 0);
    BLT_W(_custom->bltcon0, BLTCON0_USEA_USED_LF_F0);
    /* Select source: if frontbuffer is Alt, use Base; else use Alt */
    srcAddr = (uintptr_t)_frontbufferBase;
    if (_frontbufferBasePtr != (uintptr_t)_frontbufferBaseAlt)
        srcAddr = (uintptr_t)_frontbufferBaseAlt;

#ifdef AGA
    /* AGA: per-plane blit with interleaved stride */
    BLT_W(_custom->bltamod, (uint16_t)(ROW_STRIDE_BYTES - PLANE_STRIDE));
    BLT_W(_custom->bltdmod, (uint16_t)(ROW_STRIDE_BYTES - PLANE_STRIDE));
    {
        uint8_t *srcPlane = (uint8_t *)srcAddr;
        uint8_t *dstPlane = (uint8_t *)_frontbufferBasePtr;
        int16_t plane;
        for (plane = NUM_PLANES_MINUS1; plane >= 0; plane--)
        {
            _custom->dmacon = (uint16_t)DMACON_BLT_ON;
            while (BLIT_BUSY()) {}
            _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

            BLT_L(_custom->bltapt, (uint32_t)srcPlane);
            BLT_L(_custom->bltdpt, (uint32_t)dstPlane);
            BLT_W(_custom->bltsize, (uint16_t)BLTSIZE_OVERLAY_TO_SCREEN);
            srcPlane += PLANE_STRIDE;
            dstPlane += PLANE_STRIDE;
        }
    }
    /* Wait for last blit */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;
    while (BLIT_BUSY()) {}
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;
#else
    BLT_W(_custom->bltamod, 0);
    BLT_W(_custom->bltdmod, 0);
    /* Set destination to current frontbuffer */
    BLT_L(_custom->bltdpt, _frontbufferBasePtr);
    BLT_L(_custom->bltapt, srcAddr);
    /* Start blit */
    BLT_W(_custom->bltsize, BLTSIZE_OVERLAY_PANEL);
    /* Enable blitter DMA */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;

    /* Wait for blit to finish (dummy read + busy-wait) */
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY())
        ;

    /* Disable blitter DMA */
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

    /* Reset blit size */
    BLT_W(_custom->bltsize, 0x16);
#endif
}
#endif /* SWOS_SDL_BUILD */

/* ================================================================
 * DrawMenuItemBackground — fills rectangle via FillRectangle
 *
 * Input: d0=color, d1=x, d2=y, d3=width, d4=height
 * Reorders to: x, y, w, h, color, buffer
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemBackground(uint16_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    FillRectangle(x, y, w, h, color);
#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget)
        return;
#endif
#ifdef SWOS_SDL_BUILD
    /* An entry's box (not a frame's 1-pixel line, which the PC game draws flat too): a mod may
     * shade it (ModDef menuFill -- the PC game's menu shading). Frame pixels: the offset added. */
    if (w > 1 && h > 1) {
        extern void ModHooks_MenuFill(int32_t colour, int32_t x, int32_t y, int32_t w, int32_t h);
        ModHooks_MenuFill((int32_t)color, (int32_t)x + _menu_draw_x_offset, (int32_t)y, (int32_t)w, (int32_t)h);
    }
#endif
}

/* ================================================================
 * DrawMenuItemBackgroundMasked — masked rectangle
 * ================================================================ */
/* _menu_draw_x_offset is added to the frame buffer's BASE by the drawing primitives:
 * pixels on SDL (one byte a pixel), BYTES of a bitplane row on the Amiga (8 pixels a
 * byte). These two rectangles take an x in pixels: on AGA, where the offset is 2 bytes,
 * adding it as 2 pixels put them 14px left of the text they clear -- over the end of
 * the button beside it (ABORT / EXIT next to "SELECT 2 MORE TEAMS"). */
#ifdef SWOS_SDL_BUILD
#define MENU_DRAW_X_OFFSET_PX   (_menu_draw_x_offset)
#else
#define MENU_DRAW_X_OFFSET_PX   (_menu_draw_x_offset * 8)
#endif

__attribute__((used, externally_visible))
void DrawMenuItemBackgroundMasked(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
#ifdef SWOS_NATIVE_PORTRAIT
    /* The portrait canvas starts with a fresh background on each draw. */
    if (g_portraitMenuTarget)
        return;
#endif
    /* Widescreen: align the masked (transparent) background with the centered
     * frame/text/items, which draw at x + _menu_draw_x_offset via the base-shifted
     * primitives. Both the mask read and the front write shift by the offset. Without
     * this the masked bg lands un-centered (corrupt menu item in masked-bg states).
     * Same fix as BlitMaskedRectAltToFront. 0 on Amiga / non-widescreen. */
    RectRowMaskedApplyScreenOffset((uint16_t)(x + MENU_DRAW_X_OFFSET_PX), y, w, h,
                                    _frontbufferMaskBuffer, (uint8_t *)_frontbufferBasePtr);
}

/* ================================================================
 * DrawMenuItemInnerFrame — 1-pixel inner frame (4 border strips)
 *
 * d0=color, d1=x, d2=y, d3=width, d4=height
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemInnerFrame(uint16_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    /* Top border (full width, height=1) */
    DrawMenuItemBackground(color, x, y, w, 1);
    /* Left border (width=1, full height) */
    DrawMenuItemBackground(color, x, y, 1, h);
    /* Bottom border (full width, height=1) */
    DrawMenuItemBackground(color, x, y + h - 1, w, 1);
    /* Right border (width=1, full height) */
    DrawMenuItemBackground(color, x + w - 1, y, 1, h);
}

/* ================================================================
 * DrawMenuItemOuterFrame — 4-pixel colored frame using color table
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemOuterFrame(uint16_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    uint8_t topLeftColor, bottomRightColor;

    topLeftColor = _outerFrameColorsTable[color * 2];
    bottomRightColor = _outerFrameColorsTable[color * 2 + 1];

    /* Top border (full width, height=1) */
    DrawMenuItemBackground((uint16_t)(int8_t)topLeftColor, x, y, w, 1);
    /* Left border (width=1, full height) */
    DrawMenuItemBackground((uint16_t)(int8_t)topLeftColor, x, y, 1, h);
    /* Bottom border (full width, height=1) */
    DrawMenuItemBackground((uint16_t)(int8_t)bottomRightColor, x, y + h - 1, w, 1);
    /* Right border (width=1, full height) */
    DrawMenuItemBackground((uint16_t)(int8_t)bottomRightColor, x + w - 1, y, 1, h);
}

/* ================================================================
 * DrawMenuBackWithCheck — conditional background erase
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuBackWithCheck(MenuEntry *entry)
{
    if (entry->isInvisible == 0)
        return;
    if (entry->alreadyDrawn == 0)
        return;

    entry->alreadyDrawn = entry->alreadyDrawn << 8;

    if (entry->dwWidth == 0)
        return;
    if (entry->dwHeight == 0)
        return;

    if (_forceDrawTransparentMenuItems) {
        DrawMenuItemBackground(15, entry->x, entry->y, entry->dwWidth, entry->dwHeight);
    } else {
        DrawMenuItemBackgroundMasked(entry->x, entry->y, entry->dwWidth, entry->dwHeight);
    }
}

/* ================================================================
 * DrawBackAllItems — draw background for invisible items
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawBackAllItems(uint16_t maxItems, MenuEntry *firstEntry)
{
    int16_t i;
    MenuEntry *entry = firstEntry;

    for (i = (int16_t)maxItems - 1; i >= 0; i--) {
        if (entry->isInvisible != 0) {
            DrawMenuBackWithCheck(entry);
        }
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }
}

/* ================================================================
 * CallDrawMenuItem — double-buffered draw with vsync
 * ================================================================ */
#ifdef SWOS_NATIVE_PORTRAIT
typedef void (*PortraitLayout)(Menu *, int);
static PortraitLayout menu_portrait_layout(void);
static uintptr_t s_preparingPortraitMenu;
static struct {
    uintptr_t menu;
    uint8_t slot[128];
    uint8_t visible[128];
    uint8_t scratch[128];
    int count, capacity, first, left, width, contentTop, contentBottom;
    int lineup;
    uint16_t formY[128];
    int formReady;
} s_playerList;
static int s_paintingPlayer;

static int portrait_redraw_partial(void)
{
    if (g_portraitMenuTarget ||
        (s_preparingPortraitMenu && s_preparingPortraitMenu == _currentMenuPtr))
        return 1;
    if (!Platform_PortraitMenuActive())
        return 0;
    DrawMenu();
    return 1;
}
#endif

__attribute__((used, externally_visible))
void CallDrawMenuItem(MenuEntry *entry)
{
#ifdef SWOS_SDL_BUILD
    /* The Amiga "double-flush" pattern (draw, vsync, draw, vsync) is
     * how the original code keeps both buffers in sync after a partial
     * redraw — each draw goes to one buffer; the swap inside vsync
     * makes the OTHER buffer the new drawing target, so a second draw
     * lands in it too.
     *
     * On SDL each `WaitForVSync` is a visible frame present. Doing
     * the double-flush emits TWO present cycles per partial redraw,
     * and a transition like PlayMatchChangeTactics chains 5+ of
     * these — every present shows slightly different intermediate
     * state and the user sees flicker.
     *
     * Same end-state, fewer visible frames: draw once, vsync (which
     * presents the new state), then memcpy the displayed buffer to
     * the now-drawing-target buffer so both are in sync. No second
     * present required. */
#ifdef SWOS_NATIVE_PORTRAIT
    if (portrait_redraw_partial())
        return;
#endif
    DrawMenuBackWithCheck(entry);
    DrawMenuItem(entry);
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#else
    DrawMenuBackWithCheck(entry);
    DrawMenuItem(entry);
    WaitForVSync();
    DrawMenuBackWithCheck(entry);
    DrawMenuItem(entry);
    WaitForVSync();
#endif
}

#ifdef SWOS_SDL_BUILD
/* ================================================================
 * SWOS_MENU_OVERLAP=1: report what a screen draws on top of itself (docs/MENUS.md
 * "Overlaps"). Data the original never had -- a world's 55 European countries, a
 * pack's long competition names -- can outgrow a layout made for 96/97; the menu
 * draws it anyway. Two findings, each logged once as an [overlap] line:
 *   text   a string wider than the entry it is drawn in;
 *   boxes  two visible entries with filled backgrounds that intersect.
 * A text entry over a filled backdrop entry is the normal layering, not a finding.
 * ================================================================ */
#include "menu_symbols.h"
#include "cal_label.h"
#include <stdarg.h>

static int32_t menu_overlap_on(void)
{
    static int8_t s_on = -1;
    if (s_on < 0) {
        const char *v = getenv("SWOS_MENU_OVERLAP");
        s_on = (v && v[0] && v[0] != '0') ? 1 : 0;
    }
    return s_on;
}

/* The menu's name for the log: its onInit (else onDraw) callback's symbol. */
static const char *menu_overlap_name(void)
{
    const Menu *m = (const Menu *)_currentMenu;
    void *fn = m ? (void *)(m->onInit ? m->onInit : m->onDraw) : 0;
    int32_t i;
    if (!fn)
        return "?";
    for (i = 0; i < _menuSymbolsCount; i++)
        if (_menuSymbols[i].kind == SYM_FUNC && _menuSymbols[i].ptr == fn)
            return _menuSymbols[i].name;
    return "?";
}

/* Once per finding: a small set of hashes of what was reported. */
static int32_t menu_overlap_new(uint32_t h)
{
    static uint32_t s_seen[1024];
    static int32_t s_n;
    int32_t i;
    for (i = 0; i < s_n; i++)
        if (s_seen[i] == h)
            return 0;
    if (s_n < (int32_t)(sizeof s_seen / sizeof s_seen[0]))
        s_seen[s_n++] = h;
    return 1;
}

static uint32_t menu_overlap_hash(uint32_t h, const uint8_t *s)
{
    while (s && *s)
        h = (h ^ *s++) * 16777619u;
    return h;
}

/* What a full redraw put on screen: each text's visible span and its entry. */
typedef struct { int16_t x0, y0, x1, y1; uint16_t ordinal; char text[48]; } MenuOverlapText;
static MenuOverlapText s_ovText[256];
static int32_t s_ovTexts, s_ovCollect;

static int32_t text_width_n(const uint8_t *text, int32_t n, uint8_t *charTable)
{
    uint8_t buf[128];
    if (n <= 0)
        return 0;
    if (n > (int32_t)sizeof buf - 1)
        n = (int32_t)sizeof buf - 1;
    memcpy(buf, text, (size_t)n);
    buf[n] = 0;
    return GetTextWidth(buf, charTable);
}

/* Record where a text lands: the drawing code's own arithmetic (DrawMenuText*),
 * trimmed of leading and trailing spaces, which draw nothing. */
static void menu_overlap_text(const MenuEntry *e, uint8_t *text, uint8_t *charTable,
                              uint16_t textY, uint16_t flags)
{
    MenuOverlapText *t;
    int32_t len = (int32_t)strlen((const char *)text), a = 0, b = len, w, x0;
    if (!s_ovCollect || s_ovTexts >= (int32_t)(sizeof s_ovText / sizeof s_ovText[0]))
        return;
    while (a < len && text[a] == ' ')
        a++;
    while (b > a && text[b - 1] == ' ')
        b--;
    if (a == b)
        return;
    w = GetTextWidth(text, charTable);
    if (flags & (1 << 15))
        x0 = (int16_t)e->x + (e->background != NO_BACKGROUND ? 2 : 0);
    else if (flags & (1 << 14))
        x0 = (int16_t)e->x + e->dwWidth - 1 - (e->background != NO_BACKGROUND ? 2 : 0) - w + 1;
    else
        x0 = (int16_t)e->x + (e->dwWidth >> 1) - ((w + 1) >> 1);
    t = &s_ovText[s_ovTexts++];
    t->x0 = (int16_t)(x0 + text_width_n(text, a, charTable));
    t->x1 = (int16_t)(x0 + text_width_n(text, b, charTable) - 1);   /* inclusive */
    t->y0 = (int16_t)textY;
    t->y1 = (int16_t)(textY + *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT) - 1);
    t->ordinal = e->ordinal;
    snprintf(t->text, sizeof t->text, "%.*s", (int)(b - a), (const char *)text + a);
}

static int32_t menu_overlap_solid(const MenuEntry *e)
{
    return !e->isInvisible && e->dwWidth > 0 && e->dwHeight > 0 &&
           e->background == ENTRY_FRAME_AND_BACK_COLOR && (e->bgColor & 0xF) != 0;
}

/* Rectangles as inclusive x0,y0,x1,y1. */
static int32_t ov_cross(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1,
                        int32_t bx0, int32_t by0, int32_t bx1, int32_t by1)
{
    return ax0 <= bx1 && bx0 <= ax1 && ay0 <= by1 && by0 <= ay1;
}
static int32_t ov_inside(int32_t ax0, int32_t ay0, int32_t ax1, int32_t ay1,
                         int32_t bx0, int32_t by0, int32_t bx1, int32_t by1)
{
    return ax0 >= bx0 && ax1 <= bx1 && ay0 >= by0 && ay1 <= by1;
}

static void menu_overlap_report(uint32_t key, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void menu_overlap_report(uint32_t key, const char *fmt, ...)
{
    const char *name = menu_overlap_name();
    va_list ap;
    if (!menu_overlap_new(menu_overlap_hash(key, (const uint8_t *)name)))
        return;
    fprintf(stderr, "[overlap] %s: ", name);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* SWOS_MENU_OVERLAP_WIDTHS=<file>: once, each line of the file measured in the small and
 * the big font -- "[widths] <small> <big> <text>" -- so names that never reach a screen
 * in a test run (a world's every division) can be checked against a column's room; and
 * each line's fixture-list label, "[calfit] <text> => <label>" (cal_label.c). */
static void menu_overlap_widths(void)
{
    static int32_t s_done;
    const char *path = getenv("SWOS_MENU_OVERLAP_WIDTHS");
    char line[256];
    FILE *f;
    if (s_done || !path || !*path || !_charTables[0] || !_charTables[1])
        return;
    s_done = 1;
    if (!(f = fopen(path, "r"))) {
        fprintf(stderr, "[widths] cannot open %s\n", path);
        return;
    }
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) {
            uint8_t fit[32];
            fprintf(stderr, "[widths] %d %d %s\n", (int)GetTextWidth((uint8_t *)line, (uint8_t *)_charTables[0]),
                    (int)GetTextWidth((uint8_t *)line, (uint8_t *)_charTables[1]), line);
            fprintf(stderr, "[calfit] %s => %s\n", line,
                    (const char *)CalLabel_Fit((const uint8_t *)line, fit, (int32_t)sizeof fit));
        }
    }
    fclose(f);
}

/* SWOS_TEXT_FIT=1: every built-in menu unpacked into a scratch copy (the one on screen is left
 * alone) and each label measured in its own font against its own box -- a string table's every
 * value, not only the one showing -- in the language this run loaded (--language=xx). Each that
 * does not fit is a "[textfit]" line in SWOS.log; then the game quits. Labels set by code at run
 * time (names, numbers) are not seen: those are the overlap check's (SWOS_MENU_OVERLAP). */
static int32_t is_ui_string(const void *p)
{
    extern const struct { const char *name; void *addr; } _stringSymbols[];
    extern const int _stringSymbolsCount;
    for (int32_t i = 0; i < _stringSymbolsCount; i++)
        if (_stringSymbols[i].addr == p)
            return 1;
    return 0;
}

static int32_t fit_check(const char *menu, const MenuEntry *e, int32_t ordinal, const uint8_t *text,
                         uint8_t *charTable)
{
    extern const char *tr_ptr(const void *);
    const char *t = tr_ptr(text);
    const uint8_t *s = t ? (const uint8_t *)t : text;
    int32_t len = (int32_t)strlen((const char *)s), a = 0, b = len, w, room;
    while (a < len && s[a] == ' ')
        a++;
    while (b > a && s[b - 1] == ' ')
        b--;
    if (a == b)
        return 0;
    w = text_width_n(s + a, b - a, charTable);
    room = (int32_t)e->dwWidth - (e->background != NO_BACKGROUND ? 4 : 0);   /* (2 px each side) */
    if (room <= 0 || w <= room)
        return 0;
    fprintf(stderr, "[textfit] %s entry %d: \"%.*s\" is %d px, its box has %d\n", menu, (int)ordinal,
            (int)(b - a), (const char *)s + a, (int)w, (int)room);
    return 1;
}

void MenuTextFit_Sweep(void)
{
    extern int MenuJson_StaticCount(void);
    extern const char *MenuJson_StaticName(int i);
    extern uint8_t *MenuJson_StaticMenu(int i);
    static uint8_t scratch[8 * 1024 + 80 * 1024] __attribute__((aligned(8)));
    static int32_t done;
    const ptrdiff_t entOff = (uint8_t *)_menuEntries - (uint8_t *)_currentMenu;
    int32_t menus = 0, labels = 0, over = 0;
    if (done || !getenv("SWOS_TEXT_FIT") || !_charTables[0] || !_charTables[1])
        return;
    done = 1;
    menu_overlap_widths();              /* (SWOS_MENU_OVERLAP_WIDTHS=<file>: candidates measured too) */
    for (int32_t m = 0; m < MenuJson_StaticCount(); m++) {
        uint8_t *packed = MenuJson_StaticMenu(m);
        if (!packed)
            continue;
        UnpackMenu(packed, scratch);
        menus++;
        const Menu *menu = (const Menu *)scratch;
        for (int32_t i = 0; i < (int32_t)menu->numEntries; i++) {
            const MenuEntry *e = (const MenuEntry *)(scratch + entOff + i * MENUENTRY_STRIDE);
            uint8_t *charTable = (uint8_t *)_charTables[((e->stringFlags & STR_FLAGS_MASK) >> 2) / 4];
            if (e->dwWidth <= 0 || !charTable || !e->fg)
                continue;
            if (e->content == ENTRY_STRING) {
                labels++;
                over += fit_check(MenuJson_StaticName(m), e, i, (const uint8_t *)e->fg, charTable);
            } else if (e->content == ENTRY_STRING_TABLE) {
                struct __attribute__((packed)) { void *indexPtr; uint16_t base; } *hdr = (void *)e->fg;
                void **values = (void **)((uint8_t *)hdr + sizeof *hdr);
                /* (a table does not say how long it is: its values while each is a UI string) */
                for (int32_t k = 0; k < 16 && values[k] && is_ui_string(values[k]); k++) {
                    labels++;
                    over += fit_check(MenuJson_StaticName(m), e, i, (const uint8_t *)values[k], charTable);
                }
            }
        }
    }
    fprintf(stderr, "[textfit] %d menus, %d labels: %d too wide for their box\n", (int)menus, (int)labels,
            (int)over);
    fflush(stderr);
    exit(over ? 1 : 0);
}

/* After a full redraw: boxes that cross without one holding the other; texts that
 * cross each other; a text that crosses the edge of another entry's box. */
static void menu_overlap_check(void)
{
    const Menu *m = (const Menu *)_currentMenu;
    int32_t i, j, n = m ? m->numEntries : 0;
    MenuEntry *a, *b;
#define BOX(e) (int16_t)(e)->x, (int16_t)(e)->y, (int16_t)(e)->x + (e)->dwWidth - 1, (int16_t)(e)->y + (e)->dwHeight - 1
    for (i = 0; i < n; i++) {
        a = (MenuEntry *)((uint8_t *)_menuEntries + i * MENUENTRY_STRIDE);
        if (!menu_overlap_solid(a))
            continue;
        for (j = i + 1; j < n; j++) {
            b = (MenuEntry *)((uint8_t *)_menuEntries + j * MENUENTRY_STRIDE);
            if (!menu_overlap_solid(b) || !ov_cross(BOX(a), BOX(b)) ||
                ov_inside(BOX(a), BOX(b)) || ov_inside(BOX(b), BOX(a)))
                continue;
            menu_overlap_report(0x5a5a0000u ^ (uint32_t)a->ordinal << 8 ^ b->ordinal,
                                "boxes #%u (x %d y %d %dx%d) and #%u (x %d y %d %dx%d) cross",
                                (unsigned)a->ordinal, (int)(int16_t)a->x, (int)(int16_t)a->y,
                                (int)a->dwWidth, (int)a->dwHeight, (unsigned)b->ordinal,
                                (int)(int16_t)b->x, (int)(int16_t)b->y, (int)b->dwWidth, (int)b->dwHeight);
        }
    }
    for (i = 0; i < s_ovTexts; i++) {
        const MenuOverlapText *t = &s_ovText[i], *u;
        for (j = i + 1; j < s_ovTexts; j++) {
            u = &s_ovText[j];
            if (u->ordinal == t->ordinal || !ov_cross(t->x0, t->y0, t->x1, t->y1, u->x0, u->y0, u->x1, u->y1))
                continue;
            menu_overlap_report(menu_overlap_hash(menu_overlap_hash(0x7e7e0000u, (const uint8_t *)t->text),
                                                  (const uint8_t *)u->text),
                                "text \"%s\" (#%u, x %d-%d y %d) and \"%s\" (#%u, x %d-%d y %d) cross",
                                t->text, (unsigned)t->ordinal, t->x0, t->x1, t->y0,
                                u->text, (unsigned)u->ordinal, u->x0, u->x1, u->y0);
        }
        for (j = 0; j < n; j++) {
            b = (MenuEntry *)((uint8_t *)_menuEntries + j * MENUENTRY_STRIDE);
            if (b->ordinal == t->ordinal || !menu_overlap_solid(b) ||
                !ov_cross(t->x0, t->y0, t->x1, t->y1, BOX(b)) || ov_inside(t->x0, t->y0, t->x1, t->y1, BOX(b)))
                continue;
            menu_overlap_report(menu_overlap_hash(0x3c3c0000u ^ b->ordinal, (const uint8_t *)t->text),
                                "text \"%s\" (#%u, x %d-%d y %d) crosses the edge of box #%u (x %d y %d %dx%d)",
                                t->text, (unsigned)t->ordinal, t->x0, t->x1, t->y0, (unsigned)b->ordinal,
                                (int)(int16_t)b->x, (int)(int16_t)b->y, (int)b->dwWidth, (int)b->dwHeight);
        }
    }
#undef BOX
}
#endif

/* ================================================================
 * DrawMenuItem — main menu item renderer
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItem(MenuEntry *entry)
{
    uint16_t bg, content;
    uint16_t sprIdx;
    uint8_t *textPtr;
    uint8_t *charTable;
    uint16_t flags, flagsMask, textY, textX, textColor;
    uint16_t charHeight, entryHeight;
#ifdef SWOS_NATIVE_PORTRAIT
    MenuEntry native;
    int overridden = 0;
    unsigned previousTextEntry = 0;
#endif

    if (entry->isInvisible) {
#ifdef SWOS_NATIVE_PORTRAIT
        if (g_portraitMenuTarget) {
            MenuEntry effective = *entry;
            PortraitOverrides_Apply(&effective);
            PortraitOverrides_TraceResolved(entry, &effective);
        }
#endif
        return;
    }

    /* Mark as drawn */
    entry->alreadyDrawn = 1;

    /* Call beforeDraw callback — a5 = entry in original asm */
#ifdef SWOS_NATIVE_PORTRAIT
    const int preview = g_portraitMenuTarget && PortraitPreview_IsFixture();
#else
    const int preview = 0;
#endif
    int drawCallback = !preview;
#ifdef SWOS_NATIVE_PORTRAIT
    extern void DIYLeagueTournament16BeforeDraw(MenuEntry *);
    if (preview && entry->beforeDraw == DIYLeagueTournament16BeforeDraw)
        drawCallback = 1;
#endif
    if (entry->beforeDraw != 0 && drawCallback) {
#ifdef SWOS_NATIVE_PORTRAIT
        const int rowContext = s_paintingPlayer;
        const int playerRow = g_portraitMenuTarget && entry->ordinal < sizeof s_playerList.visible &&
            s_playerList.visible[entry->ordinal] == 1;
        int adjusted = 0;
        int oldShift = 0;
        MenuEntry row;
        if (playerRow) {
            row = *entry;
            MenuEntry effective = row;
            adjusted = PortraitOverrides_Apply(&effective);
            if (effective.isInvisible)
                return;
            if (adjusted) {
                entry->x = effective.x;
                entry->y = effective.y;
                entry->dwWidth = effective.dwWidth;
                entry->dwHeight = effective.dwHeight;
                if (!s_playerList.lineup)
                    oldShift = PortraitOverrides_RowShift(entry->x - row.x);
            }
            s_paintingPlayer = entry->ordinal + 1;
        }
#endif
        CallMenuOnSelect((void *)entry->beforeDraw, entry);
#ifdef SWOS_NATIVE_PORTRAIT
        s_paintingPlayer = rowContext;
        if (adjusted) {
            if (!s_playerList.lineup)
                PortraitOverrides_RowShift(oldShift);
            entry->x = row.x;
            entry->y = row.y;
            entry->dwWidth = row.dwWidth;
            entry->dwHeight = row.dwHeight;
        }
#endif
        if (entry->isInvisible) {
#ifdef SWOS_NATIVE_PORTRAIT
            if (g_portraitMenuTarget) {
                MenuEntry effective = *entry;
                PortraitOverrides_Apply(&effective);
                PortraitOverrides_TraceResolved(entry, &effective);
            }
#endif
            return;
        }
    }

#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget) {
        native = *entry;
        PortraitOverrides_TraceEntry(entry);
        overridden = PortraitOverrides_Apply(entry);
        PortraitOverrides_RecordHitbox(entry);
        PortraitOverrides_TraceResolved(&native, entry);
        if (overridden && entry->isInvisible)
            goto restore_layout;
    }
#endif

#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget)
        previousTextEntry = PortraitOverrides_TextEntry(entry->ordinal);
#endif

    /* deadVar03 check — if set, skip to afterDraw */
    if (_deadVar03 != 0)
        goto post_draw_callback;

    /* ---- Background rendering ---- */
    bg = entry->background;

    if (bg != NO_BACKGROUND) {
        if (bg == ENTRY_FRAME_AND_BACK_COLOR) {
            uint16_t x = entry->x;
            uint16_t y = entry->y;
            uint16_t w = entry->dwWidth;
            uint16_t h = entry->dwHeight;
            uint16_t bgColor = entry->bgColor & 0xF;

            if (bgColor == 0) {
                if (_forceDrawTransparentMenuItems) {
                    DrawMenuItemBackground(YELLOW_GREEN_BLACK_15, x, y, w, h);
                } else {
                    DrawMenuItemBackgroundMasked(x, y, w, h);
                }
            } else {
                if (h <= 8) {
                    DrawMenuItemBackground(bgColor, x, y, w, h);
                } else {
                    DrawMenuItemBackground(bgColor, x, y, w, h);
                    DrawMenuItemOuterFrame(bgColor, x, y, w, h);
                }

                /* Inner frame if high nibble is non-zero */
                {
                    uint16_t frameColor = (entry->bgColor & 0xF0) >> 4;
                if (frameColor != 0 && w > 2 && h > 2) {
                        DrawMenuItemInnerFrame(frameColor, x + 1, y + 1, w - 2, h - 2);
                    }
                }
            }
        } else if (bg == ENTRY_SPRITE1) {
            uint16_t sprIdx = entry->bgColor;
#ifdef SWOS_NATIVE_PORTRAIT
            if (g_portraitMenuTarget)
                PortraitOverrides_DrawSprite(entry, sprIdx, 0);
            else
#endif
            DrawSprite16Pixels(sprIdx, entry->x, entry->y);
        } else if (bg == ENTRY_FUNC1) {
            /* Original asm passes x in d1, y in d2 as register params.
             * The unpacker stored the function pointer as a 32-bit value
             * in the bg slot; reading the field directly is portable. */
            if (!preview)
                CallMenuFuncWithXY((void *)entry->bg, entry->x, entry->y);
        } else {
            _panicReasonCode = 0x1209;
            PanicHaltLoop();
#ifdef SWOS_NATIVE_PORTRAIT
            goto restore_layout;
#else
            return;
#endif
        }
    }

    /* ---- Foreground/content rendering ---- */
    content = entry->content;
#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget && (entry->stringFlags & (1 << 13)) &&
        _menuTextBlinkCounter >= 24)
        content = NO_FOREGROUND;
#endif

    if (content == NO_FOREGROUND)
        goto post_draw_callback;

    if (content == ENTRY_STRING) {
        /* 0xFFFFFFFF is the sentinel set by MENU_CMD_TEXT_NO_PTR (opcode
         * 22). Original flow: the game runtime stores the real pointer
         * (e.g. the selected team's name for the START button) before
         * drawing; until something overwrites the sentinel we must not
         * dereference it. */
        if (entry->fg == 0 || entry->fg == 0xFFFFFFFF)
            goto post_draw_callback;
        textPtr = (uint8_t *)entry->fg;
        goto fg_text_common;
    }

    if (content == ENTRY_SPRITE2) {
        sprIdx = entry->fgWord;
        goto fg_sprite_draw;
    }

    if (content == ENTRY_STRING_TABLE) {
        /* Layout: { void *indexPtr; uint16_t base; void *entries[N]; }
         * (packed). On 32-bit indexPtr at 0, base at 4, entries at 6.
         * On 64-bit indexPtr at 0 (8 bytes), base at 8, entries at 10.
         * Use sizeof() of the header so the offsets stay correct on
         * both targets. The auto-generated tables in
         * swos_amiga_ptr_imports.c declare matching packed struct
         * types — see e.g. diyPitchTypeOrSeasonStrTable. */
        struct __attribute__((packed)) MenuStringTableHeader {
            void    *indexPtr;
            uint16_t base;
        };
        struct MenuStringTableHeader *hdr =
            (struct MenuStringTableHeader *)entry->fg;
        if (preview && !hdr)
            goto post_draw_callback;
        const uint16_t index = preview ? 0 : *(uint16_t *)hdr->indexPtr - hdr->base;
        void **entries = (void **)((uint8_t *)hdr + sizeof(*hdr));
        textPtr = (uint8_t *)entries[index];
        if (preview && !textPtr)
            goto post_draw_callback;
        goto fg_text_common;
    }

    if (content == ENTRY_MULTI_LINE_TEXT) {
        uint8_t *multiData;
        int16_t numLines, lineSpacing;
        uint16_t mlY;

        if (entry->fg == 0)
            goto post_draw_callback;

        flags = entry->stringFlags;
        flagsMask = (flags & STR_FLAGS_MASK) >> 2;
        charTable = (uint8_t *)_charTables[flagsMask / 4];
        charHeight = *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT);
#ifdef SWOS_NATIVE_PORTRAIT
        if (overridden) {
            g_portraitGlyphScale = PortraitOverrides_FontScale(entry->ordinal);
            charHeight = PortraitScale(charHeight, g_portraitGlyphScale);
        }
#endif

        multiData = (uint8_t *)entry->fg;
        numLines = (int16_t)(int8_t)*multiData++;
        if (numLines == 0)
            goto post_draw_callback;

        /* Calculate vertical spacing */
        {
            int32_t freeSpace = (int32_t)entry->dwHeight - (int32_t)charHeight * numLines;
            lineSpacing = (int16_t)(freeSpace / (int16_t)(numLines + 1));
        }

        textX = (entry->dwWidth >> 1) + entry->x;
        mlY = entry->y + (uint16_t)lineSpacing;
        lineSpacing += charHeight;

        numLines -= 1; /* dbf-style: asm does addq #1 (for div), then subq #2, so counter = numLines-1 */

        {
            int16_t i;
            for (i = numLines; i >= 0; i--) {
                textColor = flags & STR_COLOR_MASK;
                if (textColor == 0)
                    textColor = 2;
                DrawMenuTextCentered(textX, mlY, textColor, multiData, charTable);
                mlY += (uint16_t)lineSpacing;
                /* Skip to next null-terminated string */
                while (*multiData != 0)
                    multiData++;
                multiData++;
            }
        }
        goto post_draw_callback;
    }

    if (content == ENTRY_NUMBER) {
        Int2Ascii(entry->fgWord, _numbersBuffer);
        textPtr = _numbersBuffer;
        goto fg_text_common;
    }

    if (content == ENTRY_FUNC2) {
        /* Original asm passes x in d1, y in d2 as register params */
        if (!preview)
            CallMenuFuncWithXY((void *)entry->fg, entry->x, entry->y);
        goto post_draw_callback;
    }

    if (content == ENTRY_SPRITE_COPY) {
        uint8_t *copyData = (uint8_t *)entry->fg;
        uint16_t srcIdx = *(uint16_t *)copyData;
        uint16_t dstIdx = *(uint16_t *)(copyData + 2);

        CopySprite(srcIdx, dstIdx, 0, 0);
        ConvertSpriteColors(dstIdx, (uint16_t *)(copyData + 4));

        sprIdx = dstIdx;
        goto fg_sprite_draw;
    }

    /* Unknown content type */
    _panicReasonCode = 0x1209;
    PanicHaltLoop();
#ifdef SWOS_NATIVE_PORTRAIT
    goto restore_layout;
#else
    return;
#endif

fg_sprite_draw:
    {
#ifdef SWOS_NATIVE_PORTRAIT
        if (g_portraitMenuTarget) {
            PortraitOverrides_DrawSprite(entry, sprIdx, 1);
            goto post_draw_callback;
        }
#endif
        SpriteGraphics **sprGfxTable = (SpriteGraphics **)_spriteGraphicsPtr;
        SpriteGraphics *sprEntry;
        uint16_t cx, cy;

#ifdef SWOS_SDL_BUILD
        /* The sprite graphics table (`spriteGraphics`) is populated
         * from menus.raw etc. during the Amiga bootstrap; we haven't
         * wired up that pipeline, so the table is a zero-filled stub.
         * Skip the sprite draw rather than dereferencing a null
         * entry pointer. */
        if (!sprGfxTable) goto post_draw_callback;
        sprEntry = sprGfxTable[sprIdx];
        if (!sprEntry) goto post_draw_callback;
#else
        sprEntry = sprGfxTable[sprIdx];
#endif
        cx = (entry->dwWidth >> 1) + entry->x - ((uint16_t)sprEntry->pixWidth >> 1);
        cy = (entry->dwHeight >> 1) + entry->y - ((uint16_t)sprEntry->nlines >> 1);

#ifdef SWOS_SDL_BUILD
        PlayerProfile_Face(entry->ordinal, sprIdx, cx, cy, sprEntry->pixWidth, sprEntry->nlines);
#endif
        DrawSprite16Pixels(sprIdx, cx, cy);
        goto post_draw_callback;
    }

fg_text_common:
    /* Localize for the active language: if textPtr is a compiled UI string
     * symbol (a menu label, a string_table option value, an in-game label such
     * as GROUP A / ROUND 1 set into fg by code, …) swap it for its translation-
     * pool string. No length limit; non-symbol pointers (already-translated pool
     * strings, dynamic buffers) are left unchanged. */
    {
        extern const char *tr_ptr(const void *);
        const char *t = tr_ptr(textPtr);
        if (t) textPtr = (uint8_t *)t;
    }

    /* Common text rendering path */
#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget)
        PortraitOverrides_TraceText(entry->ordinal, textPtr);
#endif
    flags = entry->stringFlags;
    flagsMask = (flags & STR_FLAGS_MASK) >> 2;
    charTable = (uint8_t *)_charTables[flagsMask / 4];
#ifdef SWOS_SDL_BUILD
    if (!charTable) goto post_draw_callback;
#endif
    charHeight = *(uint16_t *)(charTable + CHARTABLE_CHARHEIGHT);
#ifdef SWOS_NATIVE_PORTRAIT
    if (overridden) {
        g_portraitGlyphScale = PortraitOverrides_FontScale(entry->ordinal);
        charHeight = PortraitScale(charHeight, g_portraitGlyphScale);
    }
#endif
    entryHeight = entry->dwHeight;

    /* Vertical centering */
    {
        int16_t diff = (int16_t)entryHeight - (int16_t)charHeight;
        if (diff == 1) {
            textY = entry->y + 1;
        } else if (diff == 3) {
            textY = entry->y + 2;
        } else {
            textY = entry->y + (uint16_t)((int16_t)diff >> 1);
        }
    }

    textColor = flags & STR_COLOR_MASK;
#ifdef SWOS_SDL_BUILD
    if (menu_overlap_on())
        menu_overlap_text(entry, textPtr, charTable, textY, flags);
#endif

    /* Check alignment bits — asm: btst #15 → left, btst #14 → right */
    if (flags & (1 << 15)) {
        /* Bit 15 set: left-aligned */
        textX = entry->x;
        if (entry->background != NO_BACKGROUND)
            textX += 2;
        if (textColor == 0)
            textColor = 2;
        DrawMenuText(textX, textY, textColor, textPtr, charTable);
    } else if (flags & (1 << 14)) {
        /* Bit 14 set: right-aligned */
        textX = entry->x + entry->dwWidth - 1;
        if (entry->background != NO_BACKGROUND)
            textX -= 2;
        if (textColor == 0)
            textColor = 2;
        DrawMenuTextRightAligned(textX, textY, textColor, textPtr, charTable);
    } else {
        /* Default: centered */
        textX = (entry->dwWidth >> 1) + entry->x;
        if (textColor == 0)
            textColor = 2;
        DrawMenuTextCentered(textX, textY, textColor, textPtr, charTable);
    }

post_draw_callback:
#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget)
        PortraitOverrides_TextEntry(previousTextEntry);
    if (overridden)
        g_portraitGlyphScale = 100;
#endif
    if (entry->afterDrawCb != 0 &&
        (!preview
#ifdef SWOS_SDL_BUILD
         || entry->afterDrawCb == MenuDialog_ProfileText
         || entry->afterDrawCb == DrawManagementIdentity
#endif
        )) {
#ifdef SWOS_NATIVE_PORTRAIT
        const int rowContext = s_paintingPlayer;
        const int playerRow = g_portraitMenuTarget && entry->ordinal < sizeof s_playerList.visible &&
            s_playerList.visible[entry->ordinal] == 1;
        const int shift = playerRow && overridden && !s_playerList.lineup;
        const int oldShift = shift ? PortraitOverrides_RowShift(entry->x - native.x) : 0;
        if (playerRow)
            s_paintingPlayer = entry->ordinal + 1;
#endif
        CallMenuOnSelect((void *)entry->afterDrawCb, entry);
#ifdef SWOS_NATIVE_PORTRAIT
        s_paintingPlayer = rowContext;
        if (shift)
            PortraitOverrides_RowShift(oldShift);
#endif
    }
#ifdef SWOS_NATIVE_PORTRAIT
restore_layout:
    if (overridden) {
        entry->x = native.x;
        entry->y = native.y;
        entry->dwWidth = native.dwWidth;
        entry->dwHeight = native.dwHeight;
        entry->isInvisible = native.isInvisible;
        entry->stringFlags = native.stringFlags;
    }
#endif
}

/* ================================================================
 * initMenuEntry — initialize template entry to defaults
 * ================================================================ */
static void initMenuEntry(MenuEntry *tmpl)
{
    tmpl->background = 0;
    tmpl->bg = 0;
    tmpl->content = 0;
    tmpl->fg = 0;
    tmpl->isInvisible = 0;
    tmpl->isDisabled = 0;
    tmpl->leftEntry = -1;
    tmpl->rightEntry = -1;
    tmpl->upEntry = -1;
    tmpl->downEntry = -1;
    tmpl->directionLeft = -1;
    tmpl->directionRight = -1;
    tmpl->directionUp = -1;
    tmpl->directionDown = -1;
    tmpl->skipLeftEntry = -1;
    tmpl->skipRightEntry = -1;
    tmpl->skipUpEntry = -1;
    tmpl->skipDownEntry = -1;
    tmpl->onSelect = 0;
    tmpl->controlMask = 0;
    tmpl->beforeDraw = 0;
    tmpl->afterDrawCb = 0;
}

/* Read a native pointer-width value from the packed stream and advance
 * the cursor. On 32-bit reads 4 bytes (matching the Amiga layout); on
 * 64-bit reads 8 (matching the C `void *` slot in MenuCmd_OnSelect,
 * MenuCmd_TextPtr, etc.). Returning uintptr_t lets the caller assign
 * directly to MenuEntry.bg/fg (uintptr_t) or cast to a function-pointer
 * field. */
static inline uintptr_t unpackReadPtr(uint8_t **pp)
{
    uintptr_t v;
    __builtin_memcpy(&v, *pp, sizeof(v));
    *pp += sizeof(v);
    return v;
}

/* ================================================================
 * UnpackMenu — unpack packed menu data into MenuEntry array
 *
 * packed: source packed menu data
 * dest: destination buffer (currentMenu)
 * ================================================================ */
__attribute__((used, externally_visible, optimize("no-tree-loop-distribute-patterns")))
void UnpackMenu(uint8_t *packed, uint8_t *dest)
{
    uint8_t *a0 = packed;  /* source pointer */
    uint8_t *a1 = dest;    /* destination / current entry write pointer */
    MenuEntry *tmpl = (MenuEntry *)_templateMenuEntry;
    MenuEntry *savedA1 = (MenuEntry *)0;  /* for compact-mode restore (a5) */
    uint8_t *menuBase = dest;  /* a6 = menu base */
    uint16_t compactMode = 0;  /* d2 */
    uint16_t entryCount = 0;   /* d7 */
    uint16_t opcode;
    MenuEntry *curEntry;

#ifdef SWOS_NATIVE_PORTRAIT
    if (dest == (uint8_t *)_currentMenu)
        s_playerList.menu = 0;
#endif
    _menuX = 0;
    _menuY = 0;
    initMenuEntry(tmpl);

    /* Copy menu header.
     *
     * Source layout (MenuHeader): 3 void* + 1 uint32_t defaultEntry.
     * Dest layout   (Menu)      : 3 fn-ptr + 1 MenuEntry* selectedEntry
     *                              + uint16_t numEntries + uint32_t endOfMenuPtr.
     *
     * On 32-bit the pointer slots are 4 bytes; on 64-bit they grow to 8.
     * The 4th source field is a uint32_t ordinal that ActivateMenu later
     * resolves to a real MenuEntry* via CalcMenuEntryAddress, so we copy
     * just the 4 ordinal bytes into the low half of selectedEntry. Use
     * field-typed access so the pointer width round-trips for both
     * targets without a per-bitness branch. */
    {
        struct __attribute__((packed)) PackedHdr {
            void    *onInitPtr;
            void    *onReturnPtr;
            void    *onDrawPtr;
            uint32_t defaultEntry;
        } *srcHdr = (struct PackedHdr *)a0;
        Menu *dstMenu = (Menu *)a1;
        dstMenu->onInit        = (MenuVoidFn)srcHdr->onInitPtr;
        dstMenu->afterDraw     = (MenuVoidFn)srcHdr->onReturnPtr;
        dstMenu->onDraw        = (MenuVoidFn)srcHdr->onDrawPtr;
        dstMenu->selectedEntry = (MenuEntry *)(uintptr_t)srcHdr->defaultEntry;
        a0 += sizeof(*srcHdr);
    }

    a1 += MENU_HEADER_SIZE;

    /* OpenSWOS extension (docs/MENUS.md §0a): an optional flags word directly
     * after the header. It is only recognised here, where the stream is always in
     * wide-coords mode and 0xFC18 would be an entry at x = -1000, so no original
     * menu can be misread as carrying it. */
    s_menuFlags = 0;
    if (*(uint16_t *)a0 == MENU_FLAGS_MARKER) {
        s_menuFlags = *(uint16_t *)(a0 + 2);
        a0 += 4;
    }

parse_loop:
    /* Check for end marker (64537 = 0xFC19) */
    if (*(uint16_t *)a0 == 64537)
        goto finish_menu;

    /* Check for set_xy command (64538 = 0xFC1A) */
    if (*(uint16_t *)a0 == 64538) {
        a0 += 2;
        _menuX = *(uint16_t *)a0; a0 += 2;
        _menuY = *(uint16_t *)a0; a0 += 2;
        goto parse_loop;
    }

    /* Check for save-to-template command (64539 = 0xFC1B) */
    if (*(uint16_t *)a0 == 64539) {
        savedA1 = (MenuEntry *)a1;
        a1 = (uint8_t *)tmpl;
        a0 += 2;
        goto apply_template_and_parse_type;
    }

    /* Check for reset-template command (64540 = 0xFC1C) */
    if (*(uint16_t *)a0 == 64540) {
        initMenuEntry(tmpl);
        a0 += 2;
        goto parse_loop;
    }

apply_template_and_parse_type:
    /* Copy template fields to current entry */
    curEntry = (MenuEntry *)a1;
    curEntry->background = tmpl->background;
    curEntry->bg = tmpl->bg;
    curEntry->content = tmpl->content;
    curEntry->stringFlags = tmpl->stringFlags;
    curEntry->fg = tmpl->fg;
    curEntry->isInvisible = tmpl->isInvisible;
    curEntry->isDisabled = tmpl->isDisabled;
    curEntry->leftEntry = tmpl->leftEntry;
    curEntry->rightEntry = tmpl->rightEntry;
    curEntry->upEntry = tmpl->upEntry;
    curEntry->downEntry = tmpl->downEntry;
    *(uint32_t *)((uint8_t *)curEntry + 12) = *(uint32_t *)((uint8_t *)tmpl + 12);
    *(uint32_t *)((uint8_t *)curEntry + 16) = *(uint32_t *)((uint8_t *)tmpl + 16);
    curEntry->onSelect = tmpl->onSelect;
    curEntry->controlMask = tmpl->controlMask;
    curEntry->beforeDraw = tmpl->beforeDraw;
    curEntry->afterDrawCb = tmpl->afterDrawCb;

    /* Clear alreadyDrawn */
    curEntry->alreadyDrawn = 0;

    /* Read position based on compact mode */
    {
        uint16_t word0 = *(uint16_t *)a0;
        if (word0 == 0xFFFF) {
            /* Switch to compact mode */
            compactMode = 1;
            a0 += 2;
        } else if (word0 == 0xFFFE) {
            /* Switch to normal mode */
            compactMode = 0;
            a0 += 2;
        }
    }

    if (compactMode) {
        /* Compact: 4 bytes (x, y, w, h as uint8) */
        uint16_t val;
        val = (uint16_t)*a0++; val += 24; val += _menuX;
        curEntry->x = val;
        val = (uint16_t)*a0++; val += 36; val += _menuY;
        curEntry->y = val;
        val = (uint16_t)*a0++;
        curEntry->dwWidth = val;
        val = (uint16_t)*a0++;
        curEntry->dwHeight = val;
    } else {
        /* Normal: 8 bytes (x, y, w, h as uint16) */
        curEntry->x = *(uint16_t *)a0 + 24 + _menuX; a0 += 2;
        curEntry->y = *(uint16_t *)a0 + 36 + _menuY; a0 += 2;
        curEntry->dwWidth = *(uint16_t *)a0; a0 += 2;
        curEntry->dwHeight = *(uint16_t *)a0; a0 += 2;
    }

    /* Parse type opcodes in a loop */
convert_menu_switch:
    opcode = *(uint16_t *)a0; a0 += 2;

    switch (opcode) {
    case 0: /* MENU_CMD_END — next entry */
        if (a1 == (uint8_t *)tmpl) {
            /* Was writing to template — restore */
            a1 = (uint8_t *)savedA1;
            goto parse_loop;
        }
        curEntry->ordinal = entryCount;
        a1 += MENUENTRY_STRIDE;
        entryCount++;
        goto parse_loop;

    case 1: /* invisible */
        curEntry->isInvisible = 1;
        goto convert_menu_switch;

    case 2: /* set_positions (nav links) */
        curEntry->leftEntry = (int8_t)*a0++;
        curEntry->rightEntry = (int8_t)*a0++;
        curEntry->upEntry = (int8_t)*a0++;
        curEntry->downEntry = (int8_t)*a0++;
        goto convert_menu_switch;

    case 3: /* func1 (background function) */
        curEntry->background = ENTRY_FUNC1;
        curEntry->bg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 4: /* entry_frame (background color + frame) */
        curEntry->background = ENTRY_FRAME_AND_BACK_COLOR;
        /* BE-correctness: bg is a uintptr_t union'd with bgColor (uint16
         * alias of the FIRST 2 BYTES in memory order). Writing the full
         * `bg = (uintptr_t)16bit_value` zero-extends to 32 bits, which
         * on BE puts the meaningful 16 bits in the LAST 2 bytes — and
         * bgColor (first 2 bytes) then reads 0. Write to bgColor
         * directly so only the high-byte slot in memory gets the value.
         * Reader (menu_system.c:608) uses `entry->bgColor`. */
        curEntry->bgColor = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 5: /* sprite1 (background sprite) — reader uses entry->bgColor */
        curEntry->background = ENTRY_SPRITE1;
        curEntry->bgColor = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 6: /* invalid_type */
        curEntry->background = 4;
        curEntry->bgColor = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 7: /* func2 (foreground function) */
        curEntry->content = ENTRY_FUNC2;
        curEntry->stringFlags = 0;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 8: /* string_entry */
        curEntry->content = ENTRY_STRING;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = unpackReadPtr(&a0);
        /* Check if fg is a valid pointer (>= 256) or NULL */
        if (curEntry->fg != 0 && curEntry->fg < 256) {
            curEntry->fg = 0xFFFFFFFF;
        }
        goto convert_menu_switch;

    case 9: /* sprite2 (foreground sprite) — reader uses entry->fgWord */
        curEntry->content = ENTRY_SPRITE2;
        curEntry->stringFlags = 0;
        /* Same union/BE issue as case 4-6 — write to the uint16 alias. */
        curEntry->fgSpriteIdx = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 10: /* string_table */
        curEntry->content = ENTRY_STRING_TABLE;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 11: /* multiLine_text */
        curEntry->content = ENTRY_MULTI_LINE_TEXT;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 12: /* number — reader uses entry->fgNumber */
        curEntry->content = ENTRY_NUMBER;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fgNumber = *(uint16_t *)a0; a0 += 2;
        goto convert_menu_switch;

    case 13: /* on_select_fire_only */
        curEntry->controlMask = 0x20;
        curEntry->onSelect = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 14: /* on_select */
        curEntry->controlMask = *(uint16_t *)a0; a0 += 2;
        curEntry->onSelect = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 15: /* before_draw_func */
        curEntry->beforeDraw = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 16: /* after_draw_func */
        curEntry->afterDrawCb = (MenuEntryFn)unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 17: /* left_skip */
        *((uint8_t *)curEntry + 16 + 0) = *a0++;
        *((uint8_t *)curEntry + 12 + 0) = *a0++;
        goto convert_menu_switch;

    case 18: /* right_skip */
        *((uint8_t *)curEntry + 16 + 1) = *a0++;
        *((uint8_t *)curEntry + 12 + 1) = *a0++;
        goto convert_menu_switch;

    case 19: /* up_skip */
        *((uint8_t *)curEntry + 16 + 2) = *a0++;
        *((uint8_t *)curEntry + 12 + 2) = *a0++;
        goto convert_menu_switch;

    case 20: /* down_skip */
        *((uint8_t *)curEntry + 16 + 3) = *a0++;
        *((uint8_t *)curEntry + 12 + 3) = *a0++;
        goto convert_menu_switch;

    case 21: /* sprite_copy */
        curEntry->content = ENTRY_SPRITE_COPY;
        curEntry->stringFlags = 0;
        curEntry->fg = unpackReadPtr(&a0);
        goto convert_menu_switch;

    case 22: /* string_entry2 (deferred text — marker for dynamic string) */
        curEntry->content = ENTRY_STRING;
        curEntry->stringFlags = *(uint16_t *)a0; a0 += 2;
        curEntry->fg = 0xFFFFFFFF;
        /* Same validation as case 8 */
        if (curEntry->fg != 0 && curEntry->fg < 256) {
            curEntry->fg = 0xFFFFFFFF;
        }
        goto convert_menu_switch;

    default:
        /* Should not happen — fall through */
        goto convert_menu_switch;
    }

finish_menu:
    /* Store numEntries */
    {
        Menu *menu = (Menu *)menuBase;
        MenuEntry *entryIter;
        int16_t i;

#ifdef SWOS_NATIVE_PORTRAIT
        /* Both packed and JSON menus use this callback. Add buttons before the
         * unpacker allocates the dynamic strings following the entries. */
        extern void PlayerOffersInit(void);
        extern void PlayerOffersAddTouchButtons(MenuEntry *entries, uint16_t count);
        if (menu->onInit == PlayerOffersInit && entryCount >= 30 &&
            Platform_PortraitMenuPreferred()) {
            PlayerOffersAddTouchButtons((MenuEntry *)(menuBase + MENU_HEADER_SIZE), entryCount);
            entryCount += 2;
            a1 += 2 * MENUENTRY_STRIDE;
        }
#endif
#ifdef SWOS_SDL_BUILD
        extern void CareerMenuInit(void), ManagementRecordInit(void);
        extern void CareerNationalityPrevious(void), CareerNationalityNext(void);
        extern void CareerManagerAgePrevious(void), CareerManagerAgeNext(void);
        extern void CareerManagerAgeInput(MenuEntry *entry), DrawManagementIdentity(MenuEntry *entry);
        MenuEntry *entries = (MenuEntry *)(menuBase + MENU_HEADER_SIZE);
        if (menu->onInit == CareerMenuInit && entryCount == 12) {
            int portrait = 0;
#ifdef SWOS_NATIVE_PORTRAIT
            portrait = Platform_PortraitMenuPreferred();
#endif
            const char *labels[] = {"-", "+", "AGE", "35", "-", "+"};
            MenuEntryFn handlers[] = {(MenuEntryFn)CareerNationalityPrevious,
                                      (MenuEntryFn)CareerNationalityNext, NULL, CareerManagerAgeInput,
                                      (MenuEntryFn)CareerManagerAgePrevious, (MenuEntryFn)CareerManagerAgeNext};
            for (int i = 0; i < 6; ++i) {
                MenuEntry *entry = (MenuEntry *)a1;
                memset(entry, 0, MENUENTRY_STRIDE);
                initMenuEntry(entry);
                entry->ordinal = entryCount++;
                entry->background = ENTRY_FRAME_AND_BACK_COLOR;
                entry->bgColor = i == 2 ? 9 : i == 3 ? 11 : 13;
                entry->content = ENTRY_STRING;
                entry->fg = (uintptr_t)labels[i];
                entry->onSelect = handlers[i];
                entry->controlMask = i == 3 ? 0x3C1 : 0x20;
                entry->isInvisible = i < 2 && !portrait;
                entry->upEntry = i < 2 ? 5 : 7;
                entry->downEntry = i < 2 ? 15 : 9;
                a1 += MENUENTRY_STRIDE;
            }
            entries[7].downEntry = 15;
            entries[9].upEntry = 15;
            entries[12].rightEntry = 13;
            entries[13].leftEntry = 12;
            entries[14].x = entries[6].x;
            entries[14].dwWidth = 80;
            entries[15].x = entries[7].x + 24;
            entries[15].dwWidth = 48;
            entries[16].x = entries[7].x;
            entries[17].x = entries[15].x + 52;
            entries[16].dwWidth = entries[17].dwWidth = 20;
            entries[16].rightEntry = 15;
            entries[17].leftEntry = 15;
            for (int i = 14; i < 18; ++i) {
                entries[i].y = entries[7].y + 20;
                entries[i].dwHeight = entries[7].dwHeight;
            }
            entries[8].y += 20;
            entries[9].y += 20;
        } else if (menu->onInit == ManagementRecordInit) {
            MenuEntry *entry = (MenuEntry *)a1;
            memset(entry, 0, MENUENTRY_STRIDE);
            initMenuEntry(entry);
            entry->ordinal = entryCount++;
            entry->x = 34;
            entry->y = 43;
            entry->dwWidth = 240;
            entry->dwHeight = 9;
            entry->content = ENTRY_STRING;
            entry->fg = (uintptr_t)"";
            entry->afterDrawCb = DrawManagementIdentity;
            a1 += MENUENTRY_STRIDE;
        }
#endif
#ifdef SWOS_NATIVE_PORTRAIT
        extern void SquadInit(void), ShowPlayerMarketInit(void);
#ifdef SWOS_ANDROID_BUILD
        extern void BuyOtherPlayersInit(void), ViewSquadInit(void);
        extern void WorldSearchPortraitInit(void), NationalSearchPortraitInit(void), ModernSearchPortraitInit(void);
#endif
        if (Platform_PortraitMenuPreferred()) {
            int reserve = 0;
            if (menu->onInit == SquadInit && entryCount == 64)
                reserve = 15;
            else if (PortraitPreview_IsFixture() && PortraitPreview_IsSearch(packed))
                reserve = PORTRAIT_SEARCH_ROWS - CLASSIC_SEARCH_ROWS;
            else if (menu->onInit == ShowPlayerMarketInit && entryCount == PORTRAIT_MARKET_EXTRA_FIRST)
                reserve = PORTRAIT_MARKET_ROWS - CLASSIC_SEARCH_ROWS;
#ifdef SWOS_ANDROID_BUILD
            else if (menu->onInit == ViewSquadInit && entryCount == PORTRAIT_VIEW_EXTRA_FIRST)
                reserve = PORTRAIT_VIEW_EXTRA_ROWS;
            else if (menu->onInit == BuyOtherPlayersInit && entryCount == PORTRAIT_BUY_EXTRA_FIRST)
                reserve = PORTRAIT_BUY_ROWS - 16;
            else if (menu->onInit == WorldSearchPortraitInit ||
                     menu->onInit == NationalSearchPortraitInit || menu->onInit == ModernSearchPortraitInit)
                reserve = PORTRAIT_SEARCH_ROWS - CLASSIC_SEARCH_ROWS;
#endif
            if (reserve) {
                memset(a1, 0, reserve * MENUENTRY_STRIDE);
                MenuEntry *extra = (MenuEntry *)a1;
                for (int row = 0; row < reserve; row++) {
                    extra[row].ordinal = entryCount + row;
                    extra[row].isInvisible = 1;
                }
                entryCount += reserve;
                a1 += reserve * MENUENTRY_STRIDE;
            }
        }
#endif
#ifdef SWOS_SDL_BUILD
        extern void SquadInit(void), ViewSquadInit(void), PlayMatchMenuInit(void), SelectNationalTeamInit(void);
        if (menu->onInit == SquadInit || menu->onInit == PlayMatchMenuInit ||
            ((menu->onInit == ViewSquadInit || menu->onInit == SelectNationalTeamInit) && PlayerProfile_Menu(menu))) {
            MenuEntry *button = (MenuEntry *)a1;
            memset(button, 0, MENUENTRY_STRIDE);
            button->ordinal = entryCount++;
            button->isInvisible = 1;
            a1 += MENUENTRY_STRIDE;
        }
        if (PlayerProfile_Menu(menu)) {
            for (unsigned i = 0; i < PLAYER_PROFILE_HEADS; ++i) {
                MenuEntry *head = (MenuEntry *)a1;
                memset(head, 0, MENUENTRY_STRIDE);
                head->ordinal = entryCount++;
                head->isInvisible = 1;
                a1 += MENUENTRY_STRIDE;
            }
        }
#endif
        menu->numEntries = entryCount;

        /* Post-process: resolve deferred string entries (fg == 0xFFFFFFFF) */
        entryIter = (MenuEntry *)(menuBase + MENU_HEADER_SIZE);
        for (i = (int16_t)entryCount - 1; i >= 0; i--) {
            if (entryIter->content == ENTRY_STRING && entryIter->fg == 0xFFFFFFFF) {
                /* Allocate buffer space for dynamic menu text */
                entryIter->fg = (uintptr_t)a1;
                /* Initialize buffer head to 0 (empty string). The original
                 * Amiga asm wrote a literal "STDMENUTEXT\0" debug marker
                 * here (four `move.l #'STDM',(a0)+` instructions). Faithful
                 * port reproduced that, but in scenarios where downstream
                 * init code doesn't populate the buffer (e.g. fresh career
                 * with no completed-season data in the management record
                 * menu), the placeholder text shows through to the user as
                 * "STDMENUTEXT" — not a bug-class we want surfaced as UI.
                 * Empty-init removes the placeholder while keeping the
                 * buffer reserved for downstream writers. */
                a1[0] = 0;
                a1 += 0x46;
            }
            entryIter = (MenuEntry *)((uint8_t *)entryIter + MENUENTRY_STRIDE);
        }

        menu->endOfMenuPtr = (uintptr_t)a1;
        _menuFreeSpace = (uintptr_t)_diyLeagueScratchBuffer - (uintptr_t)a1;
        _menuDataOffset = (uintptr_t)a1 - (uintptr_t)_currentMenu;

        /* Anti-tamper check */
        {
            uint32_t cookie = _irqCookieObfuscated ^ 0xCFD1F8C5;
            if (cookie != 0x1722) {
                //loc_1215BC();
                return;
            }
        }
    }
}

/* ================================================================
 * DrawMenuPanelBackground
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuPanelBackground(void)
{
    if (_forceDrawTransparentMenuItems != 0)
        DrawMenuItemBackground(7, 24, 36, 304, 200);
}

/* ================================================================
 * DrawSelectedMenuItemFrame
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
void DrawSelectedMenuItemFrame(void)
{
    Menu *menu = (Menu *)_currentMenu;
    MenuEntry *sel = menu->selectedEntry;
    uint16_t w, h, color;

    if (sel == (MenuEntry *)0)
        return;

#ifdef SWOS_NATIVE_PORTRAIT
    MenuEntry effective;
    if (g_portraitMenuTarget) {
        effective = *sel;
        if (PortraitOverrides_Apply(&effective) &&
            (effective.isInvisible || !effective.dwWidth || !effective.dwHeight))
            return;
        sel = &effective;
    }
#endif
    w = sel->dwWidth;
    h = sel->dwHeight;
    if (h == 0 && w == 0)
        return;

    color = _kColorTableShine[(_menuCursorFrame & 14) >> 1];
    DrawMenuItemInnerFrame(color, sel->x, sel->y, w, h);
}

/* ================================================================
 * DrawMenu
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
/* The main menu is up: the one in _swosMainMenu's buffer -- what a mod's replacement of it is
 * shown from too -- whatever its onInit (a mod's replacement names its own). */
int32_t Menu_IsMainMenu(void)
{
    extern const void *MenuData_MainMenu(void);
    const Menu *menu = (const Menu *)_currentMenu;
    return _currentMenuPtr == (uintptr_t)MenuData_MainMenu() || menu->onInit == (MenuVoidFn)SWOSMainMenuInit;
}

#ifdef SWOS_SDL_BUILD
static void layout_reserve_buttons(Menu *menu, int portraitHeight)
{
    extern void SquadInit(void), ViewSquadInit(void), PlayMatchMenuInit(void), SelectNationalTeamInit(void);
    extern int SquadCanBrowseReserves(void), ViewSquadCanBrowseReserves(void), PlayMatchCanBrowseReserves(void);
    extern void SquadPreviousReserve(void), ViewSquadPreviousReserve(void), PlayMatchPreviousReserve(void);
    extern int NationalSquadCanBrowseReserves(void);
    extern void NationalSquadPreviousReserve(void);
    const int squad = menu->onInit == SquadInit;
    const int view = menu->onInit == ViewSquadInit;
    const int national = menu->onInit == SelectNationalTeamInit;
    if (!squad && !view && !national && menu->onInit != PlayMatchMenuInit)
        return;
    const int profile = PlayerProfile_Menu(menu);
    int fixture = 0;
#ifdef SWOS_NATIVE_PORTRAIT
    fixture = PortraitPreview_IsFixture();
#endif
    if (!profile && (!fixture || view || national) && (!portraitHeight || squad || view || national))
        return;
    const unsigned nextIndex = squad ? 45 : view ? 21 : national ? 25 : 30;
    const unsigned rowIndex = nextIndex - 1;
    const unsigned prevIndex = menu->numEntries - 1 - (profile ? PLAYER_PROFILE_HEADS : 0);
    MenuEntry *previous = CalcMenuEntryAddress(prevIndex);
    MenuEntry *next = CalcMenuEntryAddress(nextIndex);
    MenuEntry *row = CalcMenuEntryAddress(rowIndex);
    const int show = fixture || (squad ? SquadCanBrowseReserves() :
                                  view ? ViewSquadCanBrowseReserves() : national ? NationalSquadCanBrowseReserves() : PlayMatchCanBrowseReserves());
    previous->isInvisible = next->isInvisible = !show;
    if (!show)
        return;
    const int wide = portraitHeight != 0;
    const int width = wide ? 76 : 36;
    const int y = wide ? (squad ? portraitHeight - 109 : view || national ? portraitHeight - 82 :
                          CalcMenuEntryAddress(12)->y - 45) :
                         row->y + row->dwHeight + 2;
    const int firstLink = squad ? 8 : view ? (CalcMenuEntryAddress(2)->isInvisible ? 3 : 2) :
                          national ? 4 : 9;
    MenuEntryFn nextAction = next->onSelect;
    *previous = (MenuEntry){
        .ordinal = prevIndex, .x = 24, .y = y, .dwWidth = width, .dwHeight = wide ? 25 : 10,
        .background = ENTRY_FRAME_AND_BACK_COLOR, .bgColor = 0xD,
        .content = ENTRY_STRING, .fg = (uintptr_t)"PREV",
        .onSelect = (MenuEntryFn)(squad ? SquadPreviousReserve :
                                  view ? ViewSquadPreviousReserve : national ? NationalSquadPreviousReserve : PlayMatchPreviousReserve),
        .controlMask = 0x20, .leftEntry = -1, .rightEntry = nextIndex,
        .upEntry = rowIndex, .downEntry = firstLink
    };
    *next = *previous;
    next->ordinal = nextIndex;
    next->x += width + 4;
    next->fg = (uintptr_t)"NEXT";
    next->onSelect = nextAction;
    next->leftEntry = prevIndex;
    next->rightEntry = -1;
    if (wide && view) {
        MenuEntry *close = CalcMenuEntryAddress(firstLink);
        close->x = 188;
        close->y = y;
        close->dwWidth = 124;
        close->dwHeight = next->dwHeight;
        close->leftEntry = nextIndex;
        close->upEntry = rowIndex;
        next->rightEntry = firstLink;
    }
    row->leftEntry = prevIndex;
    if (!wide || (!squad && !view))
        row->downEntry = prevIndex;
}
#endif

#ifdef SWOS_NATIVE_PORTRAIT
static uint8_t s_portraitPixels[PORTRAIT_MENU_WIDTH * PORTRAIT_MENU_MAX_HEIGHT];
uint8_t *g_portraitMenuTarget;
int g_portraitMenuHeight;

/* Reflow native entries and link their vertical focus order together. */
static void portrait_layout_column(const uint8_t *visible, int count,
                                   int top, int bottom, int margin, int gap)
{
    for (int i = 0; i < count; i++) {
        MenuEntry *entry = CalcMenuEntryAddress(visible[i]);
        const int start = top + (bottom - top) * i / count;
        const int end = top + (bottom - top) * (i + 1) / count;
        entry->x = margin;
        entry->y = start;
        entry->dwWidth = PORTRAIT_MENU_WIDTH - 2 * margin;
        entry->dwHeight = end - start - gap;
        entry->leftEntry = entry->rightEntry = -1;
        entry->upEntry = i ? visible[i - 1] : -1;
        entry->downEntry = i + 1 < count ? visible[i + 1] : -1;
    }
}

static void portrait_main_layout(Menu *menu, int height)
{
    /* Native ordinals shared by the packed and shipped JSON main menus.
     * Continue, Save and Multiplayer keep their original visibility rules. */
    enum {
        LOGO, EDIT_TACTICS, EDIT_TEAMS, HIGHLIGHTS, OPTIONS, DISK_FILING,
        FRIENDLY, DIY, PRESET, SEASON, CAREER, CONTINUE, SAVE, LOAD_OLD,
        MULTIPLAYER, CREDITS
    };
    static const uint8_t order[] = {
        CAREER, SEASON, FRIENDLY, PRESET, DIY, EDIT_TACTICS, EDIT_TEAMS,
        HIGHLIGHTS, OPTIONS, DISK_FILING, LOAD_OLD, CONTINUE, SAVE, MULTIPLAYER, CREDITS
    };
    uint8_t visible[sizeof order];
    int count = 0;
    for (unsigned i = 0; i < sizeof order; i++) {
        if (order[i] < menu->numEntries) {
            MenuEntry *entry = CalcMenuEntryAddress(order[i]);
            if (!entry->isInvisible && entry->onSelect)
                visible[count++] = order[i];
        }
    }

    MenuEntry *logo = CalcMenuEntryAddress(LOGO);
    logo->x = 0;
    logo->y = 8;
    logo->dwWidth = PORTRAIT_MENU_WIDTH;
    logo->dwHeight = 76;
    portrait_layout_column(visible, count, 90, height - 25, 14, 4);
}

/* Cover the canvas with a centred crop of the indexed SWOS menu backdrop.
 * The same source-space step is used on both axes. */
static void portrait_menu_background(int height)
{
    const int sourceWidth = _screen_width;
    const int width = PORTRAIT_MENU_WIDTH;
    const int sourceHeight = _screen_height > 0 && _screen_height < SCREEN_HEIGHT
        ? _screen_height : SCREEN_HEIGHT;
    const int fitHeight = height * sourceWidth > width * sourceHeight;
    const int scale = fitHeight ? height : width;
    const int span = fitHeight ? sourceHeight : sourceWidth;
    const int left = (sourceWidth * scale - width * span) / 2;
    const int top = (sourceHeight * scale - height * span) / 2;
    uint16_t cols[PORTRAIT_MENU_WIDTH];
    for (int x = 0; x < width; x++)
        cols[x] = (left + x * span) / scale;
    for (int y = 0; y < height; y++) {
        const uint8_t *src = _frontbufferMaskBuffer + ((top + y * span) / scale) * sourceWidth;
        uint8_t *dst = s_portraitPixels + y * width;
        for (int x = 0; x < width; x++)
            dst[x] = src[cols[x]];
    }
}

static void portrait_rect(MenuEntry *e, int x, int y, int w, int h)
{
    e->x = x;
    e->y = y;
    e->dwWidth = w;
    e->dwHeight = h;
}

static int portrait_footer(const uint8_t *buttons, int count, int bottom, int buttonHeight)
{
    const int gap = 5, margin = 14;
    const int rows = (count + 1) / 2;
    const int top = bottom - rows * (buttonHeight + gap) + gap;
    const int width = (PORTRAIT_MENU_WIDTH - margin * 2 - gap) / 2;
    for (int i = 0; i < count; i++) {
        MenuEntry *e = CalcMenuEntryAddress(buttons[i]);
        const int col = i % 2;
        const int single = !col && i + 1 == count;
        portrait_rect(e, margin + col * (width + gap), top + (i / 2) * (buttonHeight + gap),
                      single ? PORTRAIT_MENU_WIDTH - 2 * margin : width, buttonHeight);
        e->leftEntry = col ? buttons[i - 1] : -1;
        e->rightEntry = !col && !single ? buttons[i + 1] : -1;
        e->upEntry = i >= 2 ? buttons[i - 2] : -1;
        e->downEntry = i + 2 < count ? buttons[i + 2] : i + 1 < count && col ? buttons[i + 1] : -1;
        e->directionUp = e->directionDown = e->directionLeft = e->directionRight = -1;
        e->skipUpEntry = e->skipDownEntry = e->skipLeftEntry = e->skipRightEntry = -1;
    }
    return top;
}

int MenuPortrait_PlayerVisible(int ordinal)
{
    return s_playerList.menu != _currentMenuPtr || ordinal < 0 ||
        ordinal >= (int)sizeof s_playerList.visible || s_playerList.visible[ordinal] != 2;
}

int MenuPortrait_PlayerGrab(int ordinal, int x)
{
    return s_playerList.menu != _currentMenuPtr || ordinal < 0 ||
        ordinal >= (int)sizeof s_playerList.visible || s_playerList.visible[ordinal] != 1 ||
        s_playerList.count <= s_playerList.capacity || x < s_playerList.left + 35;
}

int MenuPortrait_IsLastPageRow(int ordinal, int x)
{
    const int end = s_playerList.first + s_playerList.capacity;
    return s_playerList.menu == _currentMenuPtr && s_playerList.capacity > 0 &&
        end < s_playerList.count && s_playerList.slot[end - 1] == ordinal &&
        x >= s_playerList.left && x < s_playerList.left + 26;
}

int MenuPortrait_ScrollPlayers(int direction)
{
    if (s_playerList.menu != _currentMenuPtr || s_playerList.capacity <= 0 ||
        s_playerList.count <= s_playerList.capacity)
        return 0;
    int target = s_playerList.first + direction * s_playerList.capacity;
    if (target < 0)
        target = 0;
    if (target >= s_playerList.count)
        target = (s_playerList.count - 1) / s_playerList.capacity * s_playerList.capacity;
    if (target == s_playerList.first)
        return 1;
    s_playerList.first = target;
    /* Select a usable row when possible. If an entire page is read-only,
     * keep focus on a control and let the viewport move independently. */
    int end = target + s_playerList.capacity;
    if (end > s_playerList.count)
        end = s_playerList.count;
    Menu *menu = (Menu *)_currentMenu;
    if (menu->selectedEntry && menu->selectedEntry->ordinal < sizeof s_playerList.visible &&
        s_playerList.visible[menu->selectedEntry->ordinal])
        menu->selectedEntry = NULL;
    for (int i = target; i < end; i++) {
        MenuEntry *e = CalcMenuEntryAddress(s_playerList.slot[i]);
        if (e->onSelect && !e->isDisabled && !e->isInvisible) {
            SetCurrentEntry(e->ordinal);
            return 1;
        }
    }
    for (uint16_t i = 0; !menu->selectedEntry && i < menu->numEntries; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        if (i < sizeof s_playerList.visible && !s_playerList.visible[i] &&
            e->onSelect && !e->isDisabled && !e->isInvisible && e->dwWidth && e->dwHeight)
            SetCurrentEntry(i);
    }
    if (!menu->selectedEntry)
        SetCurrentEntry(s_playerList.slot[target]);
    return 1;
}

static int portrait_is_player_comparison(const MenuEntry *e)
{
    extern void TransferPlayerAfterDrawCommon(void *), ThirdPartyOfferMenuAfterDrawCommon(void *);
    extern void PlayerOffersAfterDrawCommon(void *);
    return e->afterDrawCb == (MenuEntryFn)TransferPlayerAfterDrawCommon ||
        e->afterDrawCb == (MenuEntryFn)ThirdPartyOfferMenuAfterDrawCommon ||
        e->afterDrawCb == (MenuEntryFn)PlayerOffersAfterDrawCommon;
}

static int portrait_is_player_row(const MenuEntry *e)
{
    extern void SquadAfterDrawCommon(void *), DrawPlayerEntries(MenuEntry *);
    extern void ViewSquadAfterDrawCommon(void *), TransferMarketAfterDrawCommon(void *);
    extern void PlayerMarketItemBeforeDraw(MenuEntry *), BuyOtherPlayersAfterDrawCommon(void *);
    extern void OffersAfterDrawCommon(void *);
    extern void EditTeamsPlayersBeforeDraw(MenuEntry *), EditTacticsAfterDrawPlayerNames(MenuEntry *);
    return e->afterDrawCb == (MenuEntryFn)SquadAfterDrawCommon || e->afterDrawCb == DrawPlayerEntries ||
        e->afterDrawCb == (MenuEntryFn)ViewSquadAfterDrawCommon ||
        e->afterDrawCb == (MenuEntryFn)TransferMarketAfterDrawCommon ||
        e->afterDrawCb == PlayerMarketItemBeforeDraw ||
        e->afterDrawCb == (MenuEntryFn)BuyOtherPlayersAfterDrawCommon ||
        portrait_is_player_comparison(e) || e->afterDrawCb == (MenuEntryFn)OffersAfterDrawCommon ||
        e->beforeDraw == EditTeamsPlayersBeforeDraw || e->afterDrawCb == EditTacticsAfterDrawPlayerNames;
}

static void portrait_player_rows(Menu *menu, int top, int bottom, int left, int width)
{
    const int count = s_playerList.count;
    int gap = 2, rowHeight = 22;
    int rect[] = {left, top, width, bottom - top};
    if (count)
        PortraitOverrides_PlayerList(rect, &rowHeight, &gap);
    left = rect[0]; top = rect[1]; width = rect[2]; bottom = top + rect[3];
    const int room = bottom - top;
    if (!count || width <= 0 || room < rowHeight) {
        s_playerList.count = 0;
        return;
    }
    const int capacity = PORTRAIT_LIST_CAPACITY(room, rowHeight, gap);
    s_playerList.capacity = capacity;
    s_playerList.left = left;
    s_playerList.width = width;
    s_playerList.contentTop = top;
    s_playerList.contentBottom = bottom;
    if (s_playerList.first >= count)
        s_playerList.first = 0;
    s_playerList.first = s_playerList.first / capacity * capacity;
    for (int i = 0; i < count; ++i) {
        if (menu->selectedEntry == CalcMenuEntryAddress(s_playerList.slot[i])) {
            s_playerList.first = i / capacity * capacity;
            break;
        }
    }
    for (int i = 0; i < count; ++i) {
        const int ordinal = s_playerList.slot[i];
        const int row = i - s_playerList.first;
        s_playerList.visible[ordinal] = row >= 0 && row < capacity ? 1 : 2;
        if (s_playerList.visible[ordinal] == 1)
            portrait_rect(CalcMenuEntryAddress(ordinal), left,
                          PortraitList_RowY(top, row, rowHeight, gap), width, rowHeight);
    }
}

static void portrait_contest_layout(Menu *menu, int height)
{
    /* Keep the classic action ordinals and their disabled/hidden states. */
    static const uint8_t order[] = {7, 8, 4, 5, 6, 11, 12, 13, 14, 15, 9};
    uint8_t buttons[sizeof order];
    int count = 0;
    for (unsigned i = 0; i < sizeof order; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(order[i]);
        if (!e->isInvisible && e->onSelect)
            buttons[count++] = order[i];
    }

    const int bottom = height - 14;
    int navHeight = 34 + (height - PORTRAIT_MENU_MIN_HEIGHT) / 12;
    if (navHeight > 44)
        navHeight = 44;
    const int navTop = portrait_footer(buttons, count, bottom, navHeight);
    int contentBottom = navTop - 8;
    /* The career NEXT MATCH action has a full-width target above the grid. */
    MenuEntry *next = CalcMenuEntryAddress(10);
    int primary = count ? buttons[0] : 17;
    if (!next->isInvisible) {
        contentBottom -= navHeight + 8;
        portrait_rect(next, 14, contentBottom + 4, PORTRAIT_MENU_WIDTH - 28, navHeight + 2);
        next->leftEntry = next->rightEntry = -1;
        next->upEntry = 17;
        next->downEntry = primary;
        next->directionUp = next->directionDown = -1;
        next->skipUpEntry = next->skipDownEntry = -1;
        if (!next->isDisabled)
            primary = 10;
    }
    for (int i = 0; i < count && i < 2; i++)
        CalcMenuEntryAddress(buttons[i])->upEntry = primary == 10 ? 10 : 17;

    portrait_rect(CalcMenuEntryAddress(0), 14, 10, 308, 14);
    portrait_rect(CalcMenuEntryAddress(1), 14, 26, 308, 23);
    portrait_rect(CalcMenuEntryAddress(2), 14, 51, 308, 13);
    portrait_rect(CalcMenuEntryAddress(3), 14, 16, 308, 28);
    const int top = 71;
    portrait_rect(CalcMenuEntryAddress(18), 24, top, 304, contentBottom - top - 33);
    MenuEntry *up = CalcMenuEntryAddress(16);
    MenuEntry *down = CalcMenuEntryAddress(17);
    portrait_rect(up, 14, contentBottom - 29, 151, 28);
    portrait_rect(down, 171, contentBottom - 29, 151, 28);
    up->background = down->background = ENTRY_FRAME_AND_BACK_COLOR;
    up->bgColor = down->bgColor = 5;
    up->rightEntry = 17;
    down->leftEntry = 16;
    up->downEntry = down->downEntry = primary;
    if (menu->selectedEntry && menu->selectedEntry->isInvisible)
        menu->selectedEntry = CalcMenuEntryAddress(primary);
}

static void portrait_options_layout(Menu *menu, int height)
{
    (void)menu;
    static const uint8_t captions[] = {25, 1, 3, 5, 7, 9, 11, 13, 15, 21, 27};
    portrait_rect(CalcMenuEntryAddress(0), 14, 12, 308, 26);
    const int footer = height - 57;
    int y = 48, count = 0;
    for (unsigned i = 0; i < sizeof captions; i++)
        if (!CalcMenuEntryAddress(captions[i] + 1)->isInvisible)
            count++;
    const int fit = count ? (footer - y - 6) / count - 4 : 37;
    const int rowHeight = fit < 37 ? fit : 37;
    for (unsigned i = 0; i < sizeof captions; i++) {
        MenuEntry *label = CalcMenuEntryAddress(captions[i]);
        MenuEntry *value = CalcMenuEntryAddress(captions[i]+1);
        if (!value->isInvisible) {
            portrait_rect(label, 14, y, 132, rowHeight);
            portrait_rect(value, 151, y, 171, rowHeight);
            y += rowHeight + 4;
        }
    }
    portrait_rect(CalcMenuEntryAddress(19), 14, footer, 308, 42);
}

static void portrait_transfer_layout(Menu *menu, int height)
{
    (void)menu;
    portrait_rect(CalcMenuEntryAddress(0), 14, 12, 308, 27);
    portrait_rect(CalcMenuEntryAddress(1), 14, 43, 308, 16);
    MenuEntry *manualMarket = CalcMenuEntryAddress(31);
    if (!manualMarket->isInvisible && manualMarket->fg &&
        manualMarket->fg > 0xFFFF && manualMarket->fg != 0xFFFFFFFF &&
        !strcmp((const char *)manualMarket->fg, "AI TRANSFER MARKET")) {
        manualMarket->isInvisible = 1;
        portrait_rect(manualMarket, 0, 0, 0, 0);
        CalcMenuEntryAddress(2)->rightEntry = -1;
    }
    const int hasModAction = !manualMarket->isInvisible;
    portrait_rect(CalcMenuEntryAddress(2), 14, 66, hasModAction ? 151 : 308, 40);
    if (hasModAction)
        portrait_rect(manualMarket, 171, 66, 151, 40);
    portrait_rect(CalcMenuEntryAddress(3), 14, 112, 151, 40);
    portrait_rect(CalcMenuEntryAddress(4), 171, 112, 151, 40);
    portrait_rect(CalcMenuEntryAddress(8), 14, 157, 308, 13);
    const uint8_t order[] = {5, 7, 6};
    uint8_t buttons[sizeof order];
    int count = 0;
    for (unsigned i = 0; i < sizeof order; i++)
        if (!CalcMenuEntryAddress(order[i])->isInvisible)
            buttons[count++] = order[i];
    portrait_footer(buttons, count, height - 14, 38);
    const int lastRow = !CalcMenuEntryAddress(30)->isInvisible ? 30 : 13;
    for (int i = 0; i < count; i++) {
        MenuEntry *e = CalcMenuEntryAddress(buttons[i]);
        if (e->upEntry == -1)
            e->upEntry = lastRow;
    }
}

static void portrait_finances_layout(Menu *menu, int height)
{
    (void)menu;
    portrait_rect(CalcMenuEntryAddress(0), 14, 12, 308, 27);
    portrait_rect(CalcMenuEntryAddress(1), 14, height - 57, 308, 43);
    int row = 0;
    for (int n = 0; n < 10; n++) {
        MenuEntry *label = CalcMenuEntryAddress(2 + n);
        MenuEntry *value = CalcMenuEntryAddress(12 + n);
        if (label->isInvisible && value->isInvisible)
            continue;
        const int y = PortraitList_RowY(60, row++, 13, 5);
        portrait_rect(label, 14, y, 180, 13);
        portrait_rect(value, 201, y, 121, 13);
    }
}

static void portrait_winners_layout(Menu *menu, int height)
{
    portrait_rect(CalcMenuEntryAddress(0), 14, 12, 308, 27);
    const int firstButton = menu->numEntries - 4;
    uint8_t buttons[4];
    int count = 0;
    for (int i = firstButton; i < menu->numEntries; i++)
        if (!CalcMenuEntryAddress(i)->isInvisible)
            buttons[count++] = i;
    portrait_footer(buttons, count, height - 14, 39);
    if (menu->selectedEntry && menu->selectedEntry->isInvisible)
        menu->selectedEntry = CalcMenuEntryAddress(menu->numEntries - 1);
}

/* Keep generated data rows in their native grid. Move an isolated bottom
 * action strip as a unit, with the original labels and navigation links. */
static void portrait_native_layout(Menu *menu, int height)
{
    MenuEntry *exitButton = NULL;
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        if (!e->isInvisible && e->onSelect == (MenuEntryFn)SetExitMenuFlag &&
            e->content == ENTRY_STRING && !e->beforeDraw && !e->afterDrawCb &&
            e->y >= 180 && e->dwWidth >= 30 && (!exitButton || e->y > exitButton->y))
            exitButton = e;
    }
    if (!exitButton)
        return;

    MenuEntry *strip[3] = {exitButton};
    int count = 1;
    for (uint16_t i = 0; i < menu->numEntries && count < 3; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        if (e != exitButton && !e->isInvisible && e->onSelect && e->content == ENTRY_STRING &&
            e->background == ENTRY_FRAME_AND_BACK_COLOR && !e->beforeDraw && !e->afterDrawCb &&
            e->y == exitButton->y && e->dwHeight == exitButton->dwHeight && e->dwWidth >= 30) {
            int pos = count++;
            while (pos > 0 && strip[pos - 1]->x > e->x) {
                strip[pos] = strip[pos - 1];
                pos--;
            }
            strip[pos] = e;
        }
    }
    const int gap = 5;
    const int width = (PORTRAIT_MENU_WIDTH - 28 - gap * (count - 1)) / count;
    for (int i = 0; i < count; i++)
        portrait_rect(strip[i], 14 + i * (width + gap), height - 55, width, 39);
}

static void portrait_original_layout(Menu *menu, int height)
{
    (void)menu;
    (void)height;
}

int MenuPortrait_SearchOrdinal(int first, int row)
{
    /* The original rows are followed by the pager and three controls. */
    return first + row + (row >= CLASSIC_SEARCH_ROWS ? 4 : 0);
}

void MenuPortrait_InitSearch(int first, char (*labels)[75], MenuEntryFn selectExtra)
{
    Menu *menu = (Menu *)_currentMenu;
    if (menu->numEntries != first + PORTRAIT_SEARCH_ROWS + 4)
        return;
    const MenuEntry template = *CalcMenuEntryAddress(first);
    for (int row = CLASSIC_SEARCH_ROWS; row < PORTRAIT_SEARCH_ROWS; row++) {
        const int ordinal = MenuPortrait_SearchOrdinal(first, row);
        MenuEntry *e = CalcMenuEntryAddress(ordinal);
        *e = template;
        e->ordinal = ordinal;
        e->fg = (uintptr_t)labels[row];
        e->onSelect = selectExtra;
    }
}

static void portrait_search_layout(Menu *menu, int height)
{
    const int first = menu->numEntries - PORTRAIT_SEARCH_ROWS - 4;
    const int pager = first + CLASSIC_SEARCH_ROWS;
    const int bottom = height - PORTRAIT_SEARCH_FOOTER;
    int last = first - 1;
    for (int row = 0; row < PORTRAIT_SEARCH_ROWS; row++) {
        const int ordinal = MenuPortrait_SearchOrdinal(first, row);
        MenuEntry *e = CalcMenuEntryAddress(ordinal);
        e->isInvisible = !e->fg || !*(const char *)e->fg;
        if (!e->isInvisible) {
            e->upEntry = last;
            e->downEntry = pager + 1;
            CalcMenuEntryAddress(last)->downEntry = ordinal;
            last = ordinal;
        }
    }
    if (last == first - 1)
        CalcMenuEntryAddress(last)->downEntry = pager + 1;
    CalcMenuEntryAddress(pager)->y = bottom + 5;
    for (int ctl = pager + 1; ctl <= pager + 3; ctl++) {
        MenuEntry *e = CalcMenuEntryAddress(ctl);
        e->y = bottom + 16;
        e->dwHeight = 38;
        e->upEntry = last;
    }
    if (menu->selectedEntry && menu->selectedEntry->isInvisible)
        menu->selectedEntry = CalcMenuEntryAddress(last);
}

/* Plain action menus can use a single column. Other menus have aligned
 * labels, editable widgets, custom drawing, or dependent columns. */
static int portrait_plain_actions(const Menu *menu)
{
    if (menu->onDraw || menu->numEntries > 20)
        return 0;
    int count = 0, firstY = SCREEN_HEIGHT;
    int labelBottom = 0;
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (e->isInvisible)
            continue;
        if (e->beforeDraw || e->afterDrawCb ||
            (e->content != ENTRY_STRING && e->content != NO_FOREGROUND))
            return 0;
        if (e->onSelect) {
            if (e->isDisabled || e->content != ENTRY_STRING || !e->dwWidth || !e->dwHeight ||
                e->background != ENTRY_FRAME_AND_BACK_COLOR)
                return 0;
            if (e->y < firstY)
                firstY = e->y;
            count++;
        } else if (e->content == ENTRY_STRING && e->y + e->dwHeight > labelBottom) {
            labelBottom = e->y + e->dwHeight;
        }
    }
    return count >= 2 && labelBottom <= firstY;
}

static void portrait_action_layout(Menu *menu, int height)
{
    uint8_t order[20];
    int count = 0, headerBottom = 0;
    for (uint16_t i = 0; i < menu->numEntries; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (e->isInvisible)
            continue;
        if (e->onSelect) {
            int row = count++;
            while (row > 0) {
                const MenuEntry *prev = CalcMenuEntryAddress(order[row - 1]);
                if (prev->y < e->y || (prev->y == e->y && prev->x <= e->x))
                    break;
                order[row] = order[row - 1];
                row--;
            }
            order[row] = i;
        } else if (e->content == ENTRY_STRING && e->y + e->dwHeight > headerBottom) {
            headerBottom = e->y + e->dwHeight;
        }
    }
    const int top = headerBottom > 40 ? headerBottom + 8 : 48;
    const int gap = 5;
    const int bottom = height - 16;
    const int fit = (bottom - top) / count - gap;
    if (fit < 28) {
        const int twoColumnFit = (bottom - top) / ((count + 1) / 2) - gap;
        if (twoColumnFit >= 9)
            portrait_footer(order, count, bottom, twoColumnFit < 40 ? twoColumnFit : 40);
        return;
    }
    const int rowHeight = fit < 40 ? fit : 40;
    const int navTop = bottom - count * (rowHeight + gap);
    portrait_layout_column(order, count, navTop, bottom, 16, gap);
}

/* Use the original ordinals when changing the number of visual columns.
 * SelectTeamsCommon still resolves each row through the classic team tables. */
static void portrait_team_grid(const uint8_t *entries, int count, int cols,
                               int top, int rowHeight, int previous, int next)
{
    const int rows = (count + cols - 1) / cols;
    const int width = (PORTRAIT_MENU_WIDTH - 28) / cols;
    for (int i = 0; i < count; i++) {
        const int col = i / rows, row = i % rows;
        MenuEntry *e = CalcMenuEntryAddress(entries[i]);
        e->x = 14 + col * width;
        e->y = PortraitList_RowY(top, row, rowHeight, 1);
        e->dwWidth = width - 2;
        e->dwHeight = rowHeight;
        e->leftEntry = i >= rows ? entries[i - rows] : -1;
        e->rightEntry = i + rows < count ? entries[i + rows] : -1;
        e->upEntry = row ? entries[i - 1] : previous;
        e->downEntry = (row + 1 < rows && i + 1 < count) ? entries[i + 1] : next;
    }
}

static void portrait_team_picker_layout(Menu *menu, int height)
{
    (void)menu;
    uint8_t categories[20], teams[66];
    int categoryCount = 0, count = 0;
    for (int i = 1; i <= 86; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (e->isInvisible || e->isDisabled || !e->onSelect)
            continue;
        if (i <= 20)
            categories[categoryCount++] = i;
        else
            teams[count++] = i;
    }

    MenuEntry *header = CalcMenuEntryAddress(0);
    header->x = 14;
    header->y = 14;
    header->dwWidth = PORTRAIT_MENU_WIDTH - 28;
    header->dwHeight = 23;
    const int bottom = height - 47;
    int teamTop = 45;
    if (categoryCount) {
        const int cols = categoryCount > 7 ? 2 : 1;
        const int rows = (categoryCount + cols - 1) / cols;
        int rowHeight = (bottom - teamTop) / (rows + (count ? (count + 1) / 2 : 0)) - 1;
        if (rowHeight > 44) rowHeight = 44;
        if (rowHeight < 10) rowHeight = 10;
        portrait_team_grid(categories, categoryCount, cols, teamTop, rowHeight, -1, count ? teams[0] : 88);
        teamTop = PortraitList_RowY(teamTop, rows, rowHeight, 1) + 5;
    }
    if (count) {
        const int room = bottom - teamTop;
        const int visibleRows = PORTRAIT_LIST_CAPACITY(room, 29, 1);
        const int cols = count <= visibleRows ? 1 : 2;
        const int rows = (count + cols - 1) / cols;
        int rowHeight = room / rows - 1;
        if (rowHeight > 44) rowHeight = 44;
        if (rowHeight < 9) rowHeight = 9;
        portrait_team_grid(teams, count, cols, teamTop, rowHeight,
                           categoryCount ? categories[categoryCount - 1] : -1, 88);
    }

    const int last = count ? teams[count - 1] : categoryCount ? categories[categoryCount - 1] : -1;
    for (int i = 87; i <= 89; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        e->y = height - 45;
        e->dwHeight = 34;
        e->upEntry = last;
    }
    CalcMenuEntryAddress(90)->y = height - 31;
}

static void portrait_choose_team_layout(Menu *menu, int height)
{
    uint8_t teams[48], actions[8];
    int teamCount = 0, actionCount = 0, top = 45;
    portrait_rect(CalcMenuEntryAddress(0), 14, 14, 308, 23);
    for (int i = 1; i < 7; ++i) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (!e->isInvisible && e->dwHeight && e->y + e->dwHeight + 4 > top)
            top = e->y + e->dwHeight + 4;
    }
    for (int i = 7; i < 55; ++i) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (!e->isInvisible && e->onSelect)
            teams[teamCount++] = i;
    }
    for (int i = 55; i < menu->numEntries && actionCount < (int)sizeof actions; ++i) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (!e->isInvisible && e->onSelect && e->dwWidth && e->dwHeight)
            actions[actionCount++] = i;
    }
    const int foot = portrait_footer(actions, actionCount, height - 14, 40);
    if (!teamCount)
        return;
    const int room = foot - top - 8;
    const int columns = teamCount * 30 <= room ? 1 : 2;
    const int rows = (teamCount + columns - 1) / columns;
    const int rowHeight = room / rows - 1;
    if (rowHeight < 1)
        return;
    portrait_team_grid(teams, teamCount, columns, top, rowHeight > 42 ? 42 : rowHeight,
                       -1, actionCount ? actions[0] : -1);
    for (int i = 0; i < actionCount && i < 2; ++i)
        CalcMenuEntryAddress(actions[i])->upEntry = teams[teamCount - 1];
}

static void portrait_file_layout(Menu *menu, int height)
{
    (void)menu;
    portrait_rect(CalcMenuEntryAddress(0), 14, 14, 308, 30);
    portrait_rect(CalcMenuEntryAddress(47), 96, height - 160, 0, 42);
    portrait_rect(CalcMenuEntryAddress(48), 104, height - 160, 218, 42);
    portrait_rect(CalcMenuEntryAddress(49), 14, height - 108, 308, 42);
    portrait_rect(CalcMenuEntryAddress(50), 14, height - 56, 151, 42);
    portrait_rect(CalcMenuEntryAddress(51), 171, height - 56, 151, 42);
    const int rowHeight = (height - 220) / 15;
    for (int i = 0; i < 45; ++i)
        portrait_rect(CalcMenuEntryAddress(i + 1), 14 + i / 15 * 103,
                      52 + i % 15 * rowHeight, 100, rowHeight - 1);
}

static void portrait_cup_layout(Menu *menu, int height)
{
    (void)menu;
    const int hasMatch = !CalcMenuEntryAddress(3)->isInvisible ||
                         !CalcMenuEntryAddress(5)->isInvisible;
    const int hasView = !CalcMenuEntryAddress(6)->isInvisible ||
                        !CalcMenuEntryAddress(8)->isInvisible;
    const int matchY = height - (hasView ? 160 : 111);
    const int viewY = height - 111;
    portrait_rect(CalcMenuEntryAddress(3), 14, matchY, 151, 44);
    portrait_rect(CalcMenuEntryAddress(5), 171, matchY, 151, 44);
    portrait_rect(CalcMenuEntryAddress(6), 14, viewY, 151, 44);
    portrait_rect(CalcMenuEntryAddress(8), 171, viewY, 151, 44);
    int y = (hasMatch ? matchY : hasView ? viewY : height - 62);
    static const uint8_t extra[] = {1, 4, 7};
    for (unsigned i = 0; i < sizeof extra; ++i) {
        MenuEntry *entry = CalcMenuEntryAddress(extra[i]);
        if (!entry->isInvisible) {
            y -= 49;
            portrait_rect(entry, 14, y, 308, 44);
        }
    }
    portrait_rect(CalcMenuEntryAddress(2), 14, y - 27, 308, 20);
    portrait_rect(CalcMenuEntryAddress(9), 14, height - 62, 151, 44);
    portrait_rect(CalcMenuEntryAddress(10), 171, height - 62, 151, 44);
}

static void portrait_career_over_layout(Menu *menu, int height)
{
    (void)menu;
    static const uint8_t order[] = {4, 5, 6, 7, 8};
    uint8_t buttons[sizeof order];
    int count = 0;
    for (unsigned i = 0; i < sizeof order; ++i)
        if (!CalcMenuEntryAddress(order[i])->isInvisible)
            buttons[count++] = order[i];
    portrait_footer(buttons, count, height - 14, 48);
}

static void portrait_dialog_layout(Menu *menu, int height)
{
    const uint8_t actions[] = {menu->numEntries == 2 ? 1 : 2, 3};
    portrait_footer(actions, menu->numEntries == 2 ? 1 : 2, height - 16, 48);
}

static void portrait_career_setup_layout(int height)
{
    portrait_rect(CalcMenuEntryAddress(0), 14, 14, 308, 38);
    portrait_rect(CalcMenuEntryAddress(2), 14, 70, 78, 48);
    portrait_rect(CalcMenuEntryAddress(3), 97, 70, 48, 48);
    portrait_rect(CalcMenuEntryAddress(4), 150, 70, 78, 48);
    portrait_rect(CalcMenuEntryAddress(5), 233, 70, 89, 48);
    portrait_rect(CalcMenuEntryAddress(6), 14, 132, 308, 24);
    portrait_rect(CalcMenuEntryAddress(7), 67, 161, 202, 48);
    portrait_rect(CalcMenuEntryAddress(12), 14, 161, 48, 48);
    portrait_rect(CalcMenuEntryAddress(13), 274, 161, 48, 48);
    portrait_rect(CalcMenuEntryAddress(14), 14, 222, 308, 24);
    portrait_rect(CalcMenuEntryAddress(15), 67, 251, 202, 48);
    portrait_rect(CalcMenuEntryAddress(16), 14, 251, 48, 48);
    portrait_rect(CalcMenuEntryAddress(17), 274, 251, 48, 48);
    portrait_rect(CalcMenuEntryAddress(8), 14, 312, 146, 48);
    portrait_rect(CalcMenuEntryAddress(9), 166, 312, 156, 48);
    static const uint8_t actions[] = {10, 11};
    portrait_footer(actions, 2, height - 14, 48);
    CalcMenuEntryAddress(10)->upEntry = 9;
    CalcMenuEntryAddress(11)->upEntry = 9;
}

static void portrait_lineup_layout(Menu *menu, int height)
{
    static const uint8_t actions[] = {9, 7, 10, 68, 5, 6, 8};
    uint8_t buttons[sizeof actions];
    int count = 0;
    for (unsigned i = 0; i < sizeof actions; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(actions[i]);
        if (!e->isInvisible && e->onSelect && e->dwWidth && e->dwHeight)
            buttons[count++] = actions[i];
    }
    int bottom = height - 14;
#ifdef SWOS_ANDROID_BUILD
    MenuEntry *back = CalcMenuEntryAddress(11);
    if (!back->isInvisible) {
        static const uint8_t backButton[] = {11};
        bottom = portrait_footer(backButton, 1, bottom, 44) - 5;
        back->background = ENTRY_FRAME_AND_BACK_COLOR;
        back->bgColor = 0xC;
        back->content = ENTRY_STRING;
        back->fg = (uintptr_t)"BACK";
        if (count)
            back->upEntry = buttons[count - 1];
    }
#endif
    const int footer = portrait_footer(buttons, count, bottom, 30);
#ifdef SWOS_ANDROID_BUILD
    if (!back->isInvisible)
        for (int i = count > 2 ? count - 2 + (count % 2) : 0; i < count; ++i)
            CalcMenuEntryAddress(buttons[i])->downEntry = 11;
#endif
    for (int i = 0; i < count && i < 2; i++)
        CalcMenuEntryAddress(buttons[i])->upEntry = i ? 55 : 23;
    portrait_rect(CalcMenuEntryAddress(1), 16, 14, 173, 22);
    CalcMenuEntryAddress(2)->y = 38;
    CalcMenuEntryAddress(3)->y = CalcMenuEntryAddress(4)->y = footer - 14;
    CalcMenuEntryAddress(12)->y = footer - 25;
    for (int i = 38; i <= 55; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        const int row = i < 50 ? (i - 38) / 3 : 4 + (i - 50) / 2;
        const int step = (footer - 162) / 7;
        e->y = 159 + row * step;
        e->dwHeight = step - 2;
    }
    s_playerList.lineup = 1;
    (void)menu;
}

/* Other player browsers keep their native templates and business callbacks.
 * Only independent text actions below the list are promoted to the footer. */
static void portrait_player_browser_layout(Menu *menu, int height)
{
    extern void ViewSquadInit(void), BuyOtherPlayersInit(void), ShowPlayerMarketInit(void);
    if (menu->onInit == ViewSquadInit || menu->onInit == BuyOtherPlayersInit ||
        menu->onInit == ShowPlayerMarketInit) {
        portrait_rect(CalcMenuEntryAddress(0), 14, 13, PORTRAIT_MENU_WIDTH - 28, 22);
        portrait_rect(CalcMenuEntryAddress(1), 14, 38, PORTRAIT_MENU_WIDTH - 28, 15);
    }
    (void)height;
}

static int portrait_player_browser_footer(Menu *menu, int height)
{
    uint8_t buttons[12];
    int count = 0;
    extern void ShowPlayerMarketInit(void), PlayerOffersInit(void), BuyOtherPlayersInit(void);
    for (uint16_t i = 0; i < menu->numEntries && i < sizeof s_playerList.slot; ++i) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (menu->onInit == PlayerOffersInit && ((i >= 9 && i <= 11) || i >= 30))
            continue;
        if (!e->isInvisible && e->onSelect &&
            (e->content == ENTRY_STRING || e->content == ENTRY_STRING_TABLE) &&
            (e->y >= 170 || (menu->onInit == ShowPlayerMarketInit && i == 7) ||
             (menu->onInit == BuyOtherPlayersInit && i == 2)) && e->dwWidth >= 30 && e->dwHeight && !e->beforeDraw &&
            !e->afterDrawCb && count < (int)sizeof buttons)
            buttons[count++] = i;
    }
    const int top = portrait_footer(buttons, count, height - 14, 34);
    for (int i = 0; i < count && i < 2; i++)
        CalcMenuEntryAddress(buttons[i])->upEntry = s_playerList.slot[s_playerList.count - 1];
    return top - 15;
}

static void portrait_player_comparison(Menu *menu, int bottom)
{
    /* Leave the labels between players in their original order. Insert the
     * extra height directly after each row, independent of the footer. */
    const int count = s_playerList.count;
    int extra = (bottom - SCREEN_HEIGHT) / count;
    if (extra > 20)
        extra = 20;
    if (extra < 0)
        extra = 0;
    unsigned limit = menu->numEntries;
    if (limit > sizeof s_playerList.formY / sizeof s_playerList.formY[0])
        limit = sizeof s_playerList.formY / sizeof s_playerList.formY[0];
    if (!s_playerList.formReady) {
        for (unsigned i = 0; i < limit; i++)
            s_playerList.formY[i] = CalcMenuEntryAddress(i)->y;
        s_playerList.formReady = 1;
    }
    extern void PlayerOffersInit(void);
    const int offer = menu->onInit == PlayerOffersInit && menu->numEntries >= 32;
    for (unsigned i = 0; i < limit; i++) {
        MenuEntry *e = CalcMenuEntryAddress(i);
        const int y = s_playerList.formY[i];
        if (offer && (i == 12 || i == 13 || i >= 30))
            continue;
        if (!y || e->y > bottom)
            continue;
        int offset = 0;
        for (int j = 0; j < count; j++)
            if (s_playerList.formY[s_playerList.slot[j]] < y)
                offset += extra;
        if (offer && i != 9 && y >= s_playerList.formY[9])
            offset += 48;
        e->y = y + offset;
        if (portrait_is_player_comparison(e)) {
            e->dwHeight = 8 + extra;
            s_playerList.visible[i] = 1;
        }
    }
}

static void portrait_align_tactics_faces(const Menu *menu)
{
    extern void EditTacticsAfterDrawPlayerNames(MenuEntry *);
    if (menu->numEntries <= 44 || CalcMenuEntryAddress(11)->afterDrawCb != EditTacticsAfterDrawPlayerNames)
        return;
    for (int i = 0; i < 11; i++) {
        const int name = i < 10 ? 12 + i : 27;
        const int face = i < 10 ? 29 + i : 28;
        MenuEntry *faceEntry = CalcMenuEntryAddress(face);
        const MenuEntry *nameEntry = CalcMenuEntryAddress(name);
        faceEntry->y = nameEntry->y;
        faceEntry->dwHeight = nameEntry->dwHeight;
        s_playerList.visible[face] = s_playerList.visible[name] == 1 ? 0 : 2;
    }
}

static int portrait_collect_players(Menu *menu, PortraitLayout layout)
{
    const int search = layout == portrait_search_layout;
    const int searchFirst = menu->numEntries - PORTRAIT_SEARCH_ROWS - 4;
    extern void ShowPlayerMarketInit(void);
    extern uint16_t _playerMarketVisibleItemCount, _numPlayersOnTransferMarket;
    int nativeTop = SCREEN_HEIGHT;
    for (uint16_t i = 0; i < menu->numEntries && i < sizeof s_playerList.slot; i++) {
        const MenuEntry *e = CalcMenuEntryAddress(i);
        if (e->isInvisible)
            continue;
        const int searchRow = search && ((i >= searchFirst && i < searchFirst + CLASSIC_SEARCH_ROWS) ||
            i >= searchFirst + CLASSIC_SEARCH_ROWS + 4);
        if (!searchRow && !portrait_is_player_row(e))
            continue;
        int index = -1, players = 0;
        if (menu->onInit == ShowPlayerMarketInit) {
            index = i >= PORTRAIT_MARKET_EXTRA_FIRST ?
                CLASSIC_SEARCH_ROWS + i - PORTRAIT_MARKET_EXTRA_FIRST : i - 10;
            players = _playerMarketVisibleItemCount;
        } else if (layout == portrait_transfer_layout) {
            index = i < 26 ? i - 9 : i - 26 + 5;
            players = _numPlayersOnTransferMarket;
        }
        if (PortraitPreview_IsFixture())
            players = 25;
        if (index >= 0) {
            CalcMenuEntryAddress(i)->isDisabled = index >= players;
            if (index >= players) {
                s_playerList.visible[i] = 2;
                continue;
            }
        }
        s_playerList.slot[s_playerList.count++] = i;
        if (e->y > 0 && e->y < nativeTop)
            nativeTop = e->y;
    }
    return nativeTop;
}

static PortraitLayout menu_portrait_layout(void)
{
    extern int32_t GameLoop_MatchRunning(void);
    extern int _gArcadeMode;
    if (!_currentMenuPtr || _gArcadeMode || GameLoop_MatchRunning())
        return NULL;
    Menu *menu = (Menu *)_currentMenu;
    extern void DIYCupInit(void), SelectFilesInit(void), ContinueInit(void), ContinueAbortInit(void);
    extern void CareerOverInit(void);
    if (menu->onInit == DIYCupInit && menu->numEntries > 10)
        return portrait_cup_layout;
    if (menu->onInit == CareerOverInit && menu->numEntries == 9)
        return portrait_career_over_layout;
    if (menu->onInit == SelectFilesInit && menu->numEntries == 52)
        return portrait_file_layout;
    if ((menu->onInit == ContinueInit && menu->numEntries == 2) ||
        (menu->onInit == ContinueAbortInit && menu->numEntries == 4))
        return portrait_dialog_layout;
    if (PortraitOverrides_Original())
        return portrait_original_layout;
    if (Menu_IsMainMenu() && menu->numEntries >= 16)
        return portrait_main_layout;
    if (PortraitPreview_IsFixture() && PortraitPreview_IsSearch((const uint8_t *)_currentMenuPtr))
        return portrait_search_layout;
    extern int MenuDialog_IsPortraitScreen(const Menu *);
    extern void MenuDialog_PortraitLayout(Menu *, int);
    if (MenuDialog_IsPortraitScreen(menu))
        return MenuDialog_PortraitLayout;
#ifdef SWOS_ANDROID_BUILD
    extern void WorldSearchPortraitInit(void), NationalSearchPortraitInit(void), ModernSearchPortraitInit(void);
    if ((menu->onInit == WorldSearchPortraitInit || menu->onInit == NationalSearchPortraitInit ||
         menu->onInit == ModernSearchPortraitInit) &&
        (menu->numEntries == PORTRAIT_SEARCH_ROWS + 8 ||
         menu->numEntries == PORTRAIT_SEARCH_ROWS + 9))
        return portrait_search_layout;
#endif
    extern void SquadInit(void);
    extern void SquadPortrait_Layout(Menu *, int);
    if (menu->onInit == SquadInit &&
        menu->numEntries - (PlayerProfile_Menu(menu) ? PLAYER_PROFILE_HEADS : 0) == 80)
        return SquadPortrait_Layout;
    extern void PlayMatchMenuInit(void);
    if (menu->onInit == PlayMatchMenuInit && menu->numEntries >= 69)
        return portrait_lineup_layout;
    extern void ContestMenuInit(void);
    if (menu->onInit == ContestMenuInit && menu->numEntries == 44)
        return portrait_contest_layout;
    extern void OptionsMenuBeforeDraw(void);
    if (menu->onInit == OptionsMenuBeforeDraw && menu->numEntries >= 29)
        return portrait_options_layout;
    extern void TransferMarketInit(void), ClubBusinessInit(void), WorldWinnersMenuInit(void), ShowPlayerMarketInit(void);
    extern void PlayerOffersInit(void);
    if (menu->onInit == PlayerOffersInit)
        return portrait_player_browser_layout;
    if (PortraitPreview_IsFixture() && menu->onInit == ShowPlayerMarketInit)
        return portrait_player_browser_layout;
    if (menu->onInit == TransferMarketInit && menu->numEntries >= 32)
        return portrait_transfer_layout;
    if (menu->onInit == ClubBusinessInit && menu->numEntries == 22)
        return portrait_finances_layout;
    if (menu->onInit == WorldWinnersMenuInit && menu->numEntries > 5)
        return portrait_winners_layout;
    extern void SelectTeamsInit(void);
    if (menu->onInit == SelectTeamsInit && menu->numEntries >= 91)
        return portrait_team_picker_layout;
    extern void ChooseTeamsFriendlyInitFinish(void);
    if (menu->onInit == ChooseTeamsFriendlyInitFinish && menu->numEntries >= 57)
        return portrait_choose_team_layout;
#ifdef SWOS_ANDROID_BUILD
    for (uint16_t i = 0; i < menu->numEntries; i++)
        if (portrait_is_player_row(CalcMenuEntryAddress(i)))
            return portrait_player_browser_layout;
    return portrait_plain_actions(menu) ? portrait_action_layout : portrait_native_layout;
#else
    return portrait_plain_actions(menu) ? portrait_action_layout : portrait_native_layout;
#endif
}

/* Main and Career support switching back to their native baseline during a
 * live editor session. Automatic layout mutates the unpacked entries. Retain
 * the pre-layout geometry and focus links while that baseline is active. */
extern uint8_t _careerMenu[];
static MenuEntry s_beforeAutomatic[32];
static unsigned s_beforeAutomaticCount;

static void portrait_restore_baseline(Menu *menu, PortraitLayout layout)
{
    if (layout == portrait_original_layout) {
        for (unsigned i = 0; i < s_beforeAutomaticCount; i++) {
            MenuEntry *e = CalcMenuEntryAddress((uint16_t)i);
            const MenuEntry *original = &s_beforeAutomatic[i];
            portrait_rect(e, original->x, original->y, original->dwWidth, original->dwHeight);
            e->leftEntry = original->leftEntry;
            e->rightEntry = original->rightEntry;
            e->upEntry = original->upEntry;
            e->downEntry = original->downEntry;
            e->directionUp = original->directionUp;
            e->directionDown = original->directionDown;
            e->directionLeft = original->directionLeft;
            e->directionRight = original->directionRight;
            e->skipUpEntry = original->skipUpEntry;
            e->skipDownEntry = original->skipDownEntry;
            e->skipLeftEntry = original->skipLeftEntry;
            e->skipRightEntry = original->skipRightEntry;
        }
        s_beforeAutomaticCount = 0;
    } else if (!s_beforeAutomaticCount && menu->numEntries <= sizeof s_beforeAutomatic / sizeof s_beforeAutomatic[0] &&
               (Menu_IsMainMenu() || _currentMenuPtr == (uintptr_t)_careerMenu)) {
        s_beforeAutomaticCount = menu->numEntries;
        for (unsigned i = 0; i < s_beforeAutomaticCount; i++)
            s_beforeAutomatic[i] = *CalcMenuEntryAddress((uint16_t)i);
    }
}

static void draw_portrait_menu(Menu *menu, int height, PortraitLayout layout)
{
    if (PortraitPreview_StableFrame()) {
        _menuCursorFrame = 0;
        _menuTextBlinkCounter = 0;
    }
    portrait_menu_background(height);
    /* UnpackMenu has already added the classic 24-pixel origin. */
    _menu_draw_x_offset = 0;
    g_portraitMenuHeight = height;
    g_portraitMenuTarget = s_portraitPixels;

    for (uint16_t i = 0; i < menu->numEntries; i++)
        CalcMenuEntryAddress(i)->alreadyDrawn = 0;
    if (s_playerList.menu != _currentMenuPtr) {
        s_playerList.menu = _currentMenuPtr;
        s_playerList.first = s_playerList.formReady = 0;
    }
    s_playerList.count = s_playerList.capacity = s_playerList.lineup = 0;
    memset(s_playerList.visible, 0, sizeof s_playerList.visible);
    memset(s_playerList.scratch, 0, sizeof s_playerList.scratch);
    PortraitOverrides_BeginFrame();
    portrait_restore_baseline(menu, layout);
    layout(menu, height);
    if (Menu_IsMainMenu() && menu->numEntries >= 16 && layout == portrait_original_layout) {
        static const uint8_t careerActions[] = {11, 12};
        if (!CalcMenuEntryAddress(11)->isInvisible || !CalcMenuEntryAddress(12)->isInvisible)
            portrait_footer(careerActions, 2, height - 14, 48);
    }
    if (_currentMenuPtr == (uintptr_t)_careerMenu && menu->numEntries == 18)
        portrait_career_setup_layout(height);
    if (layout == portrait_native_layout || layout == portrait_original_layout)
        DrawMenuPanelBackground();
    if (!PortraitPreview_IsFixture() && menu->onDraw)
        CallMenuCallback((void *)menu->onDraw);
    { extern void MenuExtras_BeforeDraw(void); MenuExtras_BeforeDraw(); }
    extern void SquadPortrait_Layout(Menu *, int);
    if (layout == SquadPortrait_Layout || layout == portrait_lineup_layout ||
        layout == portrait_transfer_layout || layout == portrait_search_layout ||
        layout == portrait_player_browser_layout) {
        const int nativeTop = portrait_collect_players(menu, layout);
        int top = 72, bottom = height - 84, left = 16, width = 304;
        int comparison = 0;
        if (layout == SquadPortrait_Layout) {
            extern int SquadCanBrowseReserves(void);
            if (SquadCanBrowseReserves() || PortraitPreview_IsFixture())
                bottom = height - 116;
        }
        if (layout == portrait_lineup_layout) {
            top = 54;
            extern int PlayMatchCanBrowseReserves(void);
            bottom = CalcMenuEntryAddress(12)->y -
                ((PortraitPreview_IsFixture() || PlayMatchCanBrowseReserves()) ? 49 : 6);
            left = 24;
            width = 167;
        } else if (layout == portrait_transfer_layout) {
            top = 170;
            bottom = height - 109;
        } else if (layout == portrait_search_layout) {
            top = PORTRAIT_SEARCH_TOP + 2;
            bottom = height - PORTRAIT_SEARCH_FOOTER;
        } else if (layout == portrait_player_browser_layout && s_playerList.count) {
            const MenuEntry *row = CalcMenuEntryAddress(s_playerList.slot[0]);
            bottom = portrait_player_browser_footer(menu, height);
            comparison = portrait_is_player_comparison(row);
            /* Keep the roster clear of the editor's pitch and tools. */
            left = row->x;
            width = row->dwWidth;
            if (nativeTop < SCREEN_HEIGHT)
                top = nativeTop;
            extern void ShowPlayerMarketInit(void);
            if (menu->onInit == ShowPlayerMarketInit)
                top = 102;
            extern void ViewSquadInit(void), BuyOtherPlayersInit(void);
            if (menu->onInit == ViewSquadInit || menu->onInit == BuyOtherPlayersInit)
                top = 60;
            extern int ViewSquadCanBrowseReserves(void);
            if (menu->onInit == ViewSquadInit && ViewSquadCanBrowseReserves() && bottom > height - 88)
                bottom = height - 88;
            if (top > 175)
                top = 175;
        }
        if (comparison)
            portrait_player_comparison(menu, bottom);
        else if (width > 0)
            portrait_player_rows(menu, top, bottom, left, width);
        else
            s_playerList.count = 0;

        extern void PlayerOffersInit(void);
        if (menu->onInit == PlayerOffersInit && menu->numEntries >= 32) {
            enum { BUTTON_WIDTH = 52, BUTTON_HEIGHT = 44, GAP = 6 };
            const int y = CalcMenuEntryAddress(9)->y;
            portrait_rect(CalcMenuEntryAddress(menu->numEntries - 2), 14, y, BUTTON_WIDTH, BUTTON_HEIGHT);
            portrait_rect(CalcMenuEntryAddress(9), 72, y, 192, BUTTON_HEIGHT);
            portrait_rect(CalcMenuEntryAddress(menu->numEntries - 1), 270, y, BUTTON_WIDTH, BUTTON_HEIGHT);
            int exchangeY = y + BUTTON_HEIGHT + GAP;
            for (unsigned i = 0; i < 2; ++i) {
                MenuEntry *row = CalcMenuEntryAddress(16 + i);
                MenuEntry *sign = CalcMenuEntryAddress(6 + i);
                portrait_rect(CalcMenuEntryAddress(10 + i), 270, exchangeY, BUTTON_WIDTH, BUTTON_HEIGHT);
                sign->y = exchangeY + (BUTTON_HEIGHT - sign->dwHeight) / 2;
                row->y = exchangeY + BUTTON_HEIGHT + GAP;
                exchangeY = row->y + row->dwHeight + GAP;
            }
        }
        if (layout == portrait_player_browser_layout)
            portrait_align_tactics_faces(menu);
        if (layout == portrait_lineup_layout) {
            CalcMenuEntryAddress(37)->y = height;
        } else {
            extern void ViewSquadInit(void);
            if (menu->onInit == ViewSquadInit && menu->numEntries > 21) {
                MenuEntry *rotate = CalcMenuEntryAddress(21);
                rotate->y = MenuPortrait_PlayerVisible(20) ? CalcMenuEntryAddress(20)->y : height;
                rotate->dwHeight = CalcMenuEntryAddress(20)->dwHeight;
            }
        }
    }
#ifdef SWOS_ANDROID_BUILD
    extern void ContestMenuInit(void);
    const int contest = !PortraitPreview_IsFixture() && (layout == portrait_contest_layout ||
        (layout == portrait_original_layout && menu->onInit == ContestMenuInit && menu->numEntries == 44));
#else
    const int contest = 0;
#endif
#ifdef SWOS_SDL_BUILD
    layout_reserve_buttons(menu, height);
#endif
    const uint16_t count = contest ? 19 : menu->numEntries;
    extern void DIYLeagueTournamentInit(void);
    const int standings = menu->onInit == DIYLeagueTournamentInit && count >= 42;
    uint16_t order[512];
    const int sorted = PortraitOverrides_Height() && count <= sizeof order / sizeof order[0];
    if (sorted) {
        for (uint16_t i = 0; i < count; i++) {
            uint16_t at = i;
            const int layer = PortraitOverrides_Order(i);
            while (at && PortraitOverrides_Order(order[at - 1]) > layer) {
                order[at] = order[at - 1];
                at--;
            }
            order[at] = i;
        }
    }
    for (uint16_t i = 0; i < count; i++) {
        const uint16_t ordinal = sorted ? order[i] : i;
        /* The standings callback draws these native header and column slots. */
        if (standings && ordinal >= 24 && ordinal <= 39)
            continue;
        if (MenuPortrait_PlayerVisible(ordinal) &&
            (ordinal >= sizeof s_playerList.scratch || !s_playerList.scratch[ordinal]))
        {
            MenuEntry *entry = CalcMenuEntryAddress(ordinal);
            if (PortraitPreview_IsFixture())
                PortraitPreview_Entry(entry);
            DrawMenuItem(entry);
        }
    }
    if (s_playerList.capacity > 0 && s_playerList.count > s_playerList.capacity) {
        char page[24];
        int end = s_playerList.first + s_playerList.capacity;
        if (end > s_playerList.count)
            end = s_playerList.count;
        snprintf(page, sizeof page, "%d-%d / %d", s_playerList.first + 1, end, s_playerList.count);
        DrawMenuTextRightAligned(s_playerList.left + s_playerList.width - 2,
                                 s_playerList.contentBottom + 2, 7, (uint8_t *)page,
                                 (uint8_t *)_charTables[0]);
    }
#ifdef SWOS_ANDROID_BUILD
    if (contest) {
        extern void ContestPortrait_DrawFixtures(void);
        ContestPortrait_DrawFixtures();
    }
#endif
    { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }
#ifdef SWOS_SDL_BUILD
    PlayerProfile_FinishDraw();
#endif
    if (!menu->selectedEntry || MenuPortrait_PlayerVisible(menu->selectedEntry->ordinal))
        DrawSelectedMenuItemFrame();
    if (Menu_IsMainMenu()) {
        const int classic = layout == portrait_original_layout;
        DrawMenuText(classic ? 4 : 14, classic ? 256 : height - 15, 7,
                     (uint8_t *)Build_ScreenText(), (uint8_t *)_charTables[0]);
    }
    g_portraitMenuTarget = NULL;
    PortraitOverrides_EndFrame();
    Platform_PublishPortraitMenu(s_portraitPixels);
    WaitForVSync();
}
#endif

void DrawMenu(void)
{
    Menu *menu = (Menu *)_currentMenu;
    MenuEntry *entry;
    int16_t i, count;
    MenuVoidFn onDrawPtr;

#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget)
        return;
#endif
#ifdef SWOS_SDL_BUILD
    PlayerProfile_BeginDraw();
#endif
    _menuStatus = 0;
#ifdef SWOS_NATIVE_PORTRAIT
    if (_currentMenuPtr && Platform_PortraitMenuPreferred())
        PortraitOverrides_Poll((const uint8_t *)_currentMenuPtr);
    const PortraitLayout layout = menu_portrait_layout();
    const int designHeight = PortraitOverrides_Height();
    const int portraitHeight = layout && Platform_PortraitMenuPreferred()
        ? (designHeight ? designHeight : Platform_PortraitMenuHeight()) : 0;
    Platform_SetMenuPresentation(_currentMenuPtr, layout != NULL, portraitHeight);
    if (portraitHeight) {
        draw_portrait_menu(menu, portraitHeight, layout);
        return;
    }
#endif
    _menuTextBlinkCounter = 0;
    /* Widescreen: center all menu drawing. Set once here; every partial redraw
     * (CallDrawMenuItem, DrawMultipleItems, selector, custom callbacks, ...)
     * inherits it. The in-match game loop resets it to 0 for the world. */
#if defined(AGA) && !defined(SWOS_SDL_BUILD)
    /* AGA FMODE widen (PLANE_STRIDE 44->52) left the whole menu FOREGROUND 16px
     * (= AGA_MENU_FG_SHIFT_BYTES*8) left of the stock/OCS item position -- verified
     * pixel-for-pixel against a real OCS capture (the entry boxes AND the logo
     * sprite are uniformly offset). _menu_draw_x_offset is a BYTE offset added to
     * the frontbuffer base by FillRectangle (entry boxes), the glyph blit (text),
     * AND the sprite blit (the logo is MENU_CMD_SPRITE_FG sprite 224) -- but NOT by
     * BlitterCopyPanelToScreen2, so the background stays full-screen. Nudging it 2
     * bytes right realigns the foreground with OCS without touching the backdrop
     * (no left black strip). */
    enum { AGA_MENU_FG_SHIFT_BYTES = 2 };
    _menu_draw_x_offset = WIDE_MARGIN + AGA_MENU_FG_SHIFT_BYTES;
#else
    _menu_draw_x_offset = WIDE_MARGIN;
#endif

    BlitterCopyPanelToScreen2();
    DrawMenuPanelBackground();

#ifdef SWOS_SDL_BUILD
    layout_reserve_buttons(menu, 0);
#endif
    /* Clear all alreadyDrawn flags */
    count = (int16_t)menu->numEntries;
    entry = (MenuEntry *)_menuEntries;
    for (i = 0; i < count; i++) {
        entry->alreadyDrawn = 0;
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }

    /* Call onDraw callback if present */
    onDrawPtr = menu->onDraw;
    if (onDrawPtr != 0) {
        CallMenuCallback((void *)onDrawPtr);
    }
#ifdef SWOS_SDL_BUILD
    { extern void MenuExtras_BeforeDraw(void); MenuExtras_BeforeDraw(); }   /* (a JSON menu's description line) */
#endif

    /* Draw all entries (centered via the persistent _menu_draw_x_offset). */
#ifdef SWOS_SDL_BUILD
    MenuTextFit_Sweep();                /* (SWOS_TEXT_FIT=1 only: measures, then quits) */
    s_ovTexts = 0;
    s_ovCollect = menu_overlap_on();
    if (s_ovCollect)
        menu_overlap_widths();
#endif
#ifdef SWOS_SDL_BUILD
    { extern void ModHooks_MenuDrawBegin(void); ModHooks_MenuDrawBegin(); }  /* (the whole menu again) */
#endif
    entry = (MenuEntry *)_menuEntries;
    count = (int16_t)menu->numEntries;
    for (i = 0; i < count; i++) {
        DrawMenuItem(entry);
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }
#ifdef SWOS_SDL_BUILD
    PlayerProfile_FinishDraw();
#endif
    /* DOS DrawMenu draws the selection frame before it flips; with the whole menu
     * redrawn every frame, nothing else would. */
    if (s_menuFlags & MENU_FLAG_DOS_REDRAW)
        DrawSelectedMenuItemFrame();
#ifdef SWOS_SDL_BUILD
    if (menu_overlap_on()) {
        menu_overlap_check();
        s_ovCollect = 0;
    }
#endif

    /* Draw the release name in the bottom strip after the main menu entries. */
    if (Menu_IsMainMenu())
        DrawMenuText(4, 256, 7, (uint8_t *)Build_ScreenText(),
                     (uint8_t *)_charTables[0]);   /* [0] = the small font */

#ifdef SWOS_SDL_BUILD
    { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }       /* (a JSON menu's images) */
#endif
    { extern void ModHooks_MenuDrawn(void); ModHooks_MenuDrawn(); }   /* (a mod's menu overlay) */
    WaitForVSync();
    BlitterCopyOverlayToScreen();
}

/* ================================================================
 * UpdateBlinkingMenuText
 * ================================================================ */
__attribute__((used, externally_visible))
void UpdateBlinkingMenuText(void)
{
    Menu *menu = (Menu *)_currentMenu;
    int16_t d6, d5, d7, i;
    MenuEntry *entry;
    uint16_t counter;

    _menuTextBlinkCounter = (_menuTextBlinkCounter + 1) & 0x1F;
    counter = _menuTextBlinkCounter;

    for (d6 = 1; d6 >= 0; d6--) {
        d5 = 0;
        d7 = (int16_t)menu->numEntries;
        entry = (MenuEntry *)_menuEntries;

        for (i = 0; i < d7; i++) {
            if (entry->content != NO_FOREGROUND) {
                uint16_t flags = entry->stringFlags;
                if (flags & (1 << 13)) {
                    if (counter == 0) {
                        DrawMenuBackWithCheck(entry);
                        DrawMenuItem(entry);
                        d5++;
                    } else if (counter == 24) {
                        uint16_t savedContent = entry->content;
                        entry->content = 0;
                        DrawMenuBackWithCheck(entry);
                        DrawMenuItem(entry);
                        d5++;
                        entry->content = savedContent;
                    }
                }
            }
            entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
        }

        if (d5 == 0)
            return;
        WaitForVSync();
    }
}

/* ================================================================
 * MenuCheckControls
 * ================================================================ */
__attribute__((used, externally_visible))
void MenuCheckControls(void)
{
    uint16_t d2;

    GetKey();

    d2 = _lastFrameTicks;

    if (_fireCounter > 0)
        _fireCounter = 0;

    if (_player1ClearFlag) {
        _pl1Fire = 0;
        _shortFire = 0;
        _fire = 0;
        _left = 0;
        _right = 0;
        _up = 0;
        _down = 0;
        _menuControlsDirection = -1;
        _menuControlsDirection2 = -1;
    } else {
        Player1StatusProc();

        if (_pl1FireCounter != 0) {
            _fireCounter = _pl1FireCounter;
            if (_pl1FireCounter > 0)
                _pl1FireCounter = 0;
        }

        if (_pl1Fire == 0) {
            if ((_allowShorterMenuItemsWithFrames & 0xFFFF) != 0) {
                _pl1SkipFireCounter++;
                _pl1Fire = ((uint8_t)_pl1SkipFireCounter) & 1;
            }
            if ((_allowShorterMenuItemsWithFrames >> 16) != 0) {
                _pl1Fire = 1;
            }
        }

        _shortFire = (uint16_t)_pl1ShortFire;
        _fire = (uint16_t)_pl1Fire;
        _left = _pl1Left;
        _right = _pl1Right;
        _up = _pl1Up;
        _down = _pl1Down;
        _menuControlsDirection = _pl1Direction;
        _menuControlsDirection2 = _pl1Direction;
    }

    _pl2Fire = 0;

    if (!_player2ClearFlag && _twoPlayers) {
        Player2StatusProc();

        if (_pl2FireCounter != 0) {
            _fireCounter = _pl2FireCounter;
            if (_pl2FireCounter > 0)
                _pl2FireCounter = 0;
        }

        if (_pl2Fire == 0 && _pl2SkipFireCounter != 0) {
            _pl2Fire = 1;
        }

        _shortFire |= (uint16_t)_pl2ShortFire;
        _fire |= (uint16_t)_pl2Fire;
        _left |= _pl2Left;
        _right |= _pl2Right;
        _up |= _pl2Up;
        _down |= _pl2Down;

        if (_pl1Direction < 0) {
            _menuControlsDirection = _pl2Direction;
            _menuControlsDirection2 = _pl2Direction;
        }
    }

    if (_fireResetFlag) {
        if (_fire == 0)
            _fireResetFlag = 0;
        else {
            _fire = 0;
            _shortFire = 0;
        }
    }

    if (_shortFire != 0) {
        _longFireTime = 0;
        _longFireFlag = 0;
    } else if (_fire != 0) {
        _longFireTime += d2;
        if (_longFireTime >= 0x18) {
            _longFireTime = 0x10;
            _longFireFlag++;
            _shortFire = 1;
        }
    }

    {
        int16_t curDir = _menuControlsDirection;
        uint16_t threshold = (_fire != 0) ? 0x18 : 0x0C;
        uint16_t resetVal = (_fire != 0) ? 0x10 : 8;

        if (curDir == _lastControls) {
            _controlsHeldTimer += d2;
            if (_controlsHeldTimer >= threshold) {
                _controlsHeldTimer = resetVal;
                _menuControlsDirection = curDir;
            } else {
                _menuControlsDirection = -1;
            }
        } else {
            _controlsHeldTimer = 0;
            _lastControls = curDir;
        }
    }

    if (_fire == 0 && _menuControlsDirection < 0) {
        uint16_t key = _currentKey;
        if (key == 0x10) {
            _menuControlsDirection = 0;
        } else if (key == 0x12) {
            _menuControlsDirection = 2;
        } else if (key == 0x11) {
            _menuControlsDirection = 4;
        } else if (key == 0x13) {
            _menuControlsDirection = 6;
        } else if (key == 0x0D) {
            _shortFire = 1;
            _fire = 1;
        }
    }
}

/* ================================================================
 * MenuInputInjectPoint — STABLE breakpoint anchor for the test harness.
 *
 * Called from MenuProc immediately after MenuCheckControls() (which sets the
 * frame's input globals) and before the d7/onSelect dispatch. The harness breaks
 * on this SYMBOL to inject menu input — robust to line-number shifts, unlike the
 * old hardcoded `menu_system.c:<line>` breakpoint which silently broke whenever
 * code above it moved. The empty asm-with-memory-clobber keeps the call from
 * being optimized away; cost is one no-op call per menu frame.
 * See scripts/swos_plugin.py (MENU_INJECT_SYMBOL).
 * ================================================================ */
/* The season-end SPACE latch, for the career autopilot (src/career_autopilot.c). */
void MenuSystem_LatchSeasonSkip(void)
{
    s_seasonSkipLatched = 1;
}

__attribute__((used, externally_visible, noinline))
void MenuInputInjectPoint(void)
{
    __asm__ volatile("" ::: "memory");
}

/* ================================================================
 * MenuProc
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
void MenuProc(void)
{
    Menu *menu;
    MenuEntry *selectedEntry;
    MenuEntryFn onSelectPtr;
    uint16_t d7;
    int16_t dir;

#ifdef SWOS_SDL_BUILD
    /* If Platform_RequestQuit flagged a quit from the SDL event pump,
     * longjmp back to FrontEndMainLoop now — short-circuits the entire
     * nested menu state machine so we don't flicker between submenus
     * as they each return and re-activate on the way out. */
    extern void Platform_CheckQuitRequest(void);
    Platform_CheckQuitRequest();
#endif

    /* Drop the season-end skip latch the moment the chain ends, so the
     * next chain (e.g. start of the next season-end review) gets the
     * full per-screen dwell unless the user presses SPACE / button 2
     * again. */
    if (_seasonUpdateInProgress == 0)
        s_seasonSkipLatched = 0;

    ReadTimerDelta();

    if (_magicValue != 0x12345678) {
        _panicReasonCode = 0x9999;
        _errorMessagePtr = (char *)_aStackOverflow;
        PanicHaltLoop();
        return;
    }

    if ((_irqCookieObfuscated ^ 0xCFD1F8B3) != 0x1754)
        return;

#ifdef SWOS_NATIVE_PORTRAIT
#ifdef _WIN32
    if (g_portraitEditorPath)
        PortraitEditor_Tick();
#elif defined(SWOS_PORTRAIT_DEV)
    if (PortraitPreview_AndroidTick())
        return;
#endif
    if (menu_portrait_layout() && Platform_PortraitMenuPreferred()) {
        _menuTextBlinkCounter = (_menuTextBlinkCounter + 1) & 0x1f;
        _menuCursorFrame++;
        DrawMenu();
    } else
#endif
    if (s_menuFlags & MENU_FLAG_DOS_REDRAW) {
        /* DOS MenuProc, which SWOS 2020's menus are written against: redraw the
         * whole menu every frame -- onDraw, every entry, the selection frame --
         * so a handler can change entries from onDraw without redrawing them
         * itself. DrawMenu presents the frame. */
        _menuCursorFrame++;
        DrawMenu();
    } else {
        if (_menuStatus == 0) {
            DrawSelectedMenuItemFrame();
#ifdef SWOS_SDL_BUILD
            { extern void MenuExtras_Drawn(void); MenuExtras_Drawn(); }       /* (its images, every frame) */
#endif
            { extern void ModHooks_MenuDrawn(void); ModHooks_MenuDrawn(); }   /* (a mod's menu overlay) */
            WaitForVSync();
        }

        _menuCursorFrame++;

        if (_menuStatus != 0)
            DrawMenu();
    }

    if (_menuFade != 0) {
        FadeIn();
        _menuFade = 0;
    }
#ifdef _WIN32
    if (g_portraitEditorPath && Platform_PortraitMenuActive())
        return;
#endif

#ifdef SWOS_NATIVE_PORTRAIT
    if (!Platform_PortraitMenuActive())
#endif
        UpdateBlinkingMenuText();
    MenuCheckControls();
#ifdef SWOS_ANDROID_BUILD
    if (Platform_PortraitMenuActive() &&
        (_menuControlsDirection == 2 || _menuControlsDirection == 6)) {
        extern int MenuDialog_IsPortraitScreen(const Menu *);
        extern int MenuDialog_PortraitScroll(int);
        if (MenuDialog_IsPortraitScreen((const Menu *)_currentMenu) &&
            MenuDialog_PortraitScroll(_menuControlsDirection == 2 ? 1 : -1)) {
            _menuControlsDirection = _menuControlsDirection2 = -1;
        }
    }
#endif
    MenuInputInjectPoint();   /* stable harness input-injection anchor — break here by SYMBOL */
#ifdef SWOS_SDL_BUILD
    { extern void MenuMouse_Frame(void); MenuMouse_Frame(); }            /* the mouse (menu_mouse.c) */
    { extern void CareerAutopilot_Tick(void); CareerAutopilot_Tick(); }  /* --career-golden */
    { extern void SettingsMenus_MenuFrame(void); SettingsMenus_MenuFrame(); }  /* F6 quick save (settings_menus.c) */
#endif

    menu = (Menu *)_currentMenu;
    selectedEntry = menu->selectedEntry;
    _controlMask = 0;

    onSelectPtr = selectedEntry->onSelect;
#ifdef SWOS_NATIVE_PORTRAIT
    if (Platform_PortraitMenuActive() && !PortraitOverrides_EntryVisible(selectedEntry->ordinal))
        onSelectPtr = NULL;
#endif
    if (onSelectPtr == 0
#ifdef SWOS_SDL_BUILD
        || (selectedEntry->isDisabled && PlayerProfile_HeadForRow(selectedEntry->ordinal) >= 0)
#endif
       )
        goto no_event_or_done;

    d7 = 0;
    if (_shortFire) d7 |= (1 << 5);
    if (_fire)      d7 |= (1 << 0);
    if (_left)      d7 |= (1 << 1);
    if (_right)     d7 |= (1 << 2);
    if (_up)        d7 |= (1 << 3);
    if (_down)      d7 |= (1 << 4);

    dir = _menuControlsDirection;
    if (dir >= 0) {
        uint16_t diagIdx = (uint16_t)dir >> 1;
        switch (diagIdx) {
        case 0: d7 |= (1 << 8); break;
        case 1: d7 |= (1 << 7); break;
        case 2: d7 |= (1 << 9); break;
        case 3: d7 |= (1 << 6); break;
        }
    }

    {
        int ord = swos_autoskip_entry_ordinal((void *)selectedEntry, _menuEntries);
        SWOS_AUTOSKIP_LOG("MenuProc: dispatch entry=%d ctrlMask=0x%04x d7=0x%04x onSelect=%p "
                          "(short-circuit=%s)",
                          ord,
                          (unsigned)selectedEntry->controlMask,
                          (unsigned)d7,
                          (void *)(uintptr_t)onSelectPtr,
                          selectedEntry->controlMask == 0xFFFF ? "yes" : "no");
    }

    if (d7 != 0)
        HLOG("dispatch-try mask=0x%04x d7=0x%04x onSelect=%p\n",
             (unsigned)selectedEntry->controlMask, (unsigned)d7, (void *)(uintptr_t)onSelectPtr);

    if (selectedEntry->controlMask != 0xFFFF) {
        d7 &= selectedEntry->controlMask;
        if (d7 == 0) {
            SWOS_AUTOSKIP_LOG("MenuProc: skipping onSelect (d7 & mask == 0)");
            goto no_event_or_done;
        }
    } else if (_seasonUpdateInProgress != 0) {
        /* Hold the menu visible for ~1 s so the user can read each
         * cup/league result during a season transition. Without this the
         * controlMask=0xFFFF entry fires on iteration 1 and the chain
         * flashes by in milliseconds — see Amiga visual reference.
         *
         * SPACE / second controller button latches s_seasonSkipLatched,
         * draining the hold counter for THIS menu AND every remaining menu
         * in the chain. The latch clears the next time seasonUpdateInProgress
         * drops to 0 (see top of MenuProc), so a single press skips the whole
         * sequence without the user having to hold the button. */
#ifdef SWOS_SDL_BUILD
        if (_pauseSkipRequested)
            s_seasonSkipLatched = 1;
#else
        /* Amiga: SPACE is post-LUT 0x20 in currentKey (NOT the raw 0x40 in
         * keyIn). MenuCheckControls already called GetKey() this frame, so
         * currentKey reflects the latest key. */
        if (_currentKey == 0x20)
            s_seasonSkipLatched = 1;
#endif
        if (s_seasonSkipLatched) {
            s_seasonUpdateHoldCounter = SEASON_UPDATE_MENU_HOLD_FRAMES;
        } else if (s_seasonUpdateHoldCounter < SEASON_UPDATE_MENU_HOLD_FRAMES) {
            s_seasonUpdateHoldCounter++;
            SWOS_AUTOSKIP_LOG("MenuProc: holding (counter=%u/%u)",
                              (unsigned)s_seasonUpdateHoldCounter,
                              (unsigned)SEASON_UPDATE_MENU_HOLD_FRAMES);
            goto no_event_or_done;
        }
    }

    _controlMask = d7;
    SWOS_AUTOSKIP_LOG("MenuProc: -> CallMenuOnSelect (exitMenu before=%u)", (unsigned)_exitMenu);
    /* Original asm MenuProc kept a5 = selectedEntry when calling onSelect.
       Many callbacks (SelectTeamsCommon, SelectLeaguesCommon etc.) read a5
       to get the entry's ordinal and string pointer. */
    CallMenuOnSelect((void *)onSelectPtr, (void *)selectedEntry);
    SWOS_AUTOSKIP_LOG("MenuProc: <- CallMenuOnSelect (exitMenu after=%u)", (unsigned)_exitMenu);

no_event_or_done:
#ifdef SWOS_SDL_BUILD
    /* Menu navigation log: every direction the menu sees, what it walked through and
     * where the cursor ended up -- for a cursor that will not move on one machine
     * and moves on every other (the log-in screen, 2026-09-24). ON by default in a
     * TESTER build, so a tester only has to run the game and send SWOS.log -- no
     * environment variables to set; a line is written only when a direction is
     * pressed. SWOS_MENU_NAV_LOG=0/1 overrides either way. Ordinals are the menu
     * JSON's item numbers. */
    static int8_t s_navLog = -1;
    if (s_navLog < 0) {
        const char *v = getenv("SWOS_MENU_NAV_LOG");
#ifdef SWOS_TEST_RULES      /* a tester build (include/test_rules.h) */
        s_navLog = v ? (v[0] != '0') : 1;
#else
        s_navLog = v ? (v[0] != '0') : 0;
#endif
    }
    if (s_navLog && (_menuControlsDirection >= 0 || _pl1Direction >= 0 || (_twoPlayers && _pl2Direction >= 0) ||
                     (_currentKey >= 0x10 && _currentKey <= 0x13)))
        fprintf(stderr, "[menu-nav] on #%u: dir=%d fire=%u (pl1 dir=%d fire=%u, pl2 dir=%d fire=%u, "
                        "two=%u, key=0x%02x)%s\n", (unsigned)selectedEntry->ordinal,
                (int)_menuControlsDirection, (unsigned)_fire, (int)_pl1Direction,
                (unsigned)_pl1Fire, (int)_pl2Direction, (unsigned)_pl2Fire, (unsigned)_twoPlayers,
                (unsigned)_currentKey, _fire ? " -- fire held, not moving" : "");
#endif
    if (_fire != 0)
        return;

    dir = _menuControlsDirection;
    if (dir < 0)
        return;

    {
        uint16_t dirIdx = (uint16_t)dir & 6;
        uint16_t fieldOff = _nextEntryDirectionOffsets[dirIdx >> 1];
        uint8_t *navBase = (uint8_t *)selectedEntry;
        int8_t navOrd;

        navOrd = *((int8_t *)(navBase + 8 + fieldOff));
#ifdef SWOS_SDL_BUILD
        if (s_navLog)
            fprintf(stderr, "[menu-nav]   #%u dir %u -> %d%s\n", (unsigned)selectedEntry->ordinal,
                    (unsigned)dirIdx, (int)navOrd, navOrd == -1 ? " (no link: stays)" : "");
#endif
        if (navOrd == -1)
            return;

        for (;;) {
            MenuEntry *cand = CalcMenuEntryAddress((uint16_t)(uint8_t)navOrd);

#ifdef SWOS_SDL_BUILD
            if (s_navLog)
                fprintf(stderr, "[menu-nav]   #%d%s%s\n", (int)navOrd,
                        cand->isInvisible ? " invisible" : "", cand->isDisabled ? " disabled" : "");
#endif
            int canFocus = !cand->isDisabled;
#ifdef SWOS_SDL_BUILD
            if (cand->isDisabled && !cand->isInvisible) {
                const int head = PlayerProfile_HeadForRow(cand->ordinal);
                if (head >= 0) {
                    if (dirIdx == 2 && PlayerProfile_IsHead(selectedEntry))
                        canFocus = 1; /* Read-only shirt number. */
                    else {
                        cand = CalcMenuEntryAddress(head);
                        canFocus = !cand->isInvisible;
                    }
                }
            }
#endif
            if (canFocus && cand->isInvisible == 0
#ifdef SWOS_NATIVE_PORTRAIT
                && (!Platform_PortraitMenuActive() || PortraitOverrides_EntryVisible(cand->ordinal))
#endif
            ) {
                menu->selectedEntry = cand;
#ifdef SWOS_SDL_BUILD
                if (s_navLog)
                    fprintf(stderr, "[menu-nav]   moved to #%u\n", (unsigned)cand->ordinal);
#endif
                if (selectedEntry->background == NO_BACKGROUND)
                    DrawMenu();
                else
                    CallDrawMenuItem(selectedEntry);
                return;
            }

            {
                int8_t dirField = *((int8_t *)((uint8_t *)cand + 12 + fieldOff));
                if (dirField == -1) {
                    navOrd = *((int8_t *)((uint8_t *)cand + 8 + fieldOff));
#ifdef SWOS_SDL_BUILD
                    if (s_navLog && navOrd == -1)
                        fprintf(stderr, "[menu-nav]   dead end: stays on #%u\n",
                                (unsigned)selectedEntry->ordinal);
#endif
                    if (navOrd == -1)
                        return;
                    continue;
                }
                navOrd = *((int8_t *)((uint8_t *)cand + 16 + fieldOff));
                fieldOff = (uint16_t)(uint8_t)dirField;
            }
        }
    }
}

/* ================================================================
 * ActivateMenu
 * ================================================================ */
__attribute__((used, externally_visible, noinline))
void ActivateMenu(uint8_t *packedMenu)
{
    Menu *menu;
    uintptr_t selEntryVal;
    MenuVoidFn onInitPtr;

    _currentMenuPtr = (uintptr_t)packedMenu;
    s_seasonUpdateHoldCounter = 0;

    UnpackMenu(packedMenu, _currentMenu);
#ifdef SWOS_NATIVE_PORTRAIT
    s_beforeAutomaticCount = 0;
#ifdef _WIN32
    if (Platform_PortraitMenuPreferred())
#endif
    {
        PortraitOverrides_SnapshotOriginal();
        PortraitOverrides_Load(packedMenu);
    }
#endif

    menu = (Menu *)_currentMenu;
    /* The unpacker may write either an ordinal (0..65535) or a real
     * pointer into this slot; resolve ordinals via CalcMenuEntryAddress
     * before any consumer reads it as a MenuEntry *. */
    selEntryVal = (uintptr_t)menu->selectedEntry;

    if (selEntryVal <= 0xFFFF) {
        menu->selectedEntry = CalcMenuEntryAddress((uint16_t)selEntryVal);
    }

#ifdef SWOS_NATIVE_PORTRAIT
    if (!menu_portrait_layout())
        Platform_SetMenuPresentation(_currentMenuPtr, 0, 0);
#endif
#ifdef SWOS_NATIVE_PORTRAIT
    if (PortraitPreview_IsFixture()) {
        PortraitPreview_Prepare(menu->numEntries);
        DrawMenu();
        return;
    }
#endif
    onInitPtr = menu->onInit;
    HLOG("ActivateMenu onInit=%p\n", (void *)onInitPtr);
    if (onInitPtr != 0) {
#ifdef SWOS_NATIVE_PORTRAIT
        const uintptr_t preparing = s_preparingPortraitMenu;
        if (Platform_PortraitMenuPreferred())
            s_preparingPortraitMenu = _currentMenuPtr;
#endif
        CallMenuCallback((void *)onInitPtr);
#ifdef SWOS_NATIVE_PORTRAIT
        s_preparingPortraitMenu = preparing;
#endif
    }
    if (_exitMenu != 0)
        return;

    DrawMenu();
}

/* ================================================================
 * ShowMenu
 * ================================================================ */
static int show_menu(uint8_t *packedMenu, int preserveParent, void (*work)(void))
{
    /* If a quit was already requested, skip rendering this menu entirely
     * and propagate exitMenu = 1 to any outer ShowMenu still on the
     * stack. Without this, a click on the SDL window's X (or any path
     * that sets _quitToDos) only exits the innermost menu — the outer
     * loop then re-enters its own MenuProc and the user sees every
     * pending menu in the nested chain flash by one at a time before
     * the program actually exits. The same cascade is also visible on
     * the season-transition path where multiple cup result menus
     * stack up. */
    if (_quitToDos) {
        SWOS_AUTOSKIP_LOG("ShowMenu: SKIPPED packedMenu=%p (%s) — _quitToDos set",
                          packedMenu, swos_autoskip_menu_name(packedMenu));
        _exitMenu = 1;
        return 0;
    }

    Menu *menu = (Menu *)_currentMenu;
    /* volatile as safety: CallMenuCallback saves/restores all regs around asm
       callbacks, but keep volatile in case any callback path is missed. */
    /* Save+restore as MenuEntry * (the new struct field type). */
    MenuEntry * volatile oldSelectedEntry = menu->selectedEntry;
    volatile uintptr_t oldPackedMenu = _currentMenuPtr;

#ifdef SWOS_SDL_BUILD
    const uint32_t savedSize = _menuDataOffset;
    const uint16_t savedFlags = s_menuFlags;
    const uintptr_t savedFreeSpace = _menuFreeSpace;
    uint8_t *saved = preserveParent && oldPackedMenu ? malloc(savedSize) : NULL;
    if (preserveParent && oldPackedMenu && !saved)
        return 0;
    if (saved)
        memcpy(saved, _currentMenu, savedSize);
#ifdef SWOS_NATIVE_PORTRAIT
    const int firstPlayer = s_playerList.first;
#endif
#else
    (void)preserveParent;
#endif

    _menuStatus = 0;
    _exitMenu = 0;

    SWOS_AUTOSKIP_LOG("ShowMenu: ENTER packedMenu=%p (%s)", packedMenu,
                      swos_autoskip_menu_name(packedMenu));
    ActivateMenu(packedMenu);
    SWOS_AUTOSKIP_LOG("ShowMenu: post-Activate exitMenu=%u", (unsigned)_exitMenu);

    if (_exitMenu == 0 && work) {
        work();
    } else if (_exitMenu == 0) {
#ifdef SWOS_DEBUG_AUTOSKIP
        unsigned proc_iters = 0;
#endif
        do {
#ifdef SWOS_SDL_BUILD
            {   /* the window went to a display of another shape: this menu at its width */
                extern int Video_ApplyDisplayChange(void);
                if (Video_ApplyDisplayChange())
                    DrawMenu();
            }
#endif
            MenuProc();
#ifdef SWOS_DEBUG_AUTOSKIP
            proc_iters++;
            if (proc_iters <= 3 || proc_iters == 50 || proc_iters == 200 || proc_iters % 1000 == 0) {
                Menu *m = (Menu *)_currentMenu;
                int ord = swos_autoskip_entry_ordinal((void *)m->selectedEntry, _menuEntries);
                SWOS_AUTOSKIP_LOG("  proc iter=%u exitMenu=%u sel=%d fire=%u shortFire=%u",
                                  proc_iters, (unsigned)_exitMenu, ord,
                                  (unsigned)_fire, (unsigned)_shortFire);
            }
#endif
        } while (_exitMenu == 0);
    }
    SWOS_AUTOSKIP_LOG("ShowMenu: loop exited exitMenu=%u", (unsigned)_exitMenu);

    _menuStatus = 1;
    /* Don't clear exitMenu if quit propagation is in flight — leave it
     * set so the outer ShowMenu's `while (exitMenu == 0)` exits too. */
    if (!_quitToDos)
        _exitMenu = 0;

#ifdef SWOS_SDL_BUILD
    if (saved) {
        memcpy(_currentMenu, saved, savedSize);
        free(saved);
        _currentMenuPtr = oldPackedMenu;
        _menuDataOffset = savedSize;
        _menuFreeSpace = savedFreeSpace;
        s_menuFlags = savedFlags;
#ifdef SWOS_NATIVE_PORTRAIT
        s_playerList.menu = oldPackedMenu;
        s_playerList.first = firstPlayer;
        PortraitOverrides_Load((const uint8_t *)oldPackedMenu);
#endif
        if (!_quitToDos)
            DrawMenu();
        return 1;
    }
#endif
    RestorePreviousMenu(oldSelectedEntry, (uint8_t *)oldPackedMenu);
    return 1;
}

__attribute__((used, externally_visible))
void ShowMenu(uint8_t *packedMenu)
{
    show_menu(packedMenu, 0, NULL);
}

#ifdef SWOS_SDL_BUILD
void ShowMenuPreservingParent(uint8_t *packedMenu)
{
    show_menu(packedMenu, 1, NULL);
}

int ShowMenuWhileWorking(uint8_t *packedMenu, void (*work)(void))
{
    return show_menu(packedMenu, 1, work);
}
#endif

/* ================================================================
 * RestorePreviousMenu
 * ================================================================ */
__attribute__((used, externally_visible))
void RestorePreviousMenu(MenuEntry *oldSelectedEntry, uint8_t *oldPackedMenu)
{
    Menu *menu;
    MenuVoidFn afterDrawPtr;

    _currentMenuPtr = (uintptr_t)oldPackedMenu;

    /* Arcade mode calls ShowMenu (e.g. the stadium menu) without ever entering
     * the front-end menu stack, so there is no previously-active menu to restore
     * to — _currentMenuPtr was 0 on entry. There's nothing to unpack; just return.
     * Normal play always has an active menu here, so oldPackedMenu is never NULL
     * on that path. */
    if (oldPackedMenu == 0) {
#ifdef SWOS_NATIVE_PORTRAIT
        Platform_SetMenuPresentation(0, 0, 0);
#endif
        return;
    }

    UnpackMenu(oldPackedMenu, _currentMenu);
#ifdef SWOS_NATIVE_PORTRAIT
    s_beforeAutomaticCount = 0;
#ifdef _WIN32
    if (Platform_PortraitMenuPreferred())
#endif
    {
        PortraitOverrides_SnapshotOriginal();
        PortraitOverrides_Load(oldPackedMenu);
    }
#endif

    menu = (Menu *)_currentMenu;
    menu->selectedEntry = oldSelectedEntry;

    afterDrawPtr = menu->afterDraw;
    if (afterDrawPtr != 0) {
#ifdef SWOS_NATIVE_PORTRAIT
        const uintptr_t preparing = s_preparingPortraitMenu;
        if (Platform_PortraitMenuPreferred())
            s_preparingPortraitMenu = _currentMenuPtr;
#endif
        CallMenuCallback((void *)afterDrawPtr);
#ifdef SWOS_NATIVE_PORTRAIT
        s_preparingPortraitMenu = preparing;
#endif
    }
}

/* ================================================================
 * BlitMaskedRectAltToFront  (SWOS2.s line 40901)
 *
 * Copies a rectangle from the alt frontbuffer to the main frontbuffer
 * using masked row operations. Just shuffles registers and calls
 * RectRowMaskedApplyScreenOffset.
 *
 * Asm register convention:
 *   in:  d1=x, d2=y, d3=w, d4=h
 *   uses: frontbufferBaseAltPtr (src), frontbufferBasePtr (dst)
 * ================================================================ */
__attribute__((used, externally_visible))
void BlitMaskedRectAltToFront(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    extern volatile uintptr_t _frontbufferBaseAltPtr;
    /* Widescreen: the items were drawn centered (x + _menu_draw_x_offset via the
     * base-shifted primitives), so sync the SAME region between the two buffers.
     * Without this the rect copies the un-offset region and leaves stale/garbage
     * exactly where the centered items are (corrupt menu element). 0 if not widescreen. */
    RectRowMaskedApplyScreenOffset((uint16_t)(x + MENU_DRAW_X_OFFSET_PX), y, w, h,
                                    (uint8_t *)_frontbufferBaseAltPtr, (uint8_t *)_frontbufferBasePtr);
}

/* ================================================================
 * DrawMenuItemsFromList  (SWOS2.s line 41359)
 *
 * Two-pass draw of menu items from a list of ordinals:
 * Pass 1: draw backgrounds for visible entries
 * Pass 2: draw full items
 *
 * Asm register convention:
 *   in:  a0 = pointer to int16_t list terminated by negative value
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemsFromList(const int16_t *list)
{
    const int16_t *iter;
    int16_t ordinal;
    MenuEntry *entry;

    /* Pass 1: draw backgrounds */
    iter = list;
    for (;;) {
        ordinal = *iter++;
        if (ordinal < 0)
            break;
        entry = CalcMenuEntryAddress((uint16_t)ordinal);
        if (entry->isInvisible != 0) {
            DrawMenuBackWithCheck(entry);
        }
    }

    /* Pass 2: draw items */
    iter = list;
    for (;;) {
        ordinal = *iter++;
        if (ordinal < 0)
            break;
        entry = CalcMenuEntryAddress((uint16_t)ordinal);
        DrawMenuItem(entry);
    }
}

/* ================================================================
 * DrawMultipleItems  (SWOS2.s line 41421)
 *
 * Draws multiple consecutive menu entries: first all backgrounds
 * via DrawBackAllItems, then each item via DrawMenuItem.
 *
 * Asm register convention:
 *   in:  d0 = number of items, a5 = first MenuEntry pointer
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry)
{
    int16_t i;
    MenuEntry *entry;

#ifdef SWOS_NATIVE_PORTRAIT
    if (g_portraitMenuTarget && s_paintingPlayer && maxItems && maxItems <= 18 &&
        firstEntry->ordinal < sizeof s_playerList.visible &&
        !s_playerList.visible[firstEntry->ordinal]) {
        const MenuEntry *row = CalcMenuEntryAddress(s_paintingPlayer - 1);
        const int rowColor = !firstEntry->isInvisible &&
            firstEntry->background == ENTRY_FRAME_AND_BACK_COLOR ? firstEntry->bgColor & 15u : 0;
        if (rowColor)
            DrawMenuItemBackground(rowColor, row->x, row->y, row->dwWidth, row->dwHeight);
        for (uint16_t n = 0; n < maxItems; n++) {
            MenuEntry *original = &firstEntry[n];
            if (original->ordinal < sizeof s_playerList.scratch)
                s_playerList.scratch[original->ordinal] = 1;
            if (original->beforeDraw || original->afterDrawCb) {
                DrawMenuItem(original);
                continue;
            }
            MenuEntry cell = *original;
            if (cell.y == row->y) {
                cell.dwHeight = row->dwHeight;
                if (s_playerList.lineup && maxItems == 6 && n >= 2) {
                    /* Line one is reserved for the name. Put position,
                     * rating and value on the second line. */
                    const int half = row->dwHeight / 2;
                    cell.dwHeight = half;
                    if (n == 2) {
                        cell.x = row->x + 24;
                        cell.dwWidth = row->dwWidth - 26;
                    } else {
                        cell.y += half;
                        cell.x = row->x + (n == 3 ? 25 : n == 4 ? 43 : 122);
                        cell.dwWidth = n == 3 ? 16 : n == 4 ? 22 : 43;
                    }
                }
            }
            if (rowColor && cell.background == ENTRY_FRAME_AND_BACK_COLOR &&
                cell.bgColor == rowColor)
                cell.background = NO_BACKGROUND;
            if (cell.content == ENTRY_STRING && cell.fg && !(cell.stringFlags & STR_FLAGS_MASK) &&
                _charTables[1] && !cell.isInvisible) {
                int width = cell.dwWidth;
                if (!width && (cell.stringFlags & 0x8000u)) {
                    int edge = row->x + row->dwWidth;
                    for (uint16_t j = 0; j < maxItems; ++j) {
                        const MenuEntry *other = &firstEntry[j];
                        if (!other->isInvisible && other->y == original->y &&
                            other->x > cell.x && other->x < edge && other->content != 0)
                            edge = other->x;
                    }
                    width = edge - cell.x;
                }
                const uint8_t *font = _charTables[1];
                if (width > 6 && cell.dwHeight >= *(const uint16_t *)(font + CHARTABLE_CHARHEIGHT) &&
                    GetTextWidth((uint8_t *)cell.fg, _charTables[1]) <= width - 6)
                    cell.stringFlags |= 0x10u;
            }
            DrawMenuItem(&cell);
        }
        return;
    }
#endif
    DrawBackAllItems(maxItems, firstEntry);

    entry = firstEntry;
    for (i = (int16_t)maxItems - 1; i >= 0; i--) {
        DrawMenuItem(entry);
        entry = (MenuEntry *)((uint8_t *)entry + MENUENTRY_STRIDE);
    }
}

/* ================================================================
 * DrawMenuItemsWaitForVSync  (SWOS2.s line 41347)
 *
 * Double-buffered list draw: draw items, vsync, draw again, vsync.
 *
 * Asm register convention:
 *   in:  a0 = pointer to int16_t list terminated by negative value
 * ================================================================ */
__attribute__((used, externally_visible))
void DrawMenuItemsWaitForVSync(const int16_t *list)
{
#ifdef SWOS_NATIVE_PORTRAIT
    if (portrait_redraw_partial())
        return;
#endif
#ifdef SWOS_SDL_BUILD
    /* See CallDrawMenuItem comment — collapse the Amiga double-flush
     * to single vsync + memcpy sync on SDL so we present once instead
     * of twice per partial redraw. */
    DrawMenuItemsFromList(list);
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#else
    DrawMenuItemsFromList(list);
    WaitForVSync();
    DrawMenuItemsFromList(list);
    WaitForVSync();
#endif
}

/* ================================================================
 * CallDrawMultipleItems  (SWOS2.s line 41408)
 *
 * Double-buffered multi-item draw: draw, vsync, draw, vsync.
 *
 * Asm register convention:
 *   in:  d0 = number of items, a5 = first MenuEntry pointer
 * ================================================================ */
__attribute__((used, externally_visible))
void CallDrawMultipleItems(uint16_t maxItems, MenuEntry *firstEntry)
{
#ifdef SWOS_NATIVE_PORTRAIT
    if (portrait_redraw_partial())
        return;
#endif
#ifdef SWOS_SDL_BUILD
    /* See CallDrawMenuItem comment — collapse double-flush. */
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
    BlitterCopyOverlayToScreen();
#else
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
#endif
}

/* ================================================================
 * CallDrawMultipleItemsRect  (SWOS2.s line 41389)
 *
 * Draws multiple items, waits for vsync, then blits a masked
 * rectangle from alt buffer to front buffer using the entry's
 * bounding box, then waits for vsync again.
 *
 * Note: d0 (maxItems) is implicitly passed from the caller.
 *
 * Asm register convention:
 *   in:  d0 = number of items (implicit), a5 = first MenuEntry ptr
 * ================================================================ */
__attribute__((used, externally_visible))
void CallDrawMultipleItemsRect(uint16_t maxItems, MenuEntry *firstEntry)
{
#ifdef SWOS_NATIVE_PORTRAIT
    if (portrait_redraw_partial())
        return;
#endif
    DrawMultipleItems(maxItems, firstEntry);
    WaitForVSync();
    BlitMaskedRectAltToFront(firstEntry->x, firstEntry->y, firstEntry->dwWidth, firstEntry->dwHeight);
    WaitForVSync();
}
