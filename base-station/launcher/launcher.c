// SPDX-License-Identifier: GPL-3.0-or-later
// A Windows desktop launcher with the offline dashboard embedded. Uses the
// locally installed Edge or Chrome renderer in app-window mode. No web server,
// installer, network fetch, elevated permissions, or radio commands here.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "embedded.h"
#define CAP 4096
static int fail(const wchar_t *s){MessageBoxW(NULL,s,L"Homestead Base Station",MB_ICONERROR|MB_OK);return 1;}
static int join(wchar_t *out,const wchar_t *base,const wchar_t *tail){int n=swprintf(out,CAP,L"%ls\\%ls",base,tail);return n>0&&n<CAP;}
static int directory(const wchar_t *p){if(CreateDirectoryW(p,NULL))return 1;return GetLastError()==ERROR_ALREADY_EXISTS&&(GetFileAttributesW(p)&FILE_ATTRIBUTE_DIRECTORY)!=0;}
static int verify(HANDLE h){LARGE_INTEGER sz;if(!GetFileSizeEx(h,&sz)||sz.QuadPart!=(LONGLONG)sizeof app_html)return 0;unsigned char b[4096];size_t off=0;while(off<sizeof app_html){DWORD n=(DWORD)((sizeof app_html-off)>sizeof b?sizeof b:sizeof app_html-off),got=0;if(!ReadFile(h,b,n,&got,NULL)||got!=n||memcmp(b,app_html+off,n))return 0;off+=n;}return 1;}
static int install_html(const wchar_t *p){
 HANDLE h=CreateFileW(p,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
 if(h==INVALID_HANDLE_VALUE){if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)return 0;h=CreateFileW(p,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);if(h==INVALID_HANDLE_VALUE)return 0;int ok=verify(h);CloseHandle(h);return ok;}
 DWORD n=0;int ok=WriteFile(h,app_html,(DWORD)sizeof app_html,&n,NULL)&&n==sizeof app_html&&FlushFileBuffers(h);CloseHandle(h);if(!ok){DeleteFileW(p);return 0;}return 1;
}
static int browser(wchar_t *out){
 const wchar_t *envs[]={L"ProgramFiles(x86)",L"ProgramFiles",L"LOCALAPPDATA"};
 const wchar_t *paths[]={L"Microsoft\\Edge\\Application\\msedge.exe",L"Google\\Chrome\\Application\\chrome.exe"};
 wchar_t dir[CAP];for(unsigned b=0;b<2;b++)for(unsigned i=0;i<3;i++){DWORD n=GetEnvironmentVariableW(envs[i],dir,CAP);if(!n||n>=CAP||!join(out,dir,paths[b]))continue;DWORD a=GetFileAttributesW(out);if(a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_DIRECTORY))return 1;}return 0;
}
static int file_url(const wchar_t *path,wchar_t *out,size_t cap){
 char bytes[CAP*4];int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path,-1,bytes,sizeof bytes,NULL,NULL);if(n<=0)return 0;
 const wchar_t *prefix=L"file:///";size_t k=wcslen(prefix);if(k>=cap)return 0;wcscpy(out,prefix);
 const wchar_t *hex=L"0123456789ABCDEF";for(int i=0;i<n-1;i++){
    unsigned char c=(unsigned char)bytes[i];
    if(c=='\\')c='/';
    if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||strchr("/:-._~",c)){
       if(k+1>=cap)return 0;out[k++]=(wchar_t)c;
    }else{if(k+3>=cap)return 0;out[k++]=L'%';out[k++]=hex[c>>4];out[k++]=hex[c&15];}
 }out[k]=0;return 1;
}
int WINAPI WinMain(HINSTANCE h,HINSTANCE prev,LPSTR command,int show){
 (void)h;(void)prev;(void)command;(void)show;
 wchar_t local[CAP],root[CAP],folder[CAP],file[CAP],exe[CAP],url[CAP*4],cmd[CAP*5];
 DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,CAP);if(!n||n>=CAP)return fail(L"Cannot find your local application-data folder. Open the portable HTML instead.");
 if(!join(root,local,L"HomesteadBaseStation")||!directory(root)||!join(folder,root,APP_DIR)||!directory(folder)||!join(file,folder,L"Homestead-Base-Station.html")||!install_html(file))return fail(L"Could not verify or save the embedded dashboard. Open the portable HTML instead.");
 if(!browser(exe))return fail(L"Install or locate desktop Microsoft Edge or Google Chrome, then open Homestead-Base-Station.html. The launcher does not download anything.");
 if(!file_url(file,url,CAP*4))return fail(L"Could not prepare the local dashboard path.");
 int r=swprintf(cmd,CAP*5,L"\"%ls\" --app=\"%ls\"",exe,url);if(r<=0||r>=CAP*5)return fail(L"Dashboard path is too long.");
 STARTUPINFOW si={0};si.cb=sizeof si;PROCESS_INFORMATION pi={0};
 if(!CreateProcessW(exe,cmd,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi))return fail(L"Could not launch the installed browser app window. Open the portable HTML instead.");
 CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return 0;
}
