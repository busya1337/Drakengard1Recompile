#ifdef _WIN32
#include "window_presentation_platform.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <stdexcept>
#include <string>

namespace drakengard {
namespace {
template<class T> T proc(const char* name) {
    auto p=wglGetProcAddress(name);
    if(!p||p==reinterpret_cast<PROC>(1)||p==reinterpret_cast<PROC>(2)||
       p==reinterpret_cast<PROC>(3)||p==reinterpret_cast<PROC>(-1))
        p=GetProcAddress(GetModuleHandleW(L"opengl32.dll"),name);
    if(!p)
        throw std::runtime_error(std::string("OpenGL function unavailable: ")+name);
    return reinterpret_cast<T>(p);
}
#define GLPROC(type,name) using name##Fn=type; name##Fn name=proc<name##Fn>(#name)
struct Api {
    GLPROC(GLsync(APIENTRY*)(GLenum,GLbitfield),glFenceSync);
    GLPROC(void(APIENTRY*)(GLsync,GLbitfield,unsigned long long),glWaitSync);
    GLPROC(void(APIENTRY*)(GLsync),glDeleteSync);
    GLPROC(GLenum(APIENTRY*)(GLsync,GLbitfield,unsigned long long),glClientWaitSync);
    GLPROC(GLuint(APIENTRY*)(GLenum),glCreateShader);
    GLPROC(void(APIENTRY*)(GLuint,GLsizei,const char*const*,const GLint*),glShaderSource);
    GLPROC(void(APIENTRY*)(GLuint),glCompileShader);
    GLPROC(void(APIENTRY*)(GLuint,GLenum,GLint*),glGetShaderiv);
    GLPROC(GLuint(APIENTRY*)(),glCreateProgram);
    GLPROC(void(APIENTRY*)(GLuint,GLuint),glAttachShader);
    GLPROC(void(APIENTRY*)(GLuint),glLinkProgram);
    GLPROC(void(APIENTRY*)(GLuint,GLenum,GLint*),glGetProgramiv);
    GLPROC(void(APIENTRY*)(GLuint),glUseProgram);
    GLPROC(GLint(APIENTRY*)(GLuint,const char*),glGetUniformLocation);
    GLPROC(void(APIENTRY*)(GLint,GLint),glUniform1i);
    GLPROC(void(APIENTRY*)(GLsizei,GLuint*),glGenVertexArrays);
    GLPROC(void(APIENTRY*)(GLuint),glBindVertexArray);
    GLPROC(void(APIENTRY*)(GLsizei,GLuint*),glGenBuffers);
    GLPROC(void(APIENTRY*)(GLenum,GLuint),glBindBuffer);
    GLPROC(void(APIENTRY*)(GLenum,std::ptrdiff_t,const void*,GLenum),glBufferData);
    GLPROC(void(APIENTRY*)(GLuint),glEnableVertexAttribArray);
    GLPROC(void(APIENTRY*)(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*),glVertexAttribPointer);
    GLPROC(void(APIENTRY*)(GLenum,GLuint),glBindFramebuffer);
    GLPROC(void(APIENTRY*)(GLenum),glActiveTexture);
    GLPROC(void(APIENTRY*)(GLenum,GLint,GLsizei),glDrawArrays);
};
#undef GLPROC
}
struct WindowPresentation::Native::Impl {
    HWND window{}, offscreen{};
    HDC mainDc{}, offscreenDc{}, workerDc{};
    HGLRC mainContext{}, workerContext{};
    Api* api{};
    GLuint program{},vao{},vbo{};
};
void WindowPresentation::Native::start() {
    impl=new Impl;auto& p=*impl;
    p.mainDc=wglGetCurrentDC();p.mainContext=wglGetCurrentContext();
    p.window=p.mainDc?WindowFromDC(p.mainDc):nullptr;
    if(!p.window||!p.mainContext)throw std::runtime_error("Raylib WGL context is not current");
    const int format=GetPixelFormat(p.mainDc);PIXELFORMATDESCRIPTOR descriptor{};
    DescribePixelFormat(p.mainDc,format,sizeof(descriptor),&descriptor);
    static constexpr char offscreenClass[]="DrakengardPresentationOffscreen";
    WNDCLASSA wc{};wc.style=CS_OWNDC;wc.lpfnWndProc=DefWindowProcA;
    wc.hInstance=GetModuleHandleA(nullptr);wc.lpszClassName=offscreenClass;
    if(!RegisterClassA(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Cannot register WGL offscreen window class");
    p.offscreen=CreateWindowExA(0,offscreenClass,"",WS_POPUP,0,0,1,1,nullptr,nullptr,wc.hInstance,nullptr);
    if(!p.offscreen)throw std::runtime_error("Cannot create WGL offscreen window");
    p.offscreenDc=GetDC(p.offscreen);
    if(!SetPixelFormat(p.offscreenDc,format,&descriptor))throw std::runtime_error("Cannot set offscreen WGL pixel format");
    using Create=HGLRC(WINAPI*)(HDC,HGLRC,const int*);
    auto create=proc<Create>("wglCreateContextAttribsARB");
    const int attrs[]{0x2091,3,0x2092,3,0x9126,1,0};
    p.workerDc=GetDC(p.window);if(GetPixelFormat(p.workerDc)==0&&!SetPixelFormat(p.workerDc,format,&descriptor))
        throw std::runtime_error("Cannot set window WGL pixel format");
    p.workerContext=create(p.workerDc,p.mainContext,attrs);
    if(!p.workerContext)throw std::runtime_error("Cannot create shared worker WGL context");
    if(!wglMakeCurrent(p.offscreenDc,p.mainContext))throw std::runtime_error("Cannot move raylib WGL context offscreen");
    p.api=new Api;
}
void WindowPresentation::Native::makeWorkerCurrent() {
    auto& p=*impl;if(!wglMakeCurrent(p.workerDc,p.workerContext))throw std::runtime_error("Cannot bind worker WGL context");
    static constexpr char vs[]="#version 330 core\nlayout(location=0) in vec2 p;layout(location=1) in vec2 t;out vec2 uv;void main(){gl_Position=vec4(p,0,1);uv=t;}";
    static constexpr char fs[]="#version 330 core\nin vec2 uv;out vec4 c;uniform sampler2D image;void main(){c=texture(image,uv);}";
    auto compile=[&](GLenum kind,const char* src){auto id=p.api->glCreateShader(kind);p.api->glShaderSource(id,1,&src,nullptr);p.api->glCompileShader(id);GLint ok{};p.api->glGetShaderiv(id,GL_COMPILE_STATUS,&ok);if(!ok)throw std::runtime_error("WGL presentation shader compile failed");return id;};
    p.program=p.api->glCreateProgram();p.api->glAttachShader(p.program,compile(GL_VERTEX_SHADER,vs));
    p.api->glAttachShader(p.program,compile(GL_FRAGMENT_SHADER,fs));p.api->glLinkProgram(p.program);
    GLint ok{};p.api->glGetProgramiv(p.program,GL_LINK_STATUS,&ok);if(!ok)throw std::runtime_error("WGL presentation shader link failed");
    static constexpr float data[]{-1,-1,0,0,1,-1,1,0,-1,1,0,1,1,1,1,1};
    p.api->glGenVertexArrays(1,&p.vao);p.api->glBindVertexArray(p.vao);p.api->glGenBuffers(1,&p.vbo);
    p.api->glBindBuffer(GL_ARRAY_BUFFER,p.vbo);p.api->glBufferData(GL_ARRAY_BUFFER,sizeof(data),data,GL_STATIC_DRAW);
    p.api->glEnableVertexAttribArray(0);p.api->glVertexAttribPointer(0,2,GL_FLOAT,FALSE,4*sizeof(float),nullptr);
    p.api->glEnableVertexAttribArray(1);p.api->glVertexAttribPointer(1,2,GL_FLOAT,FALSE,4*sizeof(float),reinterpret_cast<void*>(2*sizeof(float)));
    p.api->glUseProgram(p.program);p.api->glUniform1i(p.api->glGetUniformLocation(p.program,"image"),0);
}
void WindowPresentation::Native::releaseWorker() noexcept {if(impl)wglMakeCurrent(nullptr,nullptr);}
void WindowPresentation::Native::stop() noexcept {
    if(!impl)return;auto& p=*impl;if(p.mainDc&&p.mainContext&&!wglMakeCurrent(p.mainDc,p.mainContext))
        std::terminate();
    if(p.workerContext)wglDeleteContext(p.workerContext);if(p.workerDc&&p.window)ReleaseDC(p.window,p.workerDc);
    if(p.offscreenDc&&p.offscreen)ReleaseDC(p.offscreen,p.offscreenDc);if(p.offscreen)DestroyWindow(p.offscreen);
    delete p.api;delete impl;impl=nullptr;
}
void* WindowPresentation::Native::fence(){return impl->api->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);}
void WindowPresentation::Native::flush(){glFlush();}
void WindowPresentation::Native::waitFence(void*f){impl->api->glWaitSync(static_cast<GLsync>(f),0,GL_TIMEOUT_IGNORED);}
void WindowPresentation::Native::deleteFence(void*f){impl->api->glDeleteSync(static_cast<GLsync>(f));}
void WindowPresentation::Native::blit(uint64_t texture,int width,int height){
    auto&p=*impl;p.api->glBindFramebuffer(GL_FRAMEBUFFER,0);glViewport(0,0,std::max(0,width),std::max(0,height));
    glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    if(width>0&&height>0){p.api->glUseProgram(p.program);p.api->glBindVertexArray(p.vao);p.api->glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(texture));p.api->glDrawArrays(GL_TRIANGLE_STRIP,0,4);}
    auto done=p.api->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    while(p.api->glClientWaitSync(done,GL_SYNC_FLUSH_COMMANDS_BIT,1'000'000'000ull)==GL_TIMEOUT_EXPIRED){}
    p.api->glDeleteSync(done);
}
void WindowPresentation::Native::swap(){SwapBuffers(impl->workerDc);}
uint64_t WindowPresentation::Native::nowNs()const{return std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
}
#endif
