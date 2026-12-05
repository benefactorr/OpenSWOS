#ifndef MANAGER_CAREER_H
#define MANAGER_CAREER_H

#include <stdint.h>
#include "game_types.h"

enum { MANAGER_DEFAULT_AGE = 35, MANAGER_MIN_AGE = 18, MANAGER_MAX_START_AGE = 80 };
enum { MANAGER_PREMIER_CUP = 1, MANAGER_SECONDARY_CUP = 2, MANAGER_THIRD_CUP = 4 };

extern unsigned ManagerSetupAge;
extern uint16_t ManagerStartingAge, ManagerReputation, ManagerSeasonDone;
extern uint16_t ManagerAppointmentDate, ManagerAnnualPoints, ManagerAnnualExtras;
extern uint32_t ManagerAge;

void ManagerCareer_New(unsigned age);
void ManagerCareer_BeginSeason(void);
void ManagerCareer_Complete(const SeasonInformations *record);
void ManagerCareer_Rollover(const SeasonInformations *record, int qualified);
void ManagerCareer_Migrate(void);
unsigned ManagerCareer_Stars(void);
unsigned ManagerCareer_AnnualGain(unsigned points);

#endif
