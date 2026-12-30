#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shlobj.h>
#include <array>
#include <algorithm>
#include <stdexcept>
#include "game.h"
using namespace hst;

static constexpr auto title=L"High Seas Trader";
static constexpr auto version=L"DOS 1.1\nWrapper 1.0.0";
static std::unique_ptr<Session> game;
static std::unique_ptr<AudioDevice> sound;
static std::array<uint32_t,width*height> pixels;
static int buttons=0;
static bool paused=false;
static void message(const char* text) {
    MessageBoxA(nullptr,text,"High Seas Trader",MB_OK|MB_ICONERROR);
}
static RECT viewport(HWND window){
    RECT r;
    GetClientRect(window,&r);
    int w=std::min<int>(r.right,r.bottom*4/3),h=w*3/4;
    int x=(r.right-w)/2,y=(r.bottom-h)/2;
    return {x,y,x+w,y+h};
}
static LRESULT CALLBACK onEvent(HWND window,UINT event,WPARAM key,LPARAM data){
    try{
        switch(event){
        case WM_TIMER:
            if(!paused&&!IsIconic(window)){
                sound->pump();
                if(!game->frame(pixels.data())){DestroyWindow(window);return 0;}
                InvalidateRect(window,nullptr,FALSE);
            }
            return 0;
        case WM_PAINT:{
            PAINTSTRUCT paint;
            HDC dc=BeginPaint(window,&paint);
            auto view=viewport(window);
            RECT area;
            GetClientRect(window,&area);
            if(!EqualRect(&area,&view))FillRect(dc,&area,(HBRUSH)GetStockObject(BLACK_BRUSH));
            BITMAPINFO info{};
            info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth=width;
            info.bmiHeader.biHeight=-height;
            info.bmiHeader.biPlanes=1;
            info.bmiHeader.biBitCount=32;
            info.bmiHeader.biCompression=BI_RGB;
            SetStretchBltMode(dc,COLORONCOLOR);
            StretchDIBits(dc,view.left,view.top,view.right-view.left,view.bottom-view.top,0,0,width,height,
                          pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
            EndPaint(window,&paint);
            return 0;
        }
        case WM_SETCURSOR:
            if(LOWORD(data)==HTCLIENT){SetCursor(nullptr);return TRUE;}
            break;
        case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:case WM_LBUTTONUP:case WM_RBUTTONUP:case WM_MOUSEMOVE:{
            auto r=viewport(window);
            if(r.right==r.left||r.bottom==r.top)return 0;
            buttons=(key&MK_LBUTTON?1:0)|(key&MK_RBUTTON?2:0);
            if(buttons)SetCapture(window);
            else if(GetCapture()==window)ReleaseCapture();
            game->pointer((GET_X_LPARAM(data)-r.left)*width/(r.right-r.left),
                          (GET_Y_LPARAM(data)-r.top)*height/(r.bottom-r.top),buttons);
            return 0;
        }
        case WM_CHAR:game->key(key);return 0;
        case WM_KEYDOWN:
            if(key==VK_F1){
                paused=true;
                MessageBoxW(window,version,title,MB_OK|MB_ICONINFORMATION);
                paused=false;
            }
            break;
        case WM_KILLFOCUS:paused=true;break;
        case WM_SETFOCUS:paused=false;break;
        case WM_DESTROY:KillTimer(window,1);PostQuitMessage(0);return 0;
        }
    }catch(const std::exception& e){KillTimer(window,1);message(e.what());DestroyWindow(window);return 0;}
    return DefWindowProcW(window,event,key,data);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int){
    SetProcessDPIAware();
    wchar_t base[MAX_PATH];
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,base)))return 1;
    Path home=Path(base)/L"High Seas Trader";
    if(const wchar_t* custom=_wgetenv(L"HST_HOME"))home=custom;
    while(!installed(home)){
        wchar_t file[32768]={};
        OPENFILENAMEW dialog{};
        dialog.lStructSize=sizeof dialog;
        dialog.lpstrFile=file;
        dialog.nMaxFile=32768;
        dialog.lpstrFilter=L"High Seas Trader ISO (*.iso)\0*.iso\0\0";
        dialog.lpstrTitle=L"High Seas Trader  ·  DOS 1.1  ·  Wrapper 1.0.0  ·  Select your English HST.ISO";
        dialog.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
        if(!GetOpenFileNameW(&dialog))return 0;
        try{install(file,home);}catch(const std::exception& e){message(e.what());}
    }
    try{game=std::make_unique<Session>(home);sound=std::make_unique<AudioDevice>(*game);}
    catch(const std::exception& e){message(e.what());return 1;}
    WNDCLASSW cls{};
    cls.hInstance=instance;
    cls.lpszClassName=L"HST";
    cls.lpfnWndProc=onEvent;
    cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls))return 1;
    RECT screen;
    SystemParametersInfoW(SPI_GETWORKAREA,0,&screen,0);
    int w=std::min<int>({960,screen.right-screen.left-40,(screen.bottom-screen.top-100)*4/3});
    RECT rect={0,0,w,w*3/4};
    AdjustWindowRect(&rect,WS_OVERLAPPEDWINDOW,FALSE);
    int outerW=rect.right-rect.left,outerH=rect.bottom-rect.top;
    HWND window=CreateWindowW(cls.lpszClassName,title,WS_OVERLAPPEDWINDOW,
         (screen.left+screen.right-outerW)/2,(screen.top+screen.bottom-outerH)/2,
         outerW,outerH,nullptr,nullptr,instance,nullptr);
    if(!window)return 1;
    ShowWindow(window,SW_SHOW);
    SetTimer(window,1,16,nullptr);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    return 0;
}
