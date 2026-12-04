#pragma once

#include "common.h"

struct IpcCommand {
    const char* request;
    char*       response;
    size_t      responseCap;
};

void IpcStart(void);
void IpcStop(void);
void IpcHandleOnUiThread(IpcCommand* cmd);
