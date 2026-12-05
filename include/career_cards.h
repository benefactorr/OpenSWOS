#pragma once
#include "game_types.h"

/* Match-scoped discipline. The on-disk rows contain only bytes. */
#define CAREER_CARD_ROWS 4096
#define CAREER_CARD_ROW_SIZE 12
extern uint8_t _careerCompetitionCards[CAREER_CARD_ROWS][CAREER_CARD_ROW_SIZE];
void CareerCards_Reset(void);
void CareerCards_Begin(uint8_t competition, const TeamFileEx *home, const TeamFileEx *away);
void CareerCards_End(int played);
int CareerCards_Active(void);
unsigned CareerCards_Ban(uint16_t team, const PlayerFile *player);
unsigned CareerCards_Caution(uint16_t team, const PlayerFile *player);
void CareerCards_Record(uint16_t team, const PlayerFile *player, unsigned games);
uint16_t Career_PlayerUnavailableForTeam(uint16_t team, const PlayerFile *player, int16_t mode);

