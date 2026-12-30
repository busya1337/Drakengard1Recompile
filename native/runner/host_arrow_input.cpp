#include "host_pad_input.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <xinput.h>
#include <array>
#include <algorithm>
#include <utility>
#else
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XInput2.h>
#include <linux/input.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cerrno>
#include <dlfcn.h>
#include <array>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>
#include <utility>
#include <cstring>
extern "C" unsigned long glfwGetX11Window(void*);
#endif

namespace {
#ifdef _WIN32
HWND inputWindow{};
HMODULE xinputLibrary{};
using XInputGetStateFn=DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
XInputGetStateFn getXInputState{};
HWND rawMouseWindow{};
HINSTANCE rawMouseInstance{};
bool rawMouseClassRegistered{},rawMouseEnabled{};
float rawMouseDx{},rawMouseDy{},rawMouseWheel{};
LRESULT CALLBACK rawMouseWindowProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_INPUT) {
        RAWINPUT input{};
        UINT size=sizeof(input);
        if(GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam),RID_INPUT,&input,&size,
                           sizeof(RAWINPUTHEADER))==size && input.header.dwType==RIM_TYPEMOUSE) {
            if(!(input.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)) {
                rawMouseDx+=static_cast<float>(input.data.mouse.lLastX);
                rawMouseDy+=static_cast<float>(input.data.mouse.lLastY);
            }
            if(input.data.mouse.usButtonFlags&RI_MOUSE_WHEEL)
                rawMouseWheel+=static_cast<SHORT>(input.data.mouse.usButtonData)/120.f;
        }
    }
    return DefWindowProcW(window,message,wParam,lParam);
}
#else
Display* inputDisplay{};
const bool xlibThreadingInitialized=XInitThreads()!=0;
Window inputWindow{};
::Window rootWindow{};
std::array<KeyCode,static_cast<std::size_t>(drakengard::ControlKey::Count)> keycodes{};
int padFd=-1, padTarget=-1;
std::array<bool,16> padButtons{};
std::array<float,4> padAxes{};
std::array<input_absinfo,4> padAbs{};
std::array<bool,4> padAbsValid{};
std::array<input_absinfo,2> triggerAbs{};
std::array<bool,2> triggerAbsValid{};
std::array<HostTriggerState,2> triggers{};
std::array<bool,4> padKeyDpad{};
int hatX{},hatY{};
bool xboxLayout{};
std::chrono::steady_clock::time_point nextScan{};
void* xiLibrary{};
using XIQueryVersionFn=int (*)(Display*,int*,int*);
using XISelectEventsFn=int (*)(Display*,::Window,XIEventMask*,int);
XIQueryVersionFn xiQueryVersion{};
XISelectEventsFn xiSelectEvents{};
int xiOpcode=-1;
bool xiRawMotion{};
std::array<bool,3> rawMouseButtons{};
float rawMouseWheel{};

