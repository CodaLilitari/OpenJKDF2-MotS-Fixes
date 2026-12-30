#ifndef OPENJEDAII_INDY_DESKTOP_H
#define OPENJEDAII_INDY_DESKTOP_H
#ifdef __cplusplus
extern "C" {
#endif
/* -1 means another profile owns this command line. */
int ojIndy_TryMain(int argc, char **argv);
/* Works in this folder from now on. The path is UTF-8 on every system. */
int ojIndy_EnterFolder(const char *path);
#ifdef __cplusplus
}
#endif
#endif
