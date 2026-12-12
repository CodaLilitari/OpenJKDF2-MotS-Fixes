#ifndef _SITH_FOG_H
#define _SITH_FOG_H

#include "types.h"
#include "Platform/std3D.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum sithFogMode_t
{
    SITH_FOG_MODE_OFF    = 0,
    SITH_FOG_MODE_LINEAR = 1,
    SITH_FOG_MODE_EXP2   = 2,
} sithFogMode_t;

typedef enum sithFogSurfaceClass_t
{
    SITH_FOG_SURFACE_NORMAL = 0,
    SITH_FOG_SURFACE_SKY    = 1,
    SITH_FOG_SURFACE_EXEMPT = 2,
} sithFogSurfaceClass_t;

// Use a distinct bit from the retro backends' affine-sky marker.
#ifdef JK_HAS_LEVEL_FOG
#define RD_PROC_FLAG_SKY       0x20000000u
#else
#define RD_PROC_FLAG_SKY       0u
#endif

#define RD_TRI_FLAG_SKY        0x100000
#define RD_TRI_FLAG_FOG_EXEMPT 0x80000

int sithFog_IsActive(void);
void sithFog_Startup(void);
void sithFog_Shutdown(void);
void sithFog_ReloadConfig(void);
void sithFog_OnLevelOpen(const char* pLevelFilename);
void sithFog_OnLevelClose(void);
void sithFog_ResetTransition(void);
void sithFog_UpdateFrame(const SithSector* pCameraSector, const rdVector3* pCameraPos, flex_t dtSec);

int sithFog_HasMaterialOverrides(void);
int sithFog_GetMaterialFogClass(const rdMaterial* pMaterial);
int sithFog_GetCurrentParams(std3DFogParams* pOut);

// Lower-level hooks exposed for deterministic host unit tests.
int sithFog_LoadJsonString(const char* pJsonText, const char* pSourceLabel, int bClearExisting);
void sithFog_BindLevel(const char* pLevelFilename);
int sithFog_EvaluateForState(int sectorId, int bUnderwater, float cameraZ, std3DFogParams* pOut, float* pTransitionSec);
void sithFog_StepInterpolator(const std3DFogParams* pTarget, float transitionSec, float dtSec, std3DFogParams* pOut);

#ifdef __cplusplus
}
#endif

#endif // _SITH_FOG_H
