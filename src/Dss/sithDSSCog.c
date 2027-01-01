#include "sithDSSCog.h"

#include "Cog/sithCog.h"
#include "Cog/sithCogExec.h"
#include "Dss/sithMulti.h"
#include "Gameplay/jkCoopActor.h"
#include "Gameplay/jkCoopVerbs.h"
#include "Gameplay/sithPlayer.h"
#include "World/sithThing.h"
#include "Devices/sithComm.h"
#include "Main/Main.h"
#ifdef PLATFORM_JKZONE
#include "Platform/Networking/JKZone/jkzone_netcode.h"
#endif

int sithDSSCog_SendMessage(sithCog *a1, int a2, int a3, int a4, int a5, int a6, int a7, flex32_t param0, flex32_t param1, flex32_t param2, flex32_t param3, int a11)
{
    int v12; // edi
    SithThing *v13; // eax
    SithThing *v14; // eax
    
    NETMSG_START;

    NETMSG_PUSHS32(a7);
    v12 = 1;
    NETMSG_PUSHS16(a1 ? a1->idx : -1);
    NETMSG_PUSHU8(a3);
    NETMSG_PUSHU8(a5);

    if ( a3 == 3 && (v13 = sithThing_GetThingByIndex(a4)) != 0 ) {
        NETMSG_PUSHS32(v13->guid);
    }
    else {
        NETMSG_PUSHS32(a4);
    }

    if ( a5 == 3 && (v14 = sithThing_GetThingByIndex(a6)) != 0 ) {
        NETMSG_PUSHS32(v14->guid);
    }
    else {
        NETMSG_PUSHS32(a6);
    }

    NETMSG_PUSHS16(a2 & 0xFF);
    
    NETMSG_PUSHF32(param0);
    NETMSG_PUSHF32(param1);
    NETMSG_PUSHF32(param2);
    NETMSG_PUSHF32(param3);

    //printf("%x %x %x %x %x %x %x, %f %f %f %f\n", a7, a1->idx, a3, a5, a, b, a2, param0, param1, param2, param3);

#ifdef PLATFORM_JKZONE
    // Added: JK Zone's Hit what you see: a targeted Force power (SkillTarget)
    // on a player this game draws from their timed updates goes with the
    // moment it drew them at, and where, which their game checks
    // (stdComm_JKZone_ForceTakes). From tristamus' jkdf2mp browser build
    // (0BSD).
    if ( (a2 & 0xFF) == SITH_MESSAGE_SKILL && a3 == SENDERTYPE_THING && a5 == SENDERTYPE_THING )
    {
        uint8_t aForce[STDCOMM_JKZONE_FORCE_BYTES];
        int forceLen = stdComm_JKZone_ForceMoment(sithThing_GetThingByIndex(a4), aForce);
        for (int i = 0; i < forceLen; i++)
            NETMSG_PUSHU8(aForce[i]);
    }
#endif
    
    NETMSG_END(DSS_SENDTRIGGER);

    if ( a2 == SITH_MESSAGE_TOUCHED )
        v12 = 0;
    return sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, a11, 1, v12);
}

