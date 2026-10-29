#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "internal.h"

//Power and session notification APIs. Notifications are accepted but never
//delivered, just like the suspend/resume notifications in suspend.c.

typedef struct {
    BYTE ACLineStatus;
    BYTE BatteryFlag;
    BYTE BatteryLifePercent;
    BYTE SystemStatusFlag;
    DWORD BatteryLifeTime;
    DWORD BatteryFullLifeTime;
} SYSTEM_POWER_STATUS;

#define POWER_NOTIFY_HANDLE ((HANDLE) (uintptr_t) 0x504f574e4f544659) /* POWNOTFY */

__winfnc HANDLE RegisterPowerSettingNotification(HANDLE recipient, const GUID *setting, DWORD flags) {
    log_debug("Ignoring registration for power setting notifications [flags 0x%x]", flags);
    return POWER_NOTIFY_HANDLE;
}
WINAPI(RegisterPowerSettingNotification)

__winfnc BOOL UnregisterPowerSettingNotification(HANDLE handle) {
    return TRUE;
}
WINAPI(UnregisterPowerSettingNotification)

__winfnc BOOL WTSRegisterSessionNotification(HANDLE hwnd, DWORD flags) {
    log_debug("Ignoring registration for session notifications [flags 0x%x]", flags);
    return TRUE;
}
WINAPI(WTSRegisterSessionNotification)

__winfnc BOOL WTSUnRegisterSessionNotification(HANDLE hwnd) {
    return TRUE;
}
WINAPI(WTSUnRegisterSessionNotification)

__winfnc NTSTATUS CallNtPowerInformation(int level, void *in_buf, ULONG in_size, void *out_buf, ULONG out_size) {
    //Report all-zero information, e.g. a SYSTEM_POWER_CAPABILITIES without modern standby
    log_debug("CallNtPowerInformation called for level %d - returning zeroed info", level);
    if(out_buf) memset(out_buf, 0, out_size);
    return STATUS_SUCCESS;
}
WINAPI(CallNtPowerInformation)

__winfnc DWORD PowerGetActiveScheme(HANDLE user_root_key, GUID **active_scheme) {
    //Balanced power scheme, freed by the caller with LocalFree
    GUID *scheme = (GUID*) malloc(sizeof(GUID));
    if(!scheme) return winerr_from_errno();
    *scheme = DEFINE_GUID(381b4222, f694, 41f0, 9685, ff5bb260df2e);
    *active_scheme = scheme;
    return ERROR_SUCCESS;
}
WINAPI(PowerGetActiveScheme)

static DWORD read_power_value(const GUID *setting, DWORD *val) {
    //Windows' default for every setting the driver queries ("require a password on wakeup")
    *val = 1;
    return ERROR_SUCCESS;
}

__winfnc DWORD PowerReadACValueIndex(HANDLE root_key, const GUID *scheme, const GUID *subgroup, const GUID *setting, DWORD *val) {
    return read_power_value(setting, val);
}
WINAPI(PowerReadACValueIndex)

__winfnc DWORD PowerReadDCValueIndex(HANDLE root_key, const GUID *scheme, const GUID *subgroup, const GUID *setting, DWORD *val) {
    return read_power_value(setting, val);
}
WINAPI(PowerReadDCValueIndex)

static bool read_sysfs_line(const char *path, char *buf, size_t buf_size) {
    FILE *file = fopen(path, "r");
    if(!file) return false;
    bool suc = fgets(buf, buf_size, file) != NULL;
    fclose(file);
    if(suc) buf[strcspn(buf, "\n")] = 0;
    return suc;
}

static BYTE get_ac_line_status() {
    DIR *dir = opendir("/sys/class/power_supply");
    if(!dir) return 255; //Unknown status

    BYTE status = 255;
    struct dirent *ent;
    while((ent = readdir(dir))) {
        if(ent->d_name[0] == '.') continue;

        char path[512], val[32];
        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", ent->d_name);
        if(!read_sysfs_line(path, val, sizeof(val)) || strcmp(val, "Mains") != 0) continue;

        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/online", ent->d_name);
        if(!read_sysfs_line(path, val, sizeof(val))) continue;

        status = (atoi(val) != 0) ? 1 : 0;
        if(status) break;
    }

    closedir(dir);
    return status;
}

__winfnc BOOL GetSystemPowerStatus(SYSTEM_POWER_STATUS *status) {
    *status = (SYSTEM_POWER_STATUS) {
        .ACLineStatus = get_ac_line_status(),
        .BatteryFlag = 255, //Unknown status
        .BatteryLifePercent = 255,
        .SystemStatusFlag = 0,
        .BatteryLifeTime = (DWORD) -1,
        .BatteryFullLifeTime = (DWORD) -1
    };
    return TRUE;
}
WINAPI(GetSystemPowerStatus)
