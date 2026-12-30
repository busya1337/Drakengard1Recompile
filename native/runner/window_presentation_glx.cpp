#ifndef _WIN32
#include "window_presentation_platform.h"

#include <GL/gl.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <X11/Xlib.h>
#include <algorithm>
#include <chrono>
#include <exception>
#include <stdexcept>
#include <string>

namespace drakengard {
namespace {
template<class T> T proc(Display* display, const char* name) {
    auto* value = glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name));
    if (!value) throw std::runtime_error(std::string("OpenGL function unavailable: ") + name);
    return reinterpret_cast<T>(value);
}
using FenceSync = GLsync (*)(GLenum, GLbitfield);
using WaitSync = void (*)(GLsync, GLbitfield, GLuint64);
using DeleteSync = void (*)(GLsync);
using ClientWaitSync = GLenum (*)(GLsync, GLbitfield, GLuint64);
using CreateShader = GLuint (*)(GLenum);
using ShaderSource = void (*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using CompileShader = void (*)(GLuint);
using GetShaderiv = void (*)(GLuint, GLenum, GLint*);
using GetShaderInfoLog = void (*)(GLuint, GLsizei, GLsizei*, GLchar*);
using CreateProgram = GLuint (*)();
using AttachShader = void (*)(GLuint, GLuint);
using LinkProgram = void (*)(GLuint);
using GetProgramiv = void (*)(GLuint, GLenum, GLint*);
using GetProgramInfoLog = void (*)(GLuint, GLsizei, GLsizei*, GLchar*);
using UseProgram = void (*)(GLuint);
using GetUniformLocation = GLint (*)(GLuint, const GLchar*);
using Uniform1i = void (*)(GLint, GLint);
using GenVertexArrays = void (*)(GLsizei, GLuint*);
using BindVertexArray = void (*)(GLuint);
using GenBuffers = void (*)(GLsizei, GLuint*);
using BindBuffer = void (*)(GLenum, GLuint);
using BufferData = void (*)(GLenum, GLsizeiptr, const void*, GLenum);
using EnableVertexAttribArray = void (*)(GLuint);
using VertexAttribPointer = void (*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
using BindFramebuffer = void (*)(GLenum, GLuint);
using ActiveTexture = void (*)(GLenum);
using DrawArrays = void (*)(GLenum, GLint, GLsizei);
struct Api {
    FenceSync fence{}; WaitSync wait{}; DeleteSync del{}; ClientWaitSync clientWait{};
    CreateShader createShader{}; ShaderSource shaderSource{}; CompileShader compileShader{};
    GetShaderiv getShader{}; GetShaderInfoLog shaderLog{};
    CreateProgram createProgram{}; AttachShader attach{}; LinkProgram link{};
    GetProgramiv getProgram{}; GetProgramInfoLog programLog{};
    UseProgram use{}; GetUniformLocation uniformLocation{}; Uniform1i uniform1i{};
    GenVertexArrays genArrays{}; BindVertexArray bindArray{}; GenBuffers genBuffers{};
    BindBuffer bindBuffer{}; BufferData bufferData{}; EnableVertexAttribArray enableAttrib{};
    VertexAttribPointer attribPointer{};
    BindFramebuffer bindFramebuffer{}; ActiveTexture activeTexture{}; DrawArrays drawArrays{};
    void load(Display* d) {
#define LOAD(member, type, name) member = proc<type>(d, name)
        LOAD(fence,FenceSync,"glFenceSync"); LOAD(wait,WaitSync,"glWaitSync");
        LOAD(del,DeleteSync,"glDeleteSync"); LOAD(clientWait,ClientWaitSync,"glClientWaitSync");
        LOAD(createShader,CreateShader,"glCreateShader"); LOAD(shaderSource,ShaderSource,"glShaderSource");
        LOAD(compileShader,CompileShader,"glCompileShader"); LOAD(getShader,GetShaderiv,"glGetShaderiv");
        LOAD(shaderLog,GetShaderInfoLog,"glGetShaderInfoLog"); LOAD(createProgram,CreateProgram,"glCreateProgram");
        LOAD(attach,AttachShader,"glAttachShader"); LOAD(link,LinkProgram,"glLinkProgram");
        LOAD(getProgram,GetProgramiv,"glGetProgramiv"); LOAD(programLog,GetProgramInfoLog,"glGetProgramInfoLog");
        LOAD(use,UseProgram,"glUseProgram"); LOAD(uniformLocation,GetUniformLocation,"glGetUniformLocation");
        LOAD(uniform1i,Uniform1i,"glUniform1i"); LOAD(genArrays,GenVertexArrays,"glGenVertexArrays");
        LOAD(bindArray,BindVertexArray,"glBindVertexArray"); LOAD(genBuffers,GenBuffers,"glGenBuffers");
        LOAD(bindBuffer,BindBuffer,"glBindBuffer"); LOAD(bufferData,BufferData,"glBufferData");
        LOAD(enableAttrib,EnableVertexAttribArray,"glEnableVertexAttribArray");
        LOAD(attribPointer,VertexAttribPointer,"glVertexAttribPointer");
        LOAD(bindFramebuffer,BindFramebuffer,"glBindFramebuffer"); LOAD(activeTexture,ActiveTexture,"glActiveTexture");
        LOAD(drawArrays,DrawArrays,"glDrawArrays");
#undef LOAD
    }
};
GLuint shader(Api& a, GLenum kind, const char* source) {
    const GLuint id = a.createShader(kind);
    a.shaderSource(id, 1, &source, nullptr); a.compileShader(id);
    GLint ok{}; a.getShader(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLchar log[2048]{}; a.shaderLog(id, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("Window blitter shader failed: ") + log);
    }
    return id;
}
}

struct WindowPresentation::Native::Impl {
    Display* mainDisplay{};
    GLXDrawable window{};
    GLXContext mainContext{}, workerContext{};
    GLXPbuffer pbuffer{};
    Api api;
    GLuint program{}, vao{}, vbo{};
};

void WindowPresentation::Native::start() {
    impl = new Impl;
    auto& p = *impl;
    p.mainDisplay = glXGetCurrentDisplay();
    p.mainContext = glXGetCurrentContext();
    p.window = glXGetCurrentDrawable();
    if (!p.mainDisplay || !p.mainContext || !p.window) throw std::runtime_error("Raylib GLX context is not current");
    int configId{};
    if (glXQueryContext(p.mainDisplay,p.mainContext,GLX_FBCONFIG_ID,&configId)!=Success)
        throw std::runtime_error("Cannot query raylib GLX framebuffer config");
    const int attrs[]{GLX_FBCONFIG_ID,configId,GLX_DRAWABLE_TYPE,GLX_PBUFFER_BIT|GLX_WINDOW_BIT,GLX_RENDER_TYPE,GLX_RGBA_BIT,None};
    int count{}; auto* configs=glXChooseFBConfig(p.mainDisplay,DefaultScreen(p.mainDisplay),attrs,&count);
    if (!configs||!count) { if(configs)XFree(configs); throw std::runtime_error("No shared GLX framebuffer config"); }
    const auto config=configs[0]; XFree(configs);
    const int pbAttrs[]{GLX_PBUFFER_WIDTH,1,GLX_PBUFFER_HEIGHT,1,None};
    p.pbuffer=glXCreatePbuffer(p.mainDisplay,config,pbAttrs);
    if (!p.pbuffer || !glXMakeCurrent(p.mainDisplay,p.pbuffer,p.mainContext))
        throw std::runtime_error("Cannot move raylib GLX context to presentation pbuffer");
    using Create=GLXContext(*)(Display*,GLXFBConfig,GLXContext,Bool,const int*);
    auto create=proc<Create>(p.mainDisplay,"glXCreateContextAttribsARB");
    const int contextAttrs[]{GLX_CONTEXT_MAJOR_VERSION_ARB,3,GLX_CONTEXT_MINOR_VERSION_ARB,3,
        GLX_CONTEXT_PROFILE_MASK_ARB,GLX_CONTEXT_CORE_PROFILE_BIT_ARB,None};
    p.workerContext=create(p.mainDisplay,config,p.mainContext,True,contextAttrs);
    if(!p.workerContext) throw std::runtime_error("Cannot create shared worker GLX context");
    p.api.load(p.mainDisplay);
}

void WindowPresentation::Native::makeWorkerCurrent() {
    auto& p=*impl;
    if(!glXMakeCurrent(p.mainDisplay,p.window,p.workerContext))
        throw std::runtime_error("Cannot bind worker GLX context to window");
    static constexpr char vs[]="#version 330 core\nlayout(location=0) in vec2 p;layout(location=1) in vec2 t;out vec2 uv;void main(){gl_Position=vec4(p,0,1);uv=t;}";
    static constexpr char fs[]="#version 330 core\nin vec2 uv;out vec4 c;uniform sampler2D image;void main(){c=texture(image,uv);}";
    const auto v=shader(p.api,GL_VERTEX_SHADER,vs), f=shader(p.api,GL_FRAGMENT_SHADER,fs);
    p.program=p.api.createProgram();p.api.attach(p.program,v);p.api.attach(p.program,f);p.api.link(p.program);
    GLint ok{};p.api.getProgram(p.program,GL_LINK_STATUS,&ok);
    if(!ok){GLchar log[2048]{};p.api.programLog(p.program,sizeof(log),nullptr,log);throw std::runtime_error(std::string("Window blitter link failed: ")+log);}
    static constexpr float data[]{-1,-1,0,0, 1,-1,1,0, -1,1,0,1, 1,1,1,1};
    p.api.genArrays(1,&p.vao);p.api.bindArray(p.vao);p.api.genBuffers(1,&p.vbo);p.api.bindBuffer(GL_ARRAY_BUFFER,p.vbo);
    p.api.bufferData(GL_ARRAY_BUFFER,sizeof(data),data,GL_STATIC_DRAW);
    p.api.enableAttrib(0);p.api.attribPointer(0,2,GL_FLOAT,GL_FALSE,4*sizeof(float),nullptr);
    p.api.enableAttrib(1);p.api.attribPointer(1,2,GL_FLOAT,GL_FALSE,4*sizeof(float),reinterpret_cast<void*>(2*sizeof(float)));
    p.api.use(p.program);p.api.uniform1i(p.api.uniformLocation(p.program,"image"),0);
}
void WindowPresentation::Native::releaseWorker() noexcept {
    if(impl&&impl->mainDisplay)glXMakeCurrent(impl->mainDisplay,None,nullptr);
}
void WindowPresentation::Native::stop() noexcept {
    if(!impl)return;auto& p=*impl;
    if(p.mainDisplay&&p.mainContext&&p.window&&!glXMakeCurrent(p.mainDisplay,p.window,p.mainContext))
        std::terminate();
    if(p.workerContext&&p.mainDisplay)glXDestroyContext(p.mainDisplay,p.workerContext);
    if(p.pbuffer&&p.mainDisplay)glXDestroyPbuffer(p.mainDisplay,p.pbuffer);
    delete impl;impl=nullptr;
}
void* WindowPresentation::Native::fence(){return impl->api.fence(GL_SYNC_GPU_COMMANDS_COMPLETE,0);}
void WindowPresentation::Native::flush(){glFlush();}
void WindowPresentation::Native::waitFence(void* f){impl->api.wait(static_cast<GLsync>(f),0,GL_TIMEOUT_IGNORED);}
void WindowPresentation::Native::deleteFence(void* f){impl->api.del(static_cast<GLsync>(f));}
void WindowPresentation::Native::blit(uint64_t texture,int width,int height){
    auto& p=*impl;p.api.bindFramebuffer(GL_FRAMEBUFFER,0);glViewport(0,0,std::max(width,0),std::max(height,0));
    glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    if(width>0&&height>0){p.api.use(p.program);p.api.bindArray(p.vao);p.api.activeTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(texture));p.api.drawArrays(GL_TRIANGLE_STRIP,0,4);}
    const auto done=p.api.fence(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    while(p.api.clientWait(done,GL_SYNC_FLUSH_COMMANDS_BIT,1'000'000'000ull)==GL_TIMEOUT_EXPIRED){}
    p.api.del(done);
}
void WindowPresentation::Native::swap(){glXSwapBuffers(impl->mainDisplay,impl->window);}
uint64_t WindowPresentation::Native::nowNs() const {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}
#endif