int sithDSSCog_ProcessMessage(SithMessage *in_netMsg)
{
    int senderType; // edi
    int senderIdx; // ebx
    int sourceIndex; // ebp
    SithThing *v6; // eax
    SithThing *v7; // eax
    int msgid; // eax
    SithThing *v12; // eax
    flex32_t param3; // [esp+10h] [ebp-1Ch]
    flex32_t param2; // [esp+14h] [ebp-18h]
    flex32_t param1; // [esp+18h] [ebp-14h]
    flex32_t param0; // [esp+1Ch] [ebp-10h]
    sithCog *cog; // [esp+20h] [ebp-Ch]
    int linkId; // [esp+28h] [ebp-4h]
    int sourceType; // [esp+30h] [ebp+4h]
    
    NETMSG_IN_START(in_netMsg);

    linkId = NETMSG_POPS32();
    cog = sithCog_GetCogByIndex(NETMSG_POPS16());
    senderType = NETMSG_POPU8();
    sourceType = NETMSG_POPU8();
    senderIdx = NETMSG_POPS32();
    sourceIndex = NETMSG_POPS32();
    if ( senderType == SENDERTYPE_THING )
    {
        v6 = sithThing_GetGuidThing(senderIdx);
        if ( v6 )
            senderIdx = v6->idx;
    }
    if ( sourceType == SENDERTYPE_THING )
    {
        v7 = sithThing_GetGuidThing(sourceIndex);
        if ( v7 )
            sourceIndex = v7->idx;
    }
    msgid = NETMSG_POPS16() & 0xFF;
    param0 = NETMSG_POPF32();
    param1 = NETMSG_POPF32();
    param2 = NETMSG_POPF32();
    param3 = NETMSG_POPF32();
    //printf("%x %x %x %x %x %x %x, %f %f %f %f\n", linkId, cog->idx, senderType, sourceType, senderIdx, sourceIndex, msgid, param0, param1, param2, param3);
    if ( !cog )
    {
        if ( msgid == SITH_MESSAGE_TRIGGER && jkCoopVerbs_TakeTrigger(senderType, senderIdx, sourceType, sourceIndex, param0, param1, param2, param3) )
            return 1;
        jkCoopActor_SetSender((int)sithPlayer_GetPlayerNum(in_netMsg->netMsg.idx));
        sithCog_BroadcastMessageEx(msgid, senderType, senderIdx, sourceType, sourceIndex, param0, param1, param2, param3);
        jkCoopActor_SetSender(-1);
        return 1;
    }
    if ( senderType == SENDERTYPE_THING )
    {
        v12 = sithThing_GetThingByIndex(senderIdx);
        if ( !v12 || (v12->flags & SITH_TF_CAPTURED) == 0 )
            return 1;

        // Added: in a campaign, a script can take away the very thing it was
        // touched for, like 8t88's head at the end of Mission 11. Another player
        // goes on touching it until their game hears of that, and each touch
        // would run the script once more.
        if ( msgid == SITH_MESSAGE_TOUCHED && sithMulti_IsCoop() && (v12->flags & SITH_TF_DESTROYED) != 0 )
            return 1;
    }
    jkCoopActor_SetSender((int)sithPlayer_GetPlayerNum(in_netMsg->netMsg.idx));
#ifdef PLATFORM_JKZONE
    // Added: JK Zone's Hit what you see: a targeted Force power on this
    // game's player that came with the moment the attacker's game drew them
    // at, and where, plays only if they were there then. From tristamus'
    // jkdf2mp browser build (0BSD).
    if ( msgid == SITH_MESSAGE_SKILL && senderType == SENDERTYPE_THING && sourceType == SENDERTYPE_THING
         && NETMSG_IN_LEFT(in_netMsg) >= STDCOMM_JKZONE_FORCE_BYTES )
    {
        uint8_t aForce[STDCOMM_JKZONE_FORCE_BYTES];
        for (int i = 0; i < STDCOMM_JKZONE_FORCE_BYTES; i++)
            aForce[i] = NETMSG_POPU8();
        if ( !stdComm_JKZone_ForceTakes(v12, sithThing_GetThingByIndex(sourceIndex), aForce) )
            return 1;
    }
#endif
    sithCog_SendMessageEx(cog, msgid, senderType, senderIdx, sourceType, sourceIndex, linkId, param0, param1, param2, param3);
#ifdef PLATFORM_JKZONE
    stdComm_JKZone_ForceDone();
#endif
    jkCoopActor_SetSender(-1);
    return 1;
}

int sithDSSCog_SyncCogState(sithCog *cog, int sendto_id, int mpFlags)
{
    SithCogSymbolTable *v13; // ebp
    
    NETMSG_START;

    NETMSG_PUSHS32(cog->idx);
    NETMSG_PUSHS32(cog->script_running);
    NETMSG_PUSHS32(cog->flags);
    if (cog->script_running)
    {
        NETMSG_PUSHS32(cog->msecTimerTimeout);
        NETMSG_PUSHS32(cog->execPos);
        NETMSG_PUSHS32(cog->senderId);
        NETMSG_PUSHS32(cog->senderRef);
        NETMSG_PUSHS32(cog->senderType);
        NETMSG_PUSHS32(cog->sourceIdx);
        NETMSG_PUSHS32(cog->sourceType);
    }
    if ( (cog->flags & SITH_COG_PULSE_SET) != 0 )
    {
        NETMSG_PUSHS32(cog->msecPulseInterval);
        NETMSG_PUSHS32(cog->msecNextPulseTime);
    }
    if ( (cog->flags & SITH_COG_TIMER_SET) != 0 )
        NETMSG_PUSHS32(cog->field_20);
    v13 = cog->pSymbolTable;
    if ( v13->numUsedSymbols )
    {
        for (int i = 0; i < v13->numUsedSymbols; i++)
        {
            NETMSG_PUSHU8(v13->aSymbols[i].val.type & 0xFF);
        }

        // TODO: figure out how to handle this in 64-bit
        for (int i = 0; i < v13->numUsedSymbols; i++)
        {
            SithCogSymbol* sym = &v13->aSymbols[i];
            if (sym->val.type == SITHCOG_VALUE_FLOAT)
            {
                NETMSG_PUSHS32((uint32_t)sym->val.data[0]);
            }
            else if ( sym->val.type == SITHCOG_VALUE_VECTOR )
            {
#ifndef COG_COMPRESS_VAR_SIZE
                NETMSG_PUSHF32(sym->val.dataAsFloat[0]);
                NETMSG_PUSHF32(sym->val.dataAsFloat[1]);
                NETMSG_PUSHF32(sym->val.dataAsFloat[2]);
#else
                if (sym->val.dataAsPtrs[0]){
                    cog_flex_t* ptr = (cog_flex_t*)sym->val.dataAsPtrs[0];
                    NETMSG_PUSHF32(ptr[0]);
                    NETMSG_PUSHF32(ptr[1]);
                    NETMSG_PUSHF32(ptr[2]);
                }
                else {
                    NETMSG_PUSHF32(0.0f);
                    NETMSG_PUSHF32(0.0f);
                    NETMSG_PUSHF32(0.0f);
                }
#endif
            }
            else if (Main_bMotsCompat && sym->val.type == SITHCOG_VALUE_STRING)
            {

            }
            else
            {
                NETMSG_PUSHS32((uint32_t)sym->val.data[0]); // TODO ??? this is a pointer?
            }
        }
    }

    NETMSG_END(DSS_SYNCCOG);
    return sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sendto_id, mpFlags, 1);
}

