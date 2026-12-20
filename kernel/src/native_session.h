#ifndef JOSHOS_NATIVE_SESSION_H
#define JOSHOS_NATIVE_SESSION_H
#include <stdint.h>
uint64_t native_session_spawn(uint64_t program);
int native_session_run(void);
int native_desktop_run(void);
#endif
