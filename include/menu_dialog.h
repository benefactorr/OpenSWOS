/*
 * menu_dialog.h -- a dialog drawn by the game: a title, text and up to four buttons, on the menus'
 * backdrop with the menus' own font and buttons (src/menu_dialog.c,
 * bin/data_json/menus/openswos/menuDialog.json). SDL builds. In place of the OS's message boxes
 * wherever the menus are up: the game data's and the world's notices at start-up
 * (src/assets_check.c), OPTIONS' notes; a mod's through ModApi_ShowDialog.
 */
#ifndef MENU_DIALOG_H
#define MENU_DIALOG_H

#include <stdint.h>

enum { MENU_DIALOG_MAX_BUTTONS = 4, MENU_DIALOG_MAX_CLUB_ROWS = 48 };

uint8_t *MenuDialog_ProfileMenu(void);
void MenuDialog_ProfileFixture(void);
struct MenuEntry;
void MenuDialog_ProfileText(struct MenuEntry *entry);
typedef struct MenuDialog_PlayerDetails {
    const char *name, *age, *nationality, *position, *club, *value;
    unsigned face;
    const unsigned *ratings;
    const char *totalRating;
} MenuDialog_PlayerDetails;

typedef struct MenuDialog_ClubRow {
    char season[24], club[18], apps[12], goals[12];
} MenuDialog_ClubRow;
unsigned MenuDialog_ProfileRowsPerPage(int firstPage);
int MenuDialog_ShowPlayerProfile(const MenuDialog_PlayerDetails *player, unsigned seasonGoals,
                                 const MenuDialog_ClubRow *rows, unsigned rowCount,
                                 const MenuDialog_ClubRow *total, unsigned page, unsigned pages);
uint8_t *MenuDialog_SeasonMenu(void);
void MenuDialog_SeasonFixture(void);
void MenuDialog_RunSeasonTransition(void (*work)(void));
void MenuDialog_SeasonStage(const char *stage);
void MenuDialog_SeasonPulse(void);

/* Shows the dialog until a button is chosen: its index (0..count-1), or -1 for ESC.
 * `text`: any case (shown in capitals: the menu font has no small letters), wrapped to the
 * screen; '|' or '\n' starts a new paragraph. Buttons stack at the bottom, in order; the
 * cursor starts on `defaultButton`. */
int32_t MenuDialog_Show(const char *title, const char *text, const char *const *buttons, int32_t count,
                        int32_t defaultButton);

#endif /* MENU_DIALOG_H */