int sithDSSCog_ProcessCogState(SithMessage *msg)
{
    sithCog *cog; // eax
    SithCogSymbolTable *v13; // ebp
    
    NETMSG_IN_START(msg);

    cog = sithCog_GetCogByIndex(NETMSG_POPS32());
    if (!cog)
        return 0;

    cog->script_running = NETMSG_POPS32();
    cog->flags = NETMSG_POPS32();
    if (cog->script_running)
    {
        cog->msecTimerTimeout = NETMSG_POPS32();
        cog->execPos = NETMSG_POPS32();
        cog->senderId = NETMSG_POPS32();
        cog->senderRef = NETMSG_POPS32();
        cog->senderType = NETMSG_POPS32();
        cog->sourceIdx = NETMSG_POPS32();
        cog->sourceType = NETMSG_POPS32();

        // Added: the save records the sender and source but not the trigger.
        // Startup has neither. A sleeping level script with a sender must
        // not inherit startup from the freshly opened map, or a cutscene
        // can suppress its next door movement on the guest (MotS Palace).
        if (sithMulti_IsCoop() && sithNet_isServer && cog->trigId == SITH_MESSAGE_STARTUP
            && (cog->senderType || cog->sourceType) && !(cog->flags & (SITH_COG_LOCAL | SITHCOG_NOSYNC)))
            cog->trigId = SITH_MESSAGE_0;
    }

    if (cog->flags & SITH_COG_PULSE_SET)
    {
        cog->msecPulseInterval = NETMSG_POPS32();
        cog->msecNextPulseTime = NETMSG_POPS32();
    }

    if (cog->flags & SITH_COG_TIMER_SET)
    {
        cog->field_20 = NETMSG_POPS32();
    }
    
    v13 = cog->pSymbolTable;
    if ( v13->numUsedSymbols )
    {
        for (int i = 0; i < v13->numUsedSymbols; i++)
        {
            v13->aSymbols[i].val.type = NETMSG_POPU8();
        }

        // TODO: verify in 64-bit, particularly with AICLASS
        for (int i = 0; i < v13->numUsedSymbols; i++)
        {
            SithCogSymbol* sym = &v13->aSymbols[i];
            if (sym->val.type == SITHCOG_VALUE_FLOAT)
            {
                sym->val.data[0] = NETMSG_POPS32();
            }
            else if ( sym->val.type == SITHCOG_VALUE_VECTOR )
            {
#ifndef COG_COMPRESS_VAR_SIZE
                sym->val.dataAsFloat[0] = NETMSG_POPF32();
                sym->val.dataAsFloat[1] = NETMSG_POPF32();
                sym->val.dataAsFloat[2] = NETMSG_POPF32();
#else
                if (sym->val.dataAsPtrs[0]){
                    cog_flex_t* ptr = (cog_flex_t*)sym->val.dataAsPtrs[0];
                    ptr[0] = NETMSG_POPF32();
                    ptr[1] = NETMSG_POPF32();
                    ptr[2] = NETMSG_POPF32();
                }
                else {
                    NETMSG_POPF32();
                    NETMSG_POPF32();
                    NETMSG_POPF32();
                }
#endif
            }
            else if (Main_bMotsCompat && sym->val.type == SITHCOG_VALUE_STRING)
            {
                
            }
#ifdef QOL_IMPROVEMENTS
            else if (!Main_bMotsCompat && sym->val.type == SITHCOG_VALUE_STRING)
            {
                // Fixed: it's sent (sithDSSCog_SyncCogState), and is a pointer
                // in the other game. Not read, all values after it were wrong.
                NETMSG_POPS32();
            }
#endif
            else
            {
                sym->val.data[0] = NETMSG_POPS32();
            }
        }
    }

    // Added: a campaign's level scripts run in the host's game. One that is
    // halfway through something there isn't here: it went on in this game too.
    if ( sithMulti_IsCoop() && !sithNet_isServer && !(cog->flags & SITH_COG_LOCAL) )
        cog->script_running = 0;

    return 1;
}