void setKey(drakengard::ControlKey key, KeySym sym) {
    keycodes[static_cast<std::size_t>(key)]=XKeysymToKeycode(inputDisplay,sym);
}
void mapKeys() {
    for (int i=0;i<26;++i) setKey(static_cast<drakengard::ControlKey>(static_cast<int>(drakengard::ControlKey::A)+i),XK_a+i);
    for (int i=0;i<10;++i) setKey(static_cast<drakengard::ControlKey>(static_cast<int>(drakengard::ControlKey::Num0)+i),XK_0+i);
    constexpr std::pair<drakengard::ControlKey,KeySym> keys[]{
        {drakengard::ControlKey::Up,XK_Up},{drakengard::ControlKey::Down,XK_Down},
        {drakengard::ControlKey::Left,XK_Left},{drakengard::ControlKey::Right,XK_Right},
        {drakengard::ControlKey::Enter,XK_Return},{drakengard::ControlKey::Backspace,XK_BackSpace},
        {drakengard::ControlKey::Tab,XK_Tab},{drakengard::ControlKey::Space,XK_space},
        {drakengard::ControlKey::Escape,XK_Escape},{drakengard::ControlKey::F1,XK_F1},
        {drakengard::ControlKey::F2,XK_F2},{drakengard::ControlKey::F3,XK_F3},
        {drakengard::ControlKey::F4,XK_F4},{drakengard::ControlKey::F5,XK_F5},
        {drakengard::ControlKey::F6,XK_F6},{drakengard::ControlKey::F7,XK_F7},
        {drakengard::ControlKey::F8,XK_F8},{drakengard::ControlKey::F9,XK_F9},
        {drakengard::ControlKey::F10,XK_F10},{drakengard::ControlKey::F11,XK_F11},
        {drakengard::ControlKey::F12,XK_F12},{drakengard::ControlKey::Insert,XK_Insert},
        {drakengard::ControlKey::Delete,XK_Delete},{drakengard::ControlKey::Home,XK_Home},
        {drakengard::ControlKey::End,XK_End},{drakengard::ControlKey::PageUp,XK_Page_Up},
        {drakengard::ControlKey::PageDown,XK_Page_Down},{drakengard::ControlKey::Minus,XK_minus},
        {drakengard::ControlKey::Equal,XK_equal},{drakengard::ControlKey::LeftBracket,XK_bracketleft},
        {drakengard::ControlKey::RightBracket,XK_bracketright},{drakengard::ControlKey::Backslash,XK_backslash},
        {drakengard::ControlKey::Semicolon,XK_semicolon},{drakengard::ControlKey::Apostrophe,XK_apostrophe},
        {drakengard::ControlKey::Comma,XK_comma},{drakengard::ControlKey::Period,XK_period},
        {drakengard::ControlKey::Slash,XK_slash},{drakengard::ControlKey::Grave,XK_grave},
        {drakengard::ControlKey::LeftShift,XK_Shift_L},{drakengard::ControlKey::RightShift,XK_Shift_R},
        {drakengard::ControlKey::LeftCtrl,XK_Control_L},{drakengard::ControlKey::RightCtrl,XK_Control_R},
        {drakengard::ControlKey::LeftAlt,XK_Alt_L},{drakengard::ControlKey::RightAlt,XK_Alt_R}
    };
    for (auto [key,sym]:keys) setKey(key,sym);
}
bool bit(const unsigned long* bits,unsigned code) {
    return (bits[code/(8*sizeof(long))] & (1UL<<(code%(8*sizeof(long)))))!=0;
}
float normalize(int value,const input_absinfo& info) {
    const int center=(info.minimum+info.maximum)/2;
    if(info.maximum<=center||center<=info.minimum)return 0.f;
    return std::clamp(value>=center ? float(value-center)/(info.maximum-center)
                                    : float(value-center)/(center-info.minimum),-1.f,1.f);
}
void clearPadState();
void updateDpad();
bool openPad(int target) {
    clearPadState();
    padTarget=target;
    if (target<0) return false;
    int found=0;
    std::error_code ec;
    for (const auto& entry:std::filesystem::directory_iterator("/dev/input",ec)) {
        const auto name=entry.path().filename().string();
        if (name.rfind("event",0)!=0) continue;
        const int fd=::open(entry.path().c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);
        if (fd<0) continue;
        std::array<unsigned long,(KEY_MAX+8*sizeof(long))/(8*sizeof(long))> keys{};
        std::array<unsigned long,(ABS_MAX+8*sizeof(long))/(8*sizeof(long))> abs{};
        ioctl(fd,EVIOCGBIT(EV_KEY,sizeof(keys)),keys.data());
        ioctl(fd,EVIOCGBIT(EV_ABS,sizeof(abs)),abs.data());
        bool gamepad=false;
        for (unsigned code=BTN_GAMEPAD;code<=BTN_THUMBR;++code) gamepad|=bit(keys.data(),code);
        const bool stick=bit(abs.data(),ABS_X)&&bit(abs.data(),ABS_Y);
        const bool dpad=bit(keys.data(),BTN_DPAD_UP)||bit(keys.data(),BTN_DPAD_DOWN)||
            bit(keys.data(),BTN_DPAD_LEFT)||bit(keys.data(),BTN_DPAD_RIGHT);
        const bool hat=bit(abs.data(),ABS_HAT0X)&&bit(abs.data(),ABS_HAT0Y);
        if (!gamepad||!(stick||dpad||hat)) {::close(fd);continue;}
        if (found++!=target) {::close(fd);continue;}
        padFd=fd;
        const auto driver=std::filesystem::canonical("/sys/class/input/"+name+"/device/device/driver",ec);
        xboxLayout=!ec && driver.filename()=="xpad";
        constexpr unsigned codes[]{ABS_X,ABS_Y,ABS_RX,ABS_RY};
        for (std::size_t i=0;i<4;++i) padAbsValid[i]=ioctl(fd,EVIOCGABS(codes[i]),&padAbs[i])==0;
        constexpr unsigned triggerCodes[]{ABS_Z,ABS_RZ};
        for(std::size_t i=0;i<2;++i) {
            triggerAbsValid[i]=ioctl(fd,EVIOCGABS(triggerCodes[i]),&triggerAbs[i])==0;
            if(triggerAbsValid[i])
                triggers[i].analogFraction=hostAnalogTriggerFraction(triggerAbs[i].value,
                    triggerAbs[i].minimum,triggerAbs[i].maximum);
        }
        std::array<unsigned long,(KEY_MAX+8*sizeof(long))/(8*sizeof(long))> down{};
        ioctl(fd,EVIOCGKEY(sizeof(down)),down.data());
        constexpr unsigned buttons[]{BTN_SOUTH,BTN_EAST,BTN_NORTH,BTN_WEST,BTN_DPAD_UP,BTN_DPAD_DOWN,
            BTN_DPAD_LEFT,BTN_DPAD_RIGHT,BTN_START,BTN_SELECT,BTN_TL,BTN_TR,BTN_TL2,BTN_TR2,BTN_THUMBL,BTN_THUMBR};
        for (std::size_t i=0;i<16;++i) padButtons[i]=bit(down.data(),buttons[i]);
        if (xboxLayout) std::swap(padButtons[2],padButtons[3]);
        triggers[0].digitalDown=padButtons[12];
        triggers[1].digitalDown=padButtons[13];
        for(std::size_t i=0;i<2;++i)
            padButtons[12+i]=triggers[i].down();
        for (std::size_t i=0;i<4;++i) if(padAbsValid[i]) padAxes[i]=normalize(padAbs[i].value,padAbs[i]);
        input_absinfo hatInfo{};
        if(ioctl(fd,EVIOCGABS(ABS_HAT0X),&hatInfo)==0)hatX=hatInfo.value;
        if(ioctl(fd,EVIOCGABS(ABS_HAT0Y),&hatInfo)==0)hatY=hatInfo.value;
        padKeyDpad={padButtons[4],padButtons[5],padButtons[6],padButtons[7]};
        updateDpad();
        return true;
    }
    return false;
}
void updateDpad() {
    padButtons[4]=padKeyDpad[0]||hatY<0;
    padButtons[5]=padKeyDpad[1]||hatY>0;
    padButtons[6]=padKeyDpad[2]||hatX<0;
    padButtons[7]=padKeyDpad[3]||hatX>0;
}
void clearPadState() {
    padButtons.fill(false);padAxes.fill(0);padKeyDpad.fill(false);
    hatX=hatY=0;padAbsValid.fill(false);
    triggerAbsValid.fill(false);
    for(auto& trigger:triggers)trigger.clear();
}
void readPadEvents() {
    if (padFd<0) return;
    input_event events[32];
    for (;;) {
        const auto n=::read(padFd,events,sizeof(events));
        if(n==0 || (n<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK)) {
            ::close(padFd);padFd=-1;clearPadState();return;
        }
        if(n<static_cast<ssize_t>(sizeof(input_event))) break;
        const auto count=static_cast<std::size_t>(n)/sizeof(input_event);
        for(std::size_t i=0;i<count;++i) {
            const auto& e=events[i];
            if(e.type==EV_SYN&&e.code==SYN_DROPPED) {
                ::close(padFd);padFd=-1;clearPadState();return;
            }
            if(e.type==EV_KEY) {
                switch(e.code) {
                case BTN_SOUTH: padButtons[0]=e.value!=0; break; case BTN_EAST: padButtons[1]=e.value!=0; break;
                case BTN_NORTH: padButtons[xboxLayout?3:2]=e.value!=0; break;
                case BTN_WEST: padButtons[xboxLayout?2:3]=e.value!=0; break;
                case BTN_DPAD_UP: padKeyDpad[0]=e.value!=0; break; case BTN_DPAD_DOWN: padKeyDpad[1]=e.value!=0; break;
                case BTN_DPAD_LEFT: padKeyDpad[2]=e.value!=0; break; case BTN_DPAD_RIGHT: padKeyDpad[3]=e.value!=0; break;
                case BTN_START:padButtons[8]=e.value!=0;break; case BTN_SELECT:case BTN_BACK:padButtons[9]=e.value!=0;break;
                case BTN_TL:padButtons[10]=e.value!=0;break;case BTN_TR:padButtons[11]=e.value!=0;break;
                case BTN_TL2:triggers[0].digitalDown=e.value!=0;padButtons[12]=triggers[0].down();break;
                case BTN_TR2:triggers[1].digitalDown=e.value!=0;padButtons[13]=triggers[1].down();break;
                case BTN_THUMBL:padButtons[14]=e.value!=0;break;case BTN_THUMBR:padButtons[15]=e.value!=0;break;
                }
                updateDpad();
            } else if(e.type==EV_ABS) {
                constexpr unsigned codes[]{ABS_X,ABS_Y,ABS_RX,ABS_RY};
                for(std::size_t j=0;j<4;++j) if(e.code==codes[j]&&padAbsValid[j]) {
                    padAbs[j].value=e.value;padAxes[j]=normalize(e.value,padAbs[j]);
                }
                constexpr unsigned triggerCodes[]{ABS_Z,ABS_RZ};
                for(std::size_t j=0;j<2;++j) if(e.code==triggerCodes[j]&&triggerAbsValid[j]) {
                    triggerAbs[j].value=e.value;
                    triggers[j].analogFraction=hostAnalogTriggerFraction(e.value,triggerAbs[j].minimum,triggerAbs[j].maximum);
                    padButtons[12+j]=triggers[j].down();
                }
                if(e.code==ABS_HAT0X)hatX=e.value;
                if(e.code==ABS_HAT0Y)hatY=e.value;
                updateDpad();
            }
        }
    }
}
#endif
}

