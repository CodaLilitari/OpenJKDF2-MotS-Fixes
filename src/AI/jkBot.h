#ifndef _JKBOT_H
#define _JKBOT_H
#include "types.h"
/* One ordinary local player per process: synthesize input only. */
int jkBot_IsEnabled(void);
void jkBot_Configure(const char *name, const char *skin);
void jkBot_OnJoined(void);
void jkBot_Tick(flex_t dt);
flex_t jkBot_GetAxis(int functionId);
flex_t jkBot_GetRawAxis(int functionId);
int jkBot_GetKey(int functionId, int *presses);
typedef struct jkBotHearing {
    int kind;
    rdVector3 position;
    flex_t age, strength, uncertainty;
} jkBotHearing;
enum { JKBOT_SOUND_RAW = -1, JKBOT_SOUND_MUZZLE = -2 };
void jkBot_ObserveSound(SithThing *emitter, SithSector *sector, const rdVector3 *position,
    const sithSound *sound, flex_t volume, flex_t minRadius, flex_t maxRadius, int flags, int soundClass);
void jkBot_AdjustSound(const sithPlayingSound *channel, flex_t volume, flex_t fadeSeconds);
void jkBot_StopSound(const SithThing *emitter, const sithSound *sound);
int jkBot_GetHearing(jkBotHearing *out);
/* Observe existing ordinary gameplay events; never alter the event. */
void jkBotCompanion_SetTransport(int (*emit)(const uint8_t *,size_t));
int jkBotCompanion_Receive(const uint8_t *data,size_t size);
void jkBot_ObserveItemTouch(SithThing *player, const SithThing *item);
void jkBot_ObserveChat(int destination,int slot,uint32_t sender,const char *text);
void jkBot_ObserveDamage(SithThing *victim, SithThing *source, flex_t damage);
void jkBot_ObserveSkill(SithThing *victim, SithThing *source, int bin);
void jkBot_ObserveProjectile(SithThing *shooter, const SithThing *projectile, const rdVector3 *direction);
void jkBot_ObserveWeapon(SithThing *player, const rdModel3 *model);
#endif
