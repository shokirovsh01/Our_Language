#include <io.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#define lstat stat
static inline char *realpath(const char *name, char *buf) {
    if (_access(name, 0)) return NULL;
    char *path = _fullpath(buf, name, PATH_MAX);
    if (path) for (char *p=path; *p; ++p) if (*p=='\\') *p='/';
    return path;
}
static inline int editor_temp(char *s) {
    char *end=s+strlen(s)-6;
    for (int i=0;i<1000;i++) {
        snprintf(end,7,"%06d",i);
        int fd=_open(s,_O_CREAT|_O_EXCL|_O_RDWR|_O_BINARY,_S_IREAD|_S_IWRITE);
        if (fd>=0 || errno!=EEXIST) return fd;
    }
    return -1;
}
#define mkstemp editor_temp