#ifdef _WIN32
void openRawMouse() {
    rawMouseInstance=GetModuleHandleW(nullptr);
    constexpr wchar_t className[]=L"DrakengardHostInputWorkerRawMouse";
    WNDCLASSEXW wc{};
    wc.cbSize=sizeof(wc);wc.lpfnWndProc=rawMouseWindowProc;wc.hInstance=rawMouseInstance;wc.lpszClassName=className;
    rawMouseClassRegistered=RegisterClassExW(&wc)!=0;
    if(!rawMouseClassRegistered&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
    rawMouseWindow=CreateWindowExW(0,className,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,rawMouseInstance,nullptr);
    if(!rawMouseWindow)return;
    RAWINPUTDEVICE device{0x01,0x02,RIDEV_INPUTSINK,rawMouseWindow};
    rawMouseEnabled=RegisterRawInputDevices(&device,1,sizeof(device))!=FALSE;
}
void closeRawMouse() {
    if(rawMouseEnabled) {
        RAWINPUTDEVICE device{0x01,0x02,RIDEV_REMOVE,nullptr};
        RegisterRawInputDevices(&device,1,sizeof(device));
    }
    rawMouseEnabled=false;
    if(rawMouseWindow)DestroyWindow(rawMouseWindow);
    rawMouseWindow=nullptr;
    if(rawMouseClassRegistered)UnregisterClassW(L"DrakengardHostInputWorkerRawMouse",rawMouseInstance);
    rawMouseClassRegistered=false;
}
#else
void openRawMouse() {
    xiLibrary=dlopen("libXi.so.6",RTLD_NOW|RTLD_LOCAL);
    if(!xiLibrary)return;
    xiQueryVersion=reinterpret_cast<XIQueryVersionFn>(dlsym(xiLibrary,"XIQueryVersion"));
    xiSelectEvents=reinterpret_cast<XISelectEventsFn>(dlsym(xiLibrary,"XISelectEvents"));
    int event{},error{};
    if(!xiQueryVersion||!xiSelectEvents||
       !XQueryExtension(inputDisplay,"XInputExtension",&xiOpcode,&event,&error))return;
    int major=2,minor=1;
    if(xiQueryVersion(inputDisplay,&major,&minor)!=Success||
       major<2||(major==2&&minor<1))return;
    unsigned char maskBytes[XIMaskLen(XI_LASTEVENT)]{};
    XISetMask(maskBytes,XI_RawMotion);
    XISetMask(maskBytes,XI_RawButtonPress);
    XISetMask(maskBytes,XI_RawButtonRelease);
    XIEventMask mask{XIAllMasterDevices,static_cast<int>(sizeof(maskBytes)),maskBytes};
    if(xiSelectEvents(inputDisplay,rootWindow,&mask,1)!=Success)return;
    XFlush(inputDisplay);
    xiRawMotion=true;
}
void closeRawMouse() {
    xiRawMotion=false;xiQueryVersion=nullptr;xiSelectEvents=nullptr;xiOpcode=-1;
    if(xiLibrary)dlclose(xiLibrary);
    xiLibrary=nullptr;
}
#endif

void hostPlatformInputSetWindow(void* handle) {
#ifdef _WIN32
    inputWindow=static_cast<HWND>(handle);
#else
    inputWindow=handle?static_cast<Window>(glfwGetX11Window(handle)):0;
#endif
}
bool hostPlatformInputOpen() {
#ifdef _WIN32
    xinputLibrary=LoadLibraryA("xinput1_4.dll");
    if(!xinputLibrary)xinputLibrary=LoadLibraryA("xinput1_3.dll");
    if(xinputLibrary)getXInputState=reinterpret_cast<XInputGetStateFn>(GetProcAddress(xinputLibrary,"XInputGetState"));
    if(!inputWindow) {
        if(xinputLibrary)FreeLibrary(xinputLibrary);
        xinputLibrary=nullptr;getXInputState=nullptr;
        return false;
    }
    openRawMouse();
    return true;
#else
    if(!xlibThreadingInitialized)return false;
    inputDisplay=XOpenDisplay(nullptr);
    if(!inputDisplay)return false;
    rootWindow=DefaultRootWindow(inputDisplay);
    mapKeys();
    openRawMouse();
    return true;
#endif
}
void hostPlatformInputClose() {
#ifdef _WIN32
    closeRawMouse();
    if(xinputLibrary)FreeLibrary(xinputLibrary);
    xinputLibrary=nullptr;getXInputState=nullptr;
#else
    if(padFd>=0)::close(padFd);
    padFd=-1;
    clearPadState();
    if(inputDisplay) {
        XCloseDisplay(inputDisplay);
        inputDisplay=nullptr;
    }
    closeRawMouse();
#endif
}
bool hostPlatformInputSample(int gamepadIndex,HostPlatformSample& out) {
    out={};
#ifdef _WIN32
    out.focused=GetForegroundWindow()==inputWindow;
    for(std::size_t i=1;i<out.keyDown.size();++i) {
        int key=0;
        const auto control=static_cast<drakengard::ControlKey>(i);
        if(control>=drakengard::ControlKey::A&&control<=drakengard::ControlKey::Z)key='A'+i-static_cast<std::size_t>(drakengard::ControlKey::A);
        else if(control>=drakengard::ControlKey::Num0&&control<=drakengard::ControlKey::Num9)key='0'+i-static_cast<std::size_t>(drakengard::ControlKey::Num0);
        else if(control>=drakengard::ControlKey::F1&&control<=drakengard::ControlKey::F12)key=VK_F1+i-static_cast<std::size_t>(drakengard::ControlKey::F1);
        else switch(control) {
        case drakengard::ControlKey::Up:key=VK_UP;break;case drakengard::ControlKey::Down:key=VK_DOWN;break;
        case drakengard::ControlKey::Left:key=VK_LEFT;break;case drakengard::ControlKey::Right:key=VK_RIGHT;break;
        case drakengard::ControlKey::Enter:key=VK_RETURN;break;case drakengard::ControlKey::Backspace:key=VK_BACK;break;
        case drakengard::ControlKey::Tab:key=VK_TAB;break;case drakengard::ControlKey::Space:key=VK_SPACE;break;
        case drakengard::ControlKey::Escape:key=VK_ESCAPE;break;case drakengard::ControlKey::Insert:key=VK_INSERT;break;
        case drakengard::ControlKey::Delete:key=VK_DELETE;break;case drakengard::ControlKey::Home:key=VK_HOME;break;
        case drakengard::ControlKey::End:key=VK_END;break;case drakengard::ControlKey::PageUp:key=VK_PRIOR;break;
        case drakengard::ControlKey::PageDown:key=VK_NEXT;break;case drakengard::ControlKey::Minus:key=VK_OEM_MINUS;break;
        case drakengard::ControlKey::Equal:key=VK_OEM_PLUS;break;case drakengard::ControlKey::LeftBracket:key=VK_OEM_4;break;
        case drakengard::ControlKey::RightBracket:key=VK_OEM_6;break;case drakengard::ControlKey::Backslash:key=VK_OEM_5;break;
        case drakengard::ControlKey::Semicolon:key=VK_OEM_1;break;case drakengard::ControlKey::Apostrophe:key=VK_OEM_7;break;
        case drakengard::ControlKey::Comma:key=VK_OEM_COMMA;break;case drakengard::ControlKey::Period:key=VK_OEM_PERIOD;break;
        case drakengard::ControlKey::Slash:key=VK_OEM_2;break;case drakengard::ControlKey::Grave:key=VK_OEM_3;break;
        case drakengard::ControlKey::LeftShift:key=VK_LSHIFT;break;case drakengard::ControlKey::RightShift:key=VK_RSHIFT;break;
        case drakengard::ControlKey::LeftCtrl:key=VK_LCONTROL;break;case drakengard::ControlKey::RightCtrl:key=VK_RCONTROL;break;
        case drakengard::ControlKey::LeftAlt:key=VK_LMENU;break;case drakengard::ControlKey::RightAlt:key=VK_RMENU;break;
        default:break;
        }
        if(key)out.keyDown[i]=(GetAsyncKeyState(key)&0x8000)!=0;
    }
    POINT point{},center{};
    RECT client{};
    if(GetCursorPos(&point) && GetClientRect(inputWindow,&client)) {
        center.x=(client.left+client.right)/2;center.y=(client.top+client.bottom)/2;
        if(ScreenToClient(inputWindow,&point)) {
            out.mouseValid=true;out.mouseX=float(point.x);out.mouseY=float(point.y);
            out.mouseCenterX=float(center.x);out.mouseCenterY=float(center.y);
        }
    }
    out.mouseLeft=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    if(rawMouseEnabled) {
        rawMouseDx=rawMouseDy=rawMouseWheel=0;
        MSG message{};
        while(PeekMessageW(&message,rawMouseWindow,0,0,PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        out.mouseRelativeValid=true;
        out.mouseRelDx=rawMouseDx;out.mouseRelDy=rawMouseDy;
        out.mouseWheel=rawMouseWheel;
    }
    if(gamepadIndex>=0&&gamepadIndex<4&&getXInputState) {
        XINPUT_STATE state{};
        if(getXInputState(static_cast<DWORD>(gamepadIndex),&state)==ERROR_SUCCESS) {
            const auto& p=state.Gamepad;out.gamepadConnected=true;
            constexpr WORD bits[]{XINPUT_GAMEPAD_A,XINPUT_GAMEPAD_B,XINPUT_GAMEPAD_Y,XINPUT_GAMEPAD_X,
                XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_DOWN,XINPUT_GAMEPAD_DPAD_LEFT,XINPUT_GAMEPAD_DPAD_RIGHT,
                XINPUT_GAMEPAD_START,XINPUT_GAMEPAD_BACK,XINPUT_GAMEPAD_LEFT_SHOULDER,XINPUT_GAMEPAD_RIGHT_SHOULDER,
                0,0,XINPUT_GAMEPAD_LEFT_THUMB,XINPUT_GAMEPAD_RIGHT_THUMB};
            for(std::size_t i=0;i<16;++i)out.padButtons[i]=(p.wButtons&bits[i])!=0;
            out.padButtons[12]=p.bLeftTrigger>30;out.padButtons[13]=p.bRightTrigger>30;
            out.padAxes={p.sThumbLX/32767.f,-p.sThumbLY/32767.f,p.sThumbRX/32767.f,-p.sThumbRY/32767.f};
        }
    }
#else
    if(!inputDisplay)return false;
    ::Window focus{};int revert{};XGetInputFocus(inputDisplay,&focus,&revert);
    out.focused=focus!=None&&focus!=PointerRoot&&focus==inputWindow;
    char keys[32]{};XQueryKeymap(inputDisplay,keys);
    for(std::size_t i=1;i<keycodes.size();++i) {
        const auto code=keycodes[i];
        if(code)out.keyDown[i]=(keys[code>>3]&(1<<(code&7)))!=0;
    }
    ::Window root{},child{};int rx{},ry{},wx{},wy{};unsigned mask{};
    XWindowAttributes attributes{};
    const bool havePointer=XQueryPointer(inputDisplay,inputWindow,&root,&child,&rx,&ry,&wx,&wy,&mask);
    const bool haveWindow=XGetWindowAttributes(inputDisplay,inputWindow,&attributes);
    if(havePointer&&haveWindow) {
        out.mouseValid=true;out.mouseX=float(wx);out.mouseY=float(wy);
        out.mouseCenterX=float(attributes.width/2);
        out.mouseCenterY=float(attributes.height/2);
        out.mouseLeft=(mask&Button1Mask)!=0;
        rawMouseButtons[0]=out.mouseLeft;
    }
    if(xiRawMotion) {
        double dx=0,dy=0;
        while(XPending(inputDisplay)) {
            XEvent event{};
            XNextEvent(inputDisplay,&event);
            if(event.type!=GenericEvent||event.xcookie.extension!=xiOpcode||
               !XGetEventData(inputDisplay,&event.xcookie))continue;
            if(event.xcookie.evtype==XI_RawButtonPress||event.xcookie.evtype==XI_RawButtonRelease) {
                const auto* button=static_cast<const XIRawEvent*>(event.xcookie.data);
                const bool down=event.xcookie.evtype==XI_RawButtonPress;
                if(button->detail==1) rawMouseButtons[0]=down;
                if(event.xcookie.evtype==XI_RawButtonPress&&button->detail==4) rawMouseWheel+=1.f;
                if(event.xcookie.evtype==XI_RawButtonPress&&button->detail==5) rawMouseWheel-=1.f;
            } else if(event.xcookie.evtype==XI_RawMotion) {
                const auto* motion=static_cast<const XIRawEvent*>(event.xcookie.data);
                const double* values=motion->raw_values?motion->raw_values:motion->valuators.values;
                if(values) {
                    int index=0;
                    for(int axis=0;axis<motion->valuators.mask_len*8;++axis) {
                        if(!XIMaskIsSet(motion->valuators.mask,axis))continue;
                        if(axis==0)dx+=values[index];
                        else if(axis==1)dy+=values[index];
                        ++index;
                    }
                }
            }
            XFreeEventData(inputDisplay,&event.xcookie);
        }
        out.mouseRelativeValid=true;
        out.mouseRelDx=static_cast<float>(dx);out.mouseRelDy=static_cast<float>(dy);
        out.mouseLeft=rawMouseButtons[0];out.mouseWheel=rawMouseWheel;rawMouseWheel=0;
    }
    const auto now=std::chrono::steady_clock::now();
    if(gamepadIndex!=padTarget) {
        if(padFd>=0)::close(padFd);
        padFd=-1;clearPadState();padTarget=gamepadIndex;nextScan={};
    }
    if(gamepadIndex>=0&&padFd<0&&now>=nextScan) {
        nextScan=now+std::chrono::seconds(1);openPad(gamepadIndex);
    }
    if(padFd>=0) {
        readPadEvents();
        if(padFd>=0) {
            out.gamepadConnected=true;out.padButtons=padButtons;out.padAxes=padAxes;
        }
    }
#endif
    return true;
}

uint16_t pollHostArrowInput(bool focused) {
#ifdef _WIN32
    static bool previouslyFocused=false;
    constexpr int keys[]{VK_UP,VK_RIGHT,VK_DOWN,VK_LEFT};
    uint16_t mask=0;
    for(unsigned i=0;i<4;++i) {
        const auto state=GetAsyncKeyState(keys[i]);
        if(focused&&((state&0x8000)||(previouslyFocused&&(state&1))))mask|=uint16_t(1u<<(4+i));
    }
    previouslyFocused=focused;
    return mask;
#else
    (void)focused;return 0;
#endif
}
