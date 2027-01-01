/* SPDX-License-Identifier: GPL-3.0-or-later
 * Windows process/mapping boundary. No shell, TCP server or aircraft writes.
 * The mapping lives for the whole plugin enable; a supervised restart (a380x_xpkit_adapter.inc)
 * only starts a new helper process on it. PFD and ND pictures on the graphics card: a380x_xpkit_slots.inc.
 */
#include "a380x_xpkit_card.h"
static wchar_t xpkit_windows_exe[2304],xpkit_windows_root[2304],xpkit_windows_xp[2048];
/* A path from X-Plane: UTF-8, or else the system's code page (a folder named "Jürgen" may come in either). With backslashes:
 * the helper loads WebView2Loader.dll by it, and LoadLibrary takes no other. */
static int xpkit_windows_wide(const char *path,wchar_t *out,int count) {
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,out,count)<=0 &&
       MultiByteToWideChar(CP_ACP,0,path,-1,out,count)<=0)return 0;
    for(;*out;++out)if(*out=='/')*out='\\';
    return 1;
}
/* Watchdog: end an unresponsive helper now (its handles are closed by the caller). */
static void xpkit_windows_kill(void) {
    if(xpkit_pid && WaitForSingleObject(xpkit_pid,0)==WAIT_TIMEOUT){TerminateProcess(xpkit_pid,1);WaitForSingleObject(xpkit_pid,1000);}
}
static void xpkit_windows_stop(void) {
    if(xpkit_pid) {
        /* Signal normal exit by invalidating this owned mapping. The helper
         * also watches the simulator process, so it cannot remain orphaned. */
        if(xpkit_shared)atomic_store(&xpkit_shared->state_seq,UINT32_MAX);
        if(WaitForSingleObject(xpkit_pid,250)==WAIT_TIMEOUT)TerminateProcess(xpkit_pid,0);
        CloseHandle(xpkit_pid);
    }
    xpkit_pid=NULL;
    if(xpkit_job)CloseHandle(xpkit_job);
    xpkit_job=NULL;
    if(xpkit_shared)UnmapViewOfFile(xpkit_shared);
    xpkit_shared=NULL;
    if(xpkit_mapping)CloseHandle(xpkit_mapping);
    xpkit_mapping=NULL;xpkit_shared_name[0]=0;
}
/* The helper that runs was told X-Plane's graphics card (or the user has chosen one). */
static int xpkit_windows_told;
static int xpkit_slots_card(uint32_t card[2]);   /* a380x_xpkit_slots.inc */
/* Start one helper process on the existing mapping. png: it is told to take PNG snapshots, by an environment variable that only it
 * gets. One that the user has set himself (with any value) stays and does the same. X-Plane's graphics card in the same way. */
static int xpkit_windows_spawn(int png) {
    static const wchar_t way[]=L"A380X_XPKIT_PNG_CAPTURE";
    wchar_t command[8192],text[XPKIT_CARD_TEXT];
    uint32_t card[2];
    int started,tell;
    STARTUPINFOW startup;PROCESS_INFORMATION child;
    if(!xpkit_mapping||!xpkit_shared_name[0])return 0;
    if(swprintf(command,8192,L"\"%ls\" \"%ls\" \"%ls\" \"%ls\" %lu",xpkit_windows_exe,xpkit_shared_name,xpkit_windows_root,
        xpkit_windows_xp,(unsigned long)GetCurrentProcessId())<0)return 0;
    memset(&startup,0,sizeof(startup));startup.cb=sizeof(startup);memset(&child,0,sizeof(child));
    png=png&&!GetEnvironmentVariableW(way,NULL,0)&&SetEnvironmentVariableW(way,L"1");
    xpkit_windows_told=GetEnvironmentVariableW(XPKIT_CARD_ENV,NULL,0)!=0;
    tell=!xpkit_windows_told&&xpkit_slots_card(card)&&xpkit_card_write(card,text)&&SetEnvironmentVariableW(XPKIT_CARD_ENV,text);
    if(tell)xpkit_windows_told=1;
    started=CreateProcessW(xpkit_windows_exe,command,NULL,NULL,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,NULL,NULL,&startup,&child);
    if(png)SetEnvironmentVariableW(way,NULL);
    if(tell)SetEnvironmentVariableW(XPKIT_CARD_ENV,NULL);
    if(!started)return 0;
    /* Own only this helper tree. Closing the job also cleans up WebView2 and
     * airport-reader children if the renderer crashes or is forcibly stopped. */
    xpkit_job=CreateJobObjectW(NULL,NULL);
    if(xpkit_job){
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;memset(&limits,0,sizeof(limits));
        limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(xpkit_job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))||
           !AssignProcessToJobObject(xpkit_job,child.hProcess)){CloseHandle(xpkit_job);xpkit_job=NULL;}
    }
    xpkit_pid=child.hProcess;
    if(ResumeThread(child.hThread)==(DWORD)-1){TerminateProcess(child.hProcess,1);CloseHandle(child.hThread);return 0;}
    CloseHandle(child.hThread);return 1;
}
static int xpkit_windows_start(const char *helper,const char *assets,const char *system,int png) {
    static unsigned serial;
    if(!xpkit_windows_wide(helper,xpkit_windows_exe,2304)||!xpkit_windows_wide(assets,xpkit_windows_root,2304)||
       !xpkit_windows_wide(system,xpkit_windows_xp,2048)||GetFileAttributesW(xpkit_windows_exe)==INVALID_FILE_ATTRIBUTES)return 0;
    /* Trailing slash before a closing Windows quote escapes the quote. Paths
     * supplied by XPLM may end in '/'; normalise to a slash-free directory. */
    size_t n=wcslen(xpkit_windows_xp);while(n && (xpkit_windows_xp[n-1]=='/'||xpkit_windows_xp[n-1]=='\\'))xpkit_windows_xp[--n]=0;
    swprintf(xpkit_shared_name,128,L"Local\\A380XDisplay-%lu-%llu-%u",(unsigned long)GetCurrentProcessId(),
        (unsigned long long)GetTickCount64(),++serial);
    xpkit_mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,
        (DWORD)sizeof(A380XXpKitShared),xpkit_shared_name);
    if(!xpkit_mapping||GetLastError()==ERROR_ALREADY_EXISTS)return 0;
    xpkit_shared=MapViewOfFile(xpkit_mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(*xpkit_shared));
    if(!xpkit_shared)return 0;
    memset(xpkit_shared,0,sizeof(*xpkit_shared));xpkit_shared->magic=XPKIT_MAGIC;xpkit_shared->version=XPKIT_VERSION;
    for(int v=0;v<XPKIT_VIEWS;++v)atomic_store(&xpkit_shared->surface_front[v],XPKIT_SURFACE_PIXELS);
    return xpkit_windows_spawn(png);
}
