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
std::array<bool,static_cast<std::size_t>(drakengard::ControlKey::Count)> rawKeyEdges{};
std::array<bool,static_cast<std::size_t>(drakengard::ControlKey::Count)> rawKeyDown{};
int rawVirtualKey(drakengard::ControlKey control) {
    using drakengard::ControlKey;
    const auto index=static_cast<std::size_t>(control);
    if(control>=ControlKey::A&&control<=ControlKey::Z)return 'A'+index-static_cast<std::size_t>(ControlKey::A);
    if(control>=ControlKey::Num0&&control<=ControlKey::Num9)return '0'+index-static_cast<std::size_t>(ControlKey::Num0);
    if(control>=ControlKey::F1&&control<=ControlKey::F12)return VK_F1+index-static_cast<std::size_t>(ControlKey::F1);
    switch(control) {
    case ControlKey::Up:return VK_UP;case ControlKey::Down:return VK_DOWN;
    case ControlKey::Left:return VK_LEFT;case ControlKey::Right:return VK_RIGHT;
    case ControlKey::Enter:return VK_RETURN;case ControlKey::Backspace:return VK_BACK;
    case ControlKey::Tab:return VK_TAB;case ControlKey::Space:return VK_SPACE;
    case ControlKey::Escape:return VK_ESCAPE;case ControlKey::Insert:return VK_INSERT;
    case ControlKey::Delete:return VK_DELETE;case ControlKey::Home:return VK_HOME;
    case ControlKey::End:return VK_END;case ControlKey::PageUp:return VK_PRIOR;
    case ControlKey::PageDown:return VK_NEXT;case ControlKey::Minus:return VK_OEM_MINUS;
    case ControlKey::Equal:return VK_OEM_PLUS;case ControlKey::LeftBracket:return VK_OEM_4;
    case ControlKey::RightBracket:return VK_OEM_6;case ControlKey::Backslash:return VK_OEM_5;
    case ControlKey::Semicolon:return VK_OEM_1;case ControlKey::Apostrophe:return VK_OEM_7;
    case ControlKey::Comma:return VK_OEM_COMMA;case ControlKey::Period:return VK_OEM_PERIOD;
    case ControlKey::Slash:return VK_OEM_2;case ControlKey::Grave:return VK_OEM_3;
    case ControlKey::LeftShift:return VK_LSHIFT;case ControlKey::RightShift:return VK_RSHIFT;
    case ControlKey::LeftCtrl:return VK_LCONTROL;case ControlKey::RightCtrl:return VK_RCONTROL;
    case ControlKey::LeftAlt:return VK_LMENU;case ControlKey::RightAlt:return VK_RMENU;
    default:return 0;
    }
}
LRESULT CALLBACK rawMouseWindowProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_INPUT) {
        RAWINPUT input{};
        UINT size=sizeof(input);
        if(GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam),RID_INPUT,&input,&size,
                           sizeof(RAWINPUTHEADER))==size && input.header.dwType==RIM_TYPEKEYBOARD) {
            {
                auto vk=input.data.keyboard.VKey;
                const auto flags=input.data.keyboard.Flags;
                if(vk==VK_SHIFT)vk=MapVirtualKeyW(input.data.keyboard.MakeCode,MAPVK_VSC_TO_VK_EX);
                else if(vk==VK_CONTROL)vk=(flags&RI_KEY_E0)?VK_RCONTROL:VK_LCONTROL;
                else if(vk==VK_MENU)vk=(flags&RI_KEY_E0)?VK_RMENU:VK_LMENU;
                drakengard::ControlKey key=drakengard::ControlKey::None;
                if(vk>='A'&&vk<='Z')key=static_cast<drakengard::ControlKey>(static_cast<int>(drakengard::ControlKey::A)+vk-'A');
                else if(vk>='0'&&vk<='9')key=static_cast<drakengard::ControlKey>(static_cast<int>(drakengard::ControlKey::Num0)+vk-'0');
                else if(vk>=VK_F1&&vk<=VK_F12)key=static_cast<drakengard::ControlKey>(static_cast<int>(drakengard::ControlKey::F1)+vk-VK_F1);
                else if(vk==VK_UP)key=drakengard::ControlKey::Up;else if(vk==VK_DOWN)key=drakengard::ControlKey::Down;
                else if(vk==VK_LEFT)key=drakengard::ControlKey::Left;else if(vk==VK_RIGHT)key=drakengard::ControlKey::Right;
                else {
                    constexpr std::pair<WORD,drakengard::ControlKey> map[]{
                        {VK_RETURN,drakengard::ControlKey::Enter},{VK_BACK,drakengard::ControlKey::Backspace},
                        {VK_TAB,drakengard::ControlKey::Tab},{VK_SPACE,drakengard::ControlKey::Space},
                        {VK_ESCAPE,drakengard::ControlKey::Escape},{VK_INSERT,drakengard::ControlKey::Insert},
                        {VK_DELETE,drakengard::ControlKey::Delete},{VK_HOME,drakengard::ControlKey::Home},
                        {VK_END,drakengard::ControlKey::End},{VK_PRIOR,drakengard::ControlKey::PageUp},
                        {VK_NEXT,drakengard::ControlKey::PageDown},{VK_OEM_MINUS,drakengard::ControlKey::Minus},
                        {VK_OEM_PLUS,drakengard::ControlKey::Equal},{VK_OEM_4,drakengard::ControlKey::LeftBracket},
                        {VK_OEM_6,drakengard::ControlKey::RightBracket},{VK_OEM_5,drakengard::ControlKey::Backslash},
                        {VK_OEM_1,drakengard::ControlKey::Semicolon},{VK_OEM_7,drakengard::ControlKey::Apostrophe},
                        {VK_OEM_COMMA,drakengard::ControlKey::Comma},{VK_OEM_PERIOD,drakengard::ControlKey::Period},
                        {VK_OEM_2,drakengard::ControlKey::Slash},{VK_OEM_3,drakengard::ControlKey::Grave},
                        {VK_LSHIFT,drakengard::ControlKey::LeftShift},{VK_RSHIFT,drakengard::ControlKey::RightShift},
                        {VK_LCONTROL,drakengard::ControlKey::LeftCtrl},{VK_RCONTROL,drakengard::ControlKey::RightCtrl},
                        {VK_LMENU,drakengard::ControlKey::LeftAlt},{VK_RMENU,drakengard::ControlKey::RightAlt}};
                    for(const auto& [code,control]:map)if(code==vk){key=control;break;}
                }
                if(key!=drakengard::ControlKey::None) {
                    const auto index=static_cast<std::size_t>(key);
                    const bool down=(flags&RI_KEY_BREAK)==0;
                    if(down&&!rawKeyDown[index])rawKeyEdges[index]=true;
                    rawKeyDown[index]=down;
                }
            }
        } else if(input.header.dwType==RIM_TYPEMOUSE) {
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
std::array<bool,static_cast<std::size_t>(drakengard::ControlKey::Count)> rawKeyDown{};
int padFd=-1, padTarget=-1;
std::array<bool,16> padButtons{};
std::array<bool,16> padEdges{};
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
    const std::array<bool,4> old{padButtons[4],padButtons[5],padButtons[6],padButtons[7]};
    padButtons[4]=padKeyDpad[0]||hatY<0;
    padButtons[5]=padKeyDpad[1]||hatY>0;
    padButtons[6]=padKeyDpad[2]||hatX<0;
    padButtons[7]=padKeyDpad[3]||hatX>0;
    for(std::size_t i=0;i<4;++i)padEdges[4+i]|=!old[i]&&padButtons[4+i];
}
void clearPadState() {
    padButtons.fill(false);padAxes.fill(0);padKeyDpad.fill(false);
    padEdges.fill(false);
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
                case BTN_SOUTH: padEdges[0]|=e.value==1;padButtons[0]=e.value!=0; break; case BTN_EAST: padEdges[1]|=e.value==1;padButtons[1]=e.value!=0; break;
                case BTN_NORTH: padEdges[xboxLayout?3:2]|=e.value==1;padButtons[xboxLayout?3:2]=e.value!=0; break;
                case BTN_WEST: padEdges[xboxLayout?2:3]|=e.value==1;padButtons[xboxLayout?2:3]=e.value!=0; break;
                case BTN_DPAD_UP: padEdges[4]|=e.value==1;padKeyDpad[0]=e.value!=0; break; case BTN_DPAD_DOWN: padEdges[5]|=e.value==1;padKeyDpad[1]=e.value!=0; break;
                case BTN_DPAD_LEFT: padEdges[6]|=e.value==1;padKeyDpad[2]=e.value!=0; break; case BTN_DPAD_RIGHT: padEdges[7]|=e.value==1;padKeyDpad[3]=e.value!=0; break;
                case BTN_START:padEdges[8]|=e.value==1;padButtons[8]=e.value!=0;break; case BTN_SELECT:case BTN_BACK:padEdges[9]|=e.value==1;padButtons[9]=e.value!=0;break;
                case BTN_TL:padEdges[10]|=e.value==1;padButtons[10]=e.value!=0;break;case BTN_TR:padEdges[11]|=e.value==1;padButtons[11]=e.value!=0;break;
                case BTN_TL2:padEdges[12]|=e.value==1;triggers[0].digitalDown=e.value!=0;padButtons[12]=triggers[0].down();break;
                case BTN_TR2:padEdges[13]|=e.value==1;triggers[1].digitalDown=e.value!=0;padButtons[13]=triggers[1].down();break;
                case BTN_THUMBL:padEdges[14]|=e.value==1;padButtons[14]=e.value!=0;break;case BTN_THUMBR:padEdges[15]|=e.value==1;padButtons[15]=e.value!=0;break;
                }
                updateDpad();
            } else if(e.type==EV_ABS) {
                constexpr unsigned codes[]{ABS_X,ABS_Y,ABS_RX,ABS_RY};
                for(std::size_t j=0;j<4;++j) if(e.code==codes[j]&&padAbsValid[j]) {
                    padAbs[j].value=e.value;padAxes[j]=normalize(e.value,padAbs[j]);
                }
                constexpr unsigned triggerCodes[]{ABS_Z,ABS_RZ};
                for(std::size_t j=0;j<2;++j) if(e.code==triggerCodes[j]&&triggerAbsValid[j]) {
                    const bool wasDown=triggers[j].down();
                    triggerAbs[j].value=e.value;
                    triggers[j].analogFraction=hostAnalogTriggerFraction(e.value,triggerAbs[j].minimum,triggerAbs[j].maximum);
                    padButtons[12+j]=triggers[j].down();
                    padEdges[12+j]|=!wasDown&&padButtons[12+j];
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
    RAWINPUTDEVICE devices[]{{0x01,0x02,RIDEV_INPUTSINK,rawMouseWindow},
                             {0x01,0x06,RIDEV_INPUTSINK,rawMouseWindow}};
    rawMouseEnabled=RegisterRawInputDevices(devices,2,sizeof(RAWINPUTDEVICE))!=FALSE;
    if(rawMouseEnabled)for(std::size_t i=1;i<rawKeyDown.size();++i) {
        const int key=rawVirtualKey(static_cast<drakengard::ControlKey>(i));
        rawKeyDown[i]=key&&(GetAsyncKeyState(key)&0x8000)!=0;
    }
}
void closeRawMouse() {
    if(rawMouseEnabled) {
        RAWINPUTDEVICE devices[]{{0x01,0x02,RIDEV_REMOVE,nullptr},
                                 {0x01,0x06,RIDEV_REMOVE,nullptr}};
        RegisterRawInputDevices(devices,2,sizeof(RAWINPUTDEVICE));
    }
    rawMouseEnabled=false;
    rawKeyEdges.fill(false);
    rawKeyDown.fill(false);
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
    XISetMask(maskBytes,XI_RawKeyPress);
    XISetMask(maskBytes,XI_RawKeyRelease);
    XISetMask(maskBytes,XI_RawButtonPress);
    XISetMask(maskBytes,XI_RawButtonRelease);
    XIEventMask mask{XIAllMasterDevices,static_cast<int>(sizeof(maskBytes)),maskBytes};
    if(xiSelectEvents(inputDisplay,rootWindow,&mask,1)!=Success)return;
    XFlush(inputDisplay);
    xiRawMotion=true;
    char keys[32]{};
    XQueryKeymap(inputDisplay,keys);
    for(std::size_t i=1;i<keycodes.size();++i) {
        const auto code=keycodes[i];
        if(code)rawKeyDown[i]=(keys[code>>3]&(1<<(code&7)))!=0;
    }
}
void closeRawMouse() {
    xiRawMotion=false;xiQueryVersion=nullptr;xiSelectEvents=nullptr;xiOpcode=-1;
    rawKeyDown.fill(false);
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
        const int key=rawVirtualKey(static_cast<drakengard::ControlKey>(i));
        if(key)out.keyDown[i]=(GetAsyncKeyState(key)&0x8000)!=0;
    }
    // GetAsyncKeyState is state-only; taps between polls are unavailable when Raw Input cannot open.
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
        out.keyDown=rawKeyDown;
        out.keyPressedEdges=rawKeyEdges;
        rawKeyEdges.fill(false);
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
            } else if(event.xcookie.evtype==XI_RawKeyPress||event.xcookie.evtype==XI_RawKeyRelease) {
                const auto* key=static_cast<const XIRawEvent*>(event.xcookie.data);
                const bool down=event.xcookie.evtype==XI_RawKeyPress;
                for(std::size_t i=1;i<keycodes.size();++i)if(keycodes[i]==key->detail) {
                    if(down&&!rawKeyDown[i])out.keyPressedEdges[i]=true;
                    rawKeyDown[i]=down;
                }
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
        out.keyDown=rawKeyDown;
        out.mouseRelativeValid=true;
        out.mouseRelDx=static_cast<float>(dx);out.mouseRelDy=static_cast<float>(dy);
        out.mouseLeft=rawMouseButtons[0];out.mouseWheel=rawMouseWheel;rawMouseWheel=0;
    }
    if(xiRawMotion) {
        // XQueryKeymap reports held state; raw edges retain taps within this poll batch.
        // raw events are drained above, after state sampling.
    }
    const auto now=std::chrono::steady_clock::now();
    if(gamepadIndex!=padTarget) {
        if(padFd>=0)::close(padFd);
        padFd=-1;clearPadState();padTarget=gamepadIndex;nextScan={};
    }
    if(gamepadIndex>=0&&padFd<0&&now>=nextScan) {
        nextScan=now+std::chrono::seconds(1);openPad(gamepadIndex);
    }
    padEdges.fill(false);
    if(padFd>=0) {
        readPadEvents();
        if(padFd>=0) {
            out.gamepadConnected=true;out.padButtons=padButtons;out.padPressedEdges=padEdges;out.padAxes=padAxes;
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
