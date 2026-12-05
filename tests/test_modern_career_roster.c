#include "modern_career_roster.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static void build(ModernRoster *r,unsigned team,unsigned n) {
    TeamFile h={0};unsigned i;char club[37];
    snprintf(club,sizeof club,"%08x-0000-4000-8000-000000000000",team);
    h.countryNumber=1;h.teamOrdinal=(uint8_t)team;
    ModernRoster_Init(r,club,&h);
    for(i=0;i<n;i++) {
        ModernRosterPlayer p={0};unsigned role;
        snprintf(p.id,sizeof p.id,"%08x-0000-4000-8000-%012x",team,i+1);
        role=(i==0||i==24)?0:(i%7)+1;
        p.swos.positionAndFace=(uint8_t)(role<<5);
        p.swos.price=(int8_t)(i%40);
        snprintf(p.swos.playerName, sizeof p.swos.playerName, "PLAYER %u", i);
        p.age=(uint8_t)(17+i%18);
        p.is_reserve=(i>=16);
        assert(ModernRoster_Add(r,&p));
    }
}
static int starts(const size_t slots[16], size_t player)
{
    for (size_t i = 0; i < 11; ++i)
        if (slots[i] == player) return 1;
    return 0;
}

static void check_ai_selection(ModernRoster *seller, ModernRoster *buyer, ModernWorld *world)
{
    size_t slots[16];
    ModernRosterPlayer *signing = &seller->players[23];  /* A reserve centre back. */
    char id[MODERN_ID_LEN];
    memcpy(id, signing->id, sizeof id);
    signing->swos.price = 1;
    for (size_t i = 0; i < buyer->count; ++i)
        if (buyer->players[i].swos.positionAndFace >> PF_POSITION_SHIFT == 3)
            buyer->players[i].swos.price = 49;
    signing->swos.velocityHeading = 0x77;
    signing->swos.tacklingControl = 0x77;
    signing->swos.speedFinishing = 0x77;
    assert(ModernCareer_Transfer(world, id, seller->club_id, buyer->club_id));

    size_t arrival = buyer->count - 1;
    assert(ModernCareer_SelectAI16(buyer, slots));
    assert(starts(slots, arrival));
    assert(slots[2] == arrival || slots[3] == arrival);
    buyer->players[arrival].swos.cardsInjuries = 0x10;
    assert(ModernCareer_SelectAI16(buyer, slots));
    assert(!starts(slots, arrival));
    buyer->players[arrival].swos.cardsInjuries = 0x02;
    assert(ModernCareer_SelectAI16(buyer, slots));
    assert(!starts(slots, arrival));
    buyer->players[arrival].swos.cardsInjuries = 0;
    assert(ModernCareer_SelectAI16(buyer, slots));
    assert(starts(slots, arrival));
    assert(ModernCareer_Transfer(world, id, buyer->club_id, seller->club_id));
}

static void check_departing_squad(ModernRoster *roster)
{
    ModernRosterPlayer *player = &roster->players[17];
    player->swos.form = (int8_t)PLAYER_FORM_TRIALIST;
    player->swos.positionAndFace |= PF_LOAN | PF_TRIALIST | PF_INFORM;
    player->swos.passing = 7;
    player->swos.leagueGoals = 3;
    ModernRosterPlayer expected = *player;
    expected.swos.price = 7;
    expected.swos.form = 0;
    expected.swos.positionAndFace &= PF_POSITION_MASK | PF_FACE_MASK;
    ModernCareer_NormalizeDepartingSquad(roster);
    ModernCareer_NormalizeDepartingSquad(roster);
    assert(!memcmp(player, &expected, sizeof expected));
}

static void check_classic_selection(void)
{
    static const uint8_t roles[16] = {0, 1, 3, 3, 2, 4, 6, 6, 5, 7, 7, 0, 3, 6, 7, 2};
    TeamFileEx club = {0};
    for (size_t i = 0; i < 16; ++i) {
        club.team.playerNumbers[i] = (uint8_t)i;
        snprintf(club.players[i].playerName, sizeof club.players[i].playerName, "PLAYER %u", (unsigned)i);
        club.players[i].positionAndFace = roles[i] << PF_POSITION_SHIFT;
        club.players[i].price = 10;
    }
    club.players[12].price = 45;
    club.players[12].positionAndFace |= PF_TRIALIST;  /* Classic sale with normal form. */
    club.players[13].price = 49;
    club.players[13].cardsInjuries = 0x08;
    PlayerFile physical[16];
    memcpy(physical, club.players, sizeof physical);
    ClassicCareer_SelectAI(&club);
    assert(club.team.playerNumbers[2] == 12);
    for (size_t i = 0; i < 11; ++i)
        assert(club.team.playerNumbers[i] != 13);
    assert(!memcmp(physical, club.players, sizeof physical));
}

int main(int argc,char **argv) {
    ModernWorld w={0},restored={0};ModernMatchSelection mapping={0};
    TeamFileEx match={0};size_t slots[16],i;char first[37];
    assert(argc==2);
    check_classic_selection();
    w.clubs=calloc(2,sizeof *w.clubs);assert(w.clubs);w.count=2;
    build(&w.clubs[0],1,31);build(&w.clubs[1],2,25);
    assert(ModernCareer_ValidateWorld(&w));
    check_ai_selection(&w.clubs[0], &w.clubs[1], &w);
    check_departing_squad(&w.clubs[0]);
    assert(ModernCareer_Select16(&w.clubs[0],slots));
    assert(ModernCareer_BeginMatch(&w.clubs[0],slots,&match,&mapping));
    strcpy(first,mapping.player_ids[0]);
    assert(((unsigned)match.players[0].positionAndFace>>5)==0);
    match.players[0].form=42;
    assert(ModernCareer_CommitMatch(&w.clubs[0],&match,&mapping));
    for(i=0;i<w.clubs[0].count;i++)if(!strcmp(first,w.clubs[0].players[i].id))
        assert(w.clubs[0].players[i].swos.form==42);
    /* A bad mapping never partially mutates a roster. */
    strcpy(mapping.player_ids[1],"99999999-0000-4000-8000-000000000000");
    match.players[0].form=12;
    assert(!ModernCareer_CommitMatch(&w.clubs[0],&match,&mapping));
    for(i=0;i<w.clubs[0].count;i++)if(!strcmp(first,w.clubs[0].players[i].id))
        assert(w.clubs[0].players[i].swos.form==42);
    /* Different team transfer, no player destroyed or cloned. */
    assert(ModernCareer_Transfer(&w,first,w.clubs[0].club_id,w.clubs[1].club_id));
    assert(w.clubs[0].count==30 && w.clubs[1].count==26);
    assert(!ModernCareer_Transfer(&w,first,w.clubs[0].club_id,w.clubs[1].club_id));
    assert(ModernCareer_ValidateWorld(&w));
    assert(ModernCareer_SaveSnapshot(&w,argv[1]));
    assert(!ModernCareer_SaveSnapshot(&w,argv[1]));
    assert(ModernWorld_Load(&restored,argv[1]));
    assert(restored.clubs[0].count==30 && restored.clubs[1].count==26);
    assert(ModernCareer_ValidateWorld(&restored));
    ModernWorld_Free(&restored);ModernWorld_Free(&w);
    puts("native modern career roster cycle: PASS");return 0;
}
