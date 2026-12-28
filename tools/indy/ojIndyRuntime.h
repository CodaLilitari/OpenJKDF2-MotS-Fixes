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
int ojIndy_Finish(int result);

#ifdef __cplusplus
}
#endif
#endif
