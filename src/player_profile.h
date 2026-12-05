#ifndef SWOS_PLAYER_PROFILE_H
#define SWOS_PLAYER_PROFILE_H

#include "game_types.h"
#include "mjson.h"
#include "menu_system.h"
#include "modern_roster.h"

void PlayerHistory_Reset(void);
int PlayerHistory_Healthy(void);
int PlayerHistory_KnowsPlayer(const char *id);
void PlayerHistory_Write(mjson_print_fn_t emit, void *context);
int PlayerHistory_Load(const char *json, int length);
void PlayerHistory_ClassicMove(unsigned id, unsigned from, unsigned to, const PlayerFile *player,
                               int resetsGoals);
void PlayerHistory_ClassicMoveNamed(unsigned id, unsigned from, const char *fromName,
                                   unsigned to, const char *toName, const PlayerFile *player,
                                   int resetsGoals);
void PlayerHistory_ModernFee(const char *player, const char *club, unsigned fee);
void PlayerHistory_ModernMove(const ModernRosterPlayer *player, const ModernRoster *from,
                              const ModernRoster *to);
void PlayerHistory_ArchiveClassic(const TeamFileEx *team, unsigned slot);
void PlayerHistory_ArchiveModern(const ModernRoster *club, const ModernRosterPlayer *player,
                                 unsigned season, int retired);
void PlayerHistory_RetireClassic(unsigned id, unsigned club, const PlayerFile *player);

void PlayerHistory_FixtureBegin(const TeamFileEx *home, const TeamFileEx *away);
void PlayerHistory_FixtureGoalColumn(unsigned column);
void PlayerHistory_FixtureEnd(int played);
void PlayerHistory_Participant(const TeamFileEx *team, unsigned slot, unsigned goals);
void PlayerHistory_PlayedSlot(unsigned side, unsigned slot, unsigned goals);

enum { PLAYER_PROFILE_HEADS = 32 };
void PlayerProfile_WorldSquad(int enter);
void PlayerProfile_RosterRow(const ModernRoster *roster, unsigned slot, const MenuEntry *sprite,
                             const MenuEntry *row);
int PlayerProfile_Menu(const Menu *menu);
int PlayerProfile_HeadForRow(unsigned row);
int PlayerProfile_IsHead(const MenuEntry *entry);
void PlayerProfile_BeginDraw(void);
void PlayerProfile_FinishDraw(void);
void PlayerProfile_Row(const TeamFileEx *team, unsigned slot, const MenuEntry *sprite,
                       const MenuEntry *row);
void PlayerProfile_Face(unsigned entry, unsigned icon, int x, int y, int width, int height);
unsigned PlayerProfile_CycleReserve(unsigned current, unsigned count, int direction);

#endif
