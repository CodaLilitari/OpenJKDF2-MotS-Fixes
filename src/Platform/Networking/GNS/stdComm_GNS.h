#ifndef _PLATFORM_NETWORKING_GNS_STDCOMM_GNS_H
#define _PLATFORM_NETWORKING_GNS_STDCOMM_GNS_H

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLATFORM_GNS

struct jkCoopSessionConfig;

void stdComm_GNS_Startup();
void stdComm_GNS_Shutdown();
int stdComm_GNS_GetLastCoopMeta(struct jkCoopSessionConfig* pOut);

#endif // PLATFORM_GNS

#ifdef __cplusplus
}
#endif

#endif // _PLATFORM_NETWORKING_GNS_STDCOMM_GNS_H