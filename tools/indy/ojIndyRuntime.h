/* SPDX-License-Identifier: AGPL-3.0-only
 * OpenJedaii integration for the optional Jones3DEX game processes.
 */
#ifndef OJ_INDY_RUNTIME_H
#define OJ_INDY_RUNTIME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int ojIndy_RuntimeOptions(int *argc, char **argv, int headless);
unsigned ojIndy_StartLevel(void);
int ojIndy_LoadSave(void);
int ojIndy_CheckSaveLevel(const char *name);
const char *ojIndy_LevelDigest(const char *name);
int ojIndy_CheckEdit(void);
const char *ojIndy_SaveName(const char *path);
int ojIndy_DeferStartSave(void);
const char *ojIndy_LevelFile(const char *path, const char *mode);
size_t ojIndy_LevelRead(const char *path, size_t bytes);
int ojIndy_AfterPresent(size_t frame, int drewScene, int presentResult);
/* Capture initial links and watch handlers only on the selected instance.
 * Stop watching before the opening world shuts down or releases the instance. */
struct sSithCog;
struct sSithCogSymbol;
struct sSithCogSymbolRef;
void ojIndy_CogRange(size_t count, size_t *first, size_t *end);
void ojIndy_CogRef(size_t slot, size_t parameter, const struct sSithCogSymbolRef *ref,
                   const struct sSithCogSymbol *symbol, size_t added);
void ojIndy_CogDone(size_t slot, const struct sSithCog *instance, size_t parameters);
void ojIndy_CogHandler(const struct sSithCog *instance);
void ojIndy_CogStop(void);
int ojIndy_Finish(int result);

#ifdef __cplusplus
}
#endif
#endif
