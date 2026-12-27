#pragma once
namespace drakengard::gpu_detail {
inline constexpr char shader[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) buffer Memory {uint mem[];};
layout(std430,binding=1) readonly buffer Commands {uint data[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=3) readonly buffer TileTable {uint tiles[];};
layout(std430,binding=4) readonly buffer TileIndices {uint indices[];};
layout(std430,binding=5) buffer ShadowColor {uint shadowColor[];};
layout(std430,binding=6) buffer ShadowDepth {uint shadowDepth[];};
layout(std430,binding=7) buffer ShadowMask {uint shadowMask[];};
layout(location=0) uniform uint start;
layout(location=1) uniform uint count;
layout(location=2) uniform uint originPacked;
layout(location=3) uniform uint tileInfo;
layout(location=4) uniform uint tileTableBase;
layout(location=5) uniform uint shadowMode;
layout(location=6) uniform uint shadowWidth;
uint D(uint b,int i){return data[b+uint(i)];}
int K(uint b,int i){return int(D(b,i));}
float F(uint b,int i){return uintBitsToFloat(D(b,i));}
ivec4 rgba(uint v){return ivec4((uvec4(v)>>uvec4(0,8,16,24))&255u);}
uint packColor(ivec4 a){return uint(a.x)|(uint(a.y)<<8)|(uint(a.z)<<16)|(uint(a.w)<<24);}
ivec4 expand16(uint v){return ivec4((v&31u)<<3,(v>>2)&248u,(v>>7)&248u,(v>>8)&128u);}
bool narrow(int p){return (p&2)!=0 && (p<16||p>=48);}
uint addr(int p,uint base,int bw,ivec2 xy){
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(narrow(p)){h=64;off=((p&8)!=0)?6144:2048;}
    uint a=tab[off+(xy.y&(h-1))*w+(xy.x&(w-1))];
    if(p>=48)a^=49152u;
    return (base*2048u+uint((xy.y/h)*(bw*64/w)+xy.x/w)*65536u+a)&33554431u;
}
void putHalf(uint a,uint v){
    uint index=a>>5,sh=a&16u,old=mem[index],desired;
    do{
        desired=(old&~(65535u<<sh))|((v&65535u)<<sh);
        uint previous=atomicCompSwap(mem[index],old,desired);
        if(previous==old)break;
        old=previous;
    }while(true);
}
int wrapCoord(int x,int n,int mode,int lo,int hi){
    if(mode==0)return x&(n-1);
    if(mode==1)return clamp(x,0,n-1);
    if(mode==2)return clamp(x,lo,max(lo,hi));
    return (x&lo)|hi;
}
struct TextureConfig{
    uint command;int psm;uint base;int bw,width,height,modeU,modeV,minU,maxU,minV,maxV;
    int texa0,texa1,texa2;bool palette,narrowFormat,linear,alphaFix;
    int addrW,addrH,addrOff,addrStride;uint addrBase,addrXor,readShift,readMask;
};
TextureConfig loadTexture(uint b){
    TextureConfig c;
    int textureFlags=K(b,17),p=K(b,14);
    c.command=b;c.psm=p;c.base=D(b,12);c.bw=K(b,13);
    c.width=K(b,15);c.height=K(b,16);
    c.modeU=textureFlags&3;c.modeV=(textureFlags>>2)&3;
    c.minU=K(b,18);c.maxU=K(b,19);c.minV=K(b,20);c.maxV=K(b,21);
    c.texa0=K(b,24);c.texa1=K(b,23);c.texa2=K(b,22);
    c.palette=p>=16&&p<48;
    c.narrowFormat=narrow(p);c.linear=K(b,25)!=0;
    c.alphaFix=p==1||p==2||p==10;
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(c.narrowFormat){h=64;off=((p&8)!=0)?6144:2048;}
    c.addrW=w;c.addrH=h;c.addrOff=off;c.addrStride=c.bw*64/w;
    c.addrBase=c.base*2048u;c.addrXor=p>=48?49152u:0u;
    c.readShift=(p==27||p==36)?24u:(p==44?28u:0u);
    if(p==19||p==27)c.readMask=255u;
    else if(p==20||p==36||p==44)c.readMask=15u;
    else if(c.narrowFormat)c.readMask=65535u;
    else c.readMask=(p&1)!=0?16777215u:0xffffffffu;
    return c;
}
uint configAddr(TextureConfig c,ivec2 t){
    uint a=tab[c.addrOff+(t.y&(c.addrH-1))*c.addrW+(t.x&(c.addrW-1))]^c.addrXor;
    return (c.addrBase+uint((t.y/c.addrH)*c.addrStride+t.x/c.addrW)*65536u+a)&33554431u;
}
ivec4 texelAt(TextureConfig c,ivec2 t){
    uint a=configAddr(c,t);
    uint word=mem[a>>5];
    if(c.psm==0)return rgba(word);
    if(c.psm==19)return rgba(D(c.command,64+int((word>>(a&31u))&255u)));
    if(c.psm==20)return rgba(D(c.command,64+int((word>>(a&31u))&15u)));
    uint v=c.psm==1?(word&0x00ffffffu):((word>>(a&31u)>>c.readShift)&c.readMask);
    if(c.palette)return rgba(D(c.command,64+int(v&255u)));
    ivec4 px=c.narrowFormat?expand16(v):rgba(v);
    if(c.alphaFix)px.w=px.w!=0?c.texa1:(c.texa0!=0&&all(equal(px.xyz,ivec3(0)))?0:c.texa2);
    return px;
}
int wrapU(TextureConfig c,int x){return wrapCoord(x,c.width,c.modeU,c.minU,c.maxU);}
int wrapV(TextureConfig c,int y){return wrapCoord(y,c.height,c.modeV,c.minV,c.maxV);}
ivec4 textureTexel(TextureConfig c,ivec2 t){return texelAt(c,ivec2(wrapU(c,t.x),wrapV(c,t.y)));}
ivec4 sampleTexture(TextureConfig c,vec2 uv){
    if(!c.linear)return textureTexel(c,ivec2(uv));
    vec2 p=uv-0.5;
    ivec2 i=ivec2(floor(p));
    vec2 d=fract(p);
    int x0=wrapU(c,i.x),y0=wrapV(c,i.y);
    if(d.x==0.0&&d.y==0.0)return texelAt(c,ivec2(x0,y0));
    int x1=wrapU(c,i.x+1),y1=wrapV(c,i.y+1);
    if(d.x==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x0,y1))),d.y)+0.5);
    if(d.y==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x)+0.5);
    return ivec4(mix(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x),
                     mix(vec4(texelAt(c,ivec2(x0,y1))),vec4(texelAt(c,ivec2(x1,y1))),d.x),d.y)+0.5);
}
ivec4 filtered(uint b,vec2 uv){return sampleTexture(loadTexture(b),uv);}
bool passTest(int a,int b,int test){
    if(test<2)return test==1;
    if(test<4)return test==2?a<b:a<=b;
    if(test<6)return test==4?a==b:a>=b;
    return test==6?a>b:a!=b;
}
int pickRGB(int sel,int src,int dst){return sel==0?src:sel==1?dst:0;}
ivec4 combineTexture(uint b,ivec4 col,ivec4 s){
    int mode=K(b,28)&3;
    bool tcc=(K(b,28)&4)!=0;
    ivec4 outc=s;
    if(mode==0){
        outc.rgb=clamp((s.rgb*col.rgb)>>7,0,255);
        outc.a=tcc?clamp((s.a*col.a)>>7,0,255):col.a;
    }else if(mode==1){
        outc.a=tcc?s.a:col.a;
    }else if(mode==2){
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?clamp(s.a+col.a,0,255):col.a;
    }else{
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?s.a:col.a;
    }
    return outc;
}
uint framebufferRGBA(int fp,uint rawColor){
    if(fp==2||fp==10)return packColor(expand16(rawColor));
    if(fp==1)return (rawColor&0x00ffffffu)|0x80000000u;
    return rawColor;
}
void localWritePixel(uint b,ivec2 xy,ivec4 src,uint z,int fog,
                     int fp,int zp,uint colorAddr,uint depthAddr,
                     inout uint rawColor,inout uint rawDepth,
                     inout bool touchedColor,inout bool touchedDepth){
    int flags=K(b,26);
    if((flags&64)!=0){
        int f=clamp(fog,0,255),inverseFog=255-f;
        ivec3 fc=rgba(D(b,29)).rgb;
        src.rgb=((src.rgb*f)>>8)+((fc*inverseFog)>>8);
    }
    int test=K(b,8),fail=0;
    bool pass=(test&1)==0||passTest(src.a,(test>>4)&255,(test>>1)&7);
    bool writeRgb=true,writeAlpha=true,writeDepth=true;
    if(!pass){
        fail=(test>>12)&3;
        if(fail==0)return;
        if(fail==1)writeDepth=false;
        else if(fail==2){writeRgb=false;writeAlpha=false;}
        else{writeDepth=false;if(fp==0)writeAlpha=false;}
    }
    if(!writeRgb&&!writeAlpha&&!writeDepth)return;
    bool preserveDestinationAlpha=writeRgb&&!writeAlpha&&fp==0;
    bool destinationAlphaTestNeedsRead=(test&16384)!=0&&(fp==0||fp==2||fp==10);
    uint fbrgba=0;
    if(destinationAlphaTestNeedsRead)fbrgba=framebufferRGBA(fp,rawColor);
    if((test&16384)!=0){
        int datm=(test>>15)&1;
        bool datePass=true;
        if(fp==0)datePass=int((rawColor>>31)&1u)==datm;
        else if(fp==2||fp==10)datePass=int((rawColor>>15)&1u)==datm;
        if(!datePass)return;
    }
    int zt=(test>>17)&3;
    if(zt==0||(zt==2&&z<rawDepth)||(zt==3&&z<=rawDepth))return;
    if(writeRgb||writeAlpha){
        bool frmw=destinationAlphaTestNeedsRead||
            ((flags&2)!=0)||D(b,5)!=0u||preserveDestinationAlpha;
        if(frmw&&!destinationAlphaTestNeedsRead)fbrgba=framebufferRGBA(fp,rawColor);
        ivec4 dst=rgba(fbrgba);
        ivec3 sourceRgb=src.rgb;
        if((flags&2)!=0){
            if(!((flags&4)!=0&&(src.a&128)==0)){
                int alphaReg=K(b,9);
                int asel=alphaReg&3,bsel=(alphaReg>>2)&3,csel=(alphaReg>>4)&3,dsel=(alphaReg>>6)&3;
                int cAlpha=csel==0?src.a:csel==1?dst.a:K(b,10);
                ivec3 blended;
                if((alphaReg&255)==0x44){
                    blended=(((sourceRgb-dst.rgb)*src.a)>>7)+dst.rgb;
                }else{
                    blended=(((ivec3(pickRGB(asel,sourceRgb.r,dst.r),pickRGB(asel,sourceRgb.g,dst.g),pickRGB(asel,sourceRgb.b,dst.b))-
                               ivec3(pickRGB(bsel,sourceRgb.r,dst.r),pickRGB(bsel,sourceRgb.g,dst.g),pickRGB(bsel,sourceRgb.b,dst.b)))*cAlpha)>>7)+
                             ivec3(pickRGB(dsel,sourceRgb.r,dst.r),pickRGB(dsel,sourceRgb.g,dst.g),pickRGB(dsel,sourceRgb.b,dst.b));
                }
                src.rgb=(flags&8)!=0?clamp(blended,0,255):(blended&255);
            }
        }
        if(writeAlpha&&(flags&16)!=0&&fp!=1)src.a|=128;
        uint pixel=packColor(src);
        if(D(b,5)!=0u)pixel=(pixel&~D(b,5))|(fbrgba&D(b,5));
        if(preserveDestinationAlpha)pixel=(pixel&0x00ffffffu)|(fbrgba&0xff000000u);
        if(fp==2||fp==10)
            pixel=((pixel>>3)&31u)|((pixel>>6)&992u)|((pixel>>9)&31744u)|((pixel>>16)&32768u);
        if(fp==2||fp==10)rawColor=pixel&65535u;
        else if(fp==1)rawColor=(rawColor&0xff000000u)|(pixel&0x00ffffffu);
        else rawColor=pixel;
        touchedColor=true;
    }
    if(writeDepth&&D(b,11)==0u){
        if(zp==50||zp==58)rawDepth=z&65535u;
        else if(zp==49)rawDepth=z&0x00ffffffu;
        else rawDepth=z;
        touchedDepth=true;
    }
}
vec2 pos(uint b,int i){return vec2(F(b,i),F(b,i+1));}
vec3 stq(uint b,int i){return vec3(F(b,i+4),F(b,i+5),F(b,i+6));}
void main(){
    ivec2 origin=ivec2(int(originPacked&0xffffu),int(originPacked>>16u));
    ivec2 xy=origin+ivec2(gl_GlobalInvocationID.xy);
    int fp=K(start,4),zp=K(start,7);
    if(shadowMode==1u&&(xy.x<0||xy.y<0||uint(xy.x)>=shadowWidth||uint(xy.y)>=512u))return;
    uint fbBase=D(start,2),fbw=D(start,3),zBase=D(start,6);
    uint colorAddr=addr(fp,fbBase,int(fbw),xy),depthAddr=addr(zp,zBase,int(fbw),xy);
    uint drkListOff=0u,drkListCnt=count;
    bool drkSequential=(tileInfo&0x80000000u)!=0u;
    if(!drkSequential){
        int drkTx=int(xy.x>>5)-int(tileInfo&0xFFu);
        int drkTy=int(xy.y>>5)-int((tileInfo>>8u)&0xFFu);
        uint drkCellsW=(tileInfo>>16u)&0xFFu;
        uint drkEntry=(tileTableBase+uint(drkTy)*drkCellsW+uint(drkTx))*2u;
        drkListOff=tiles[drkEntry];
        drkListCnt=tiles[drkEntry+1u];
        drkListCnt=min(drkListCnt,count);
    }
    uint sampleCount=shadowMode==1u?4u:1u;
    bool anySampleTouchedColor=false,anySampleTouchedDepth=false;
    for(uint sampleIndex=0u;sampleIndex<sampleCount;sampleIndex++){
    uint sx=sampleIndex&1u,sy=sampleIndex>>1u;
    uint shadowIdx=(((uint(xy.y)*2u+sy)*(shadowWidth*2u))+(uint(xy.x)*2u+sx));
    bool loaded=shadowMode==1u,touchedColor=false,touchedDepth=false;
    uint rawColor=shadowMode==1u?shadowColor[shadowIdx]:0u;
    uint rawDepth=shadowMode==1u?shadowDepth[shadowIdx]:0u;
    for(uint j=0;j<drkListCnt;j++){
        uint drkIndex=drkSequential?j:indices[drkListOff+j];
        uint b=start+drkIndex*320u;
        if(xy.x<K(b,0)||xy.y<K(b,1)||xy.x>K(b,30)||xy.y>K(b,31))continue;
        if(!loaded){
            uint cv=mem[colorAddr>>5],dv=mem[depthAddr>>5];
            rawColor=(fp==2||fp==10)?((cv>>(colorAddr&31u))&65535u):cv;
            rawDepth=(zp==50||zp==58)?((dv>>(depthAddr&31u))&65535u):
                     zp==49?(dv&0x00ffffffu):dv;
            loaded=true;
        }
        int typ=K(b,27),flags=K(b,26);
        ivec4 col;
        uint z;
        int fog;
        vec3 w=vec3(1,0,0);
        vec2 uv=vec2(0);
        bool textured=(flags&1)!=0&&typ!=0&&typ!=1&&typ!=2;
        if(typ==6){
            vec2 a=pos(b,32),v1=pos(b,40);
                vec2 p=shadowMode==1u?vec2(xy)+vec2((float(sx)+0.5)/2.0,(float(sy)+0.5)/2.0):vec2(xy)+0.5;
            vec2 t=(p-min(a,v1))/max(abs(v1-a),vec2(1));
            uv=mix(stq(b,32).xy,stq(b,40).xy,t);
            col=rgba(D(b,43));z=D(b,42);fog=int(D(b,47));
            w=vec3(0,1,0);
        }else if(typ==0){
            col=rgba(D(b,35));z=D(b,34);fog=int(D(b,39));
        }else if(typ==1||typ==2){
            vec2 a=pos(b,32),v1=pos(b,40);
            int x0=int(a.x),y0=int(a.y),x1=int(v1.x),y1=int(v1.y);
            int dx=abs(x1-x0),dy=abs(y1-y0);
            int sx=x1>x0?1:x1<x0?-1:0,sy=y1>y0?1:y1<y0?-1:0;
            int total=max(dx,dy),lineStep=0;
            if(total==0){
                if(any(notEqual(xy,ivec2(x0,y0))))continue;
            }else if(dx>=dy){
                int kstep=(xy.x-x0)*sx;
                if(sx==0||kstep<0||kstep>dx)continue;
                int yk=y0+sy*((2*kstep*dy+dx)/(2*dx));
                if(xy.y!=yk)continue;
                lineStep=kstep;
            }else{
                int kstep=(xy.y-y0)*sy;
                if(sy==0||kstep<0||kstep>dy)continue;
                int xk=x0+sx*((2*kstep*dx+dy)/(2*dy));
                if(xy.x!=xk)continue;
                lineStep=kstep;
            }
            float t=float(lineStep)/float(max(total,1));
            ivec4 c0=rgba(D(b,35)),c1=rgba(D(b,43));
            col=(flags&32)!=0?clamp(ivec4(vec4(c0)+vec4(c1-c0)*t),0,255):c1;
            double depth=double(D(b,34))+(double(D(b,42))-double(D(b,34)))*double(t);
            z=uint(clamp(depth,double(0.0),double(4294967040.0)));
            fog=clamp(int(float(D(b,39))+float(int(D(b,47))-int(D(b,39)))*t),0,255);
        }else if(typ>=3&&typ<=5){
            vec2 a=pos(b,32),v1=pos(b,40),v2=pos(b,48);
            vec2 p=shadowMode==1u?vec2(xy)+vec2((float(sx)+0.5)/2.0,(float(sy)+0.5)/2.0):vec2(xy)+0.5;
            float den=(v1.y-v2.y)*(a.x-v2.x)+(v2.x-v1.x)*(a.y-v2.y);
            if(abs(den)<0.001)continue;
            float winding=den<0.0?-1.0:1.0,invAbsDenom=1.0/abs(den);
            w.x=(((v1.y-v2.y)*(p.x-v2.x)+(v2.x-v1.x)*(p.y-v2.y))*winding)*invAbsDenom;
            w.y=(((v2.y-a.y)*(p.x-v2.x)+(a.x-v2.x)*(p.y-v2.y))*winding)*invAbsDenom;
            w.z=1.0-w.x-w.y;
            if(any(lessThan(w,vec3(-0.0001))))continue;
            if((flags&32)!=0){
                col=clamp(ivec4(vec4(rgba(D(b,35)))*w.x+vec4(rgba(D(b,43)))*w.y+
                                vec4(rgba(D(b,51)))*w.z),0,255);
            }else col=rgba(D(b,51));
            fog=clamp(int(dot(w,vec3(D(b,39),D(b,47),D(b,55)))),0,255);
            if(textured){
                vec3 q=stq(b,32)*w.x+stq(b,40)*w.y+stq(b,48)*w.z;
                float qq=abs(q.z)>1e-8?q.z:1.0;
                uv=q.xy/qq;
            }
            double depth=double(D(b,34))*double(w.x)+double(D(b,42))*double(w.y)+double(D(b,50))*double(w.z);
            z=uint(clamp(depth+double(0.5),double(0.0),double(4294967040.0)));
        }else continue;
        if(textured)col=combineTexture(b,col,filtered(b,uv));
        localWritePixel(b,xy,col,z,fog,fp,zp,colorAddr,depthAddr,rawColor,rawDepth,touchedColor,touchedDepth);
    }
    if(shadowMode==1u){
        if(touchedColor)shadowColor[shadowIdx]=rawColor;
        if(touchedDepth)shadowDepth[shadowIdx]=rawDepth;
        anySampleTouchedColor=anySampleTouchedColor||touchedColor;
        anySampleTouchedDepth=anySampleTouchedDepth||touchedDepth;
    }else{
    if(touchedColor){
        if(fp==2||fp==10)putHalf(colorAddr,rawColor);
        else if(fp==1)mem[colorAddr>>5]=(mem[colorAddr>>5]&0xff000000u)|(rawColor&0x00ffffffu);
        else mem[colorAddr>>5]=rawColor;
    }
    if(touchedDepth){
        if(zp==50||zp==58)putHalf(depthAddr,rawDepth);
        else if(zp==49)mem[depthAddr>>5]=(mem[depthAddr>>5]&0xff000000u)|(rawDepth&0x00ffffffu);
        else mem[depthAddr>>5]=rawDepth;
    }
    }
    }
    if(shadowMode==1u)
        shadowMask[uint(xy.y)*shadowWidth+uint(xy.x)]=(anySampleTouchedColor?1u:0u)|(anySampleTouchedDepth?2u:0u);
}
)GLSL";
inline constexpr char shaderSnapshot[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) readonly buffer Memory {uint mem[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=5) writeonly buffer Snapshot {uint pixels[];};
layout(std430,binding=6) readonly buffer ShadowColor {uint shadowColor[];};
layout(location=0) uniform uint baseBlock;
layout(location=1) uniform uint fbw;
layout(location=2) uniform uint width;
layout(location=3) uniform uint height;
layout(location=4) uniform uint outputScale;
layout(location=5) uniform uint useShadow;
layout(location=6) uniform uint shadowStride;
void main() {
    uint x=gl_GlobalInvocationID.x,y=gl_GlobalInvocationID.y;
    uint outWidth=width*outputScale,outHeight=height*outputScale;
    if(x>=outWidth||y>=outHeight)return;
    if(useShadow!=0u){
        pixels[y*outWidth+x]=(shadowColor[y*shadowStride+x]&0x00ffffffu)|0xff000000u;
        return;
    }
    uint gx=x/outputScale,gy=y/outputScale;
    uint a=(baseBlock*2048u+((gy/32u)*fbw+gx/64u)*65536u+
        tab[(gy&31u)*64u+(gx&63u)])&33554431u;
    pixels[y*outWidth+x]=(mem[a>>5u]&0x00ffffffu)|0xff000000u;
}
)GLSL";
inline constexpr char shaderShadowInit[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) readonly buffer Memory {uint mem[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=5) writeonly buffer ShadowColor {uint shadowColor[];};
layout(std430,binding=6) writeonly buffer ShadowDepth {uint shadowDepth[];};
layout(std430,binding=7) writeonly buffer ShadowMask {uint shadowMask[];};
layout(location=0) uniform uint baseBlock;
layout(location=1) uniform uint fbw;
layout(location=2) uniform uint fp;
layout(location=3) uniform uint zbaseBlock;
layout(location=4) uniform uint zp;
layout(location=5) uniform uint width;
layout(location=6) uniform uint height;
uint addr(int p,uint base,int bw,ivec2 xy){
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if((p&2)!=0&&(p<16||p>=48)){h=64;off=((p&8)!=0)?6144:2048;}
    uint a=tab[off+(xy.y&(h-1))*w+(xy.x&(w-1))];
    if(p>=48)a^=49152u;
    return (base*2048u+uint((xy.y/h)*(bw*64/w)+xy.x/w)*65536u+a)&33554431u;
}
void main(){
    uint x=gl_GlobalInvocationID.x,y=gl_GlobalInvocationID.y;
    if(x>=width||y>=height)return;
    uint colorAddr=addr(int(fp),baseBlock,int(fbw),ivec2(x,y));
    uint cv=mem[colorAddr>>5u];
    uint rawColor=(fp==2u||fp==10u)?((cv>>(colorAddr&31u))&65535u):cv;
    uint depthAddr=addr(int(zp),zbaseBlock,int(fbw),ivec2(x,y));
    uint dv=mem[depthAddr>>5u];
    uint rawDepth=(zp==50u||zp==58u)?((dv>>(depthAddr&31u))&65535u):
                  (zp==49u?(dv&0x00ffffffu):dv);
    for(uint sy=0u;sy<2u;sy++)for(uint sx=0u;sx<2u;sx++){
        uint idx=((y*2u+sy)*(width*2u)+x*2u+sx);
        shadowColor[idx]=rawColor;
        shadowDepth[idx]=rawDepth;
    }
    shadowMask[y*width+x]=0u;
}
)GLSL";
// max retains nearest sample; GEQUAL/GREATER over-occlusion is acceptable first pass.
inline constexpr char shaderShadowResolve[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) buffer Memory {uint mem[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=5) readonly buffer ShadowColor {uint shadowColor[];};
layout(std430,binding=6) readonly buffer ShadowDepth {uint shadowDepth[];};
layout(std430,binding=7) buffer ShadowMask {uint shadowMask[];};
layout(location=0) uniform uint baseBlock;
layout(location=1) uniform uint fbw;
layout(location=2) uniform uint fp;
layout(location=3) uniform uint zbaseBlock;
layout(location=4) uniform uint zp;
layout(location=5) uniform uint width;
layout(location=6) uniform uint originPacked;
uint addr(int p,uint base,int bw,ivec2 xy){
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if((p&2)!=0&&(p<16||p>=48)){h=64;off=((p&8)!=0)?6144:2048;}
    uint a=tab[off+(xy.y&(h-1))*w+(xy.x&(w-1))];
    if(p>=48)a^=49152u;
    return (base*2048u+uint((xy.y/h)*(bw*64/w)+xy.x/w)*65536u+a)&33554431u;
}
void putHalf(uint a,uint v){
    uint index=a>>5u,sh=a&16u,old=mem[index],desired;
    do{
        desired=(old&~(65535u<<sh))|((v&65535u)<<sh);
        uint previous=atomicCompSwap(mem[index],old,desired);
        if(previous==old)break;
        old=previous;
    }while(true);
}
ivec4 rgba(uint v){return ivec4((uvec4(v)>>uvec4(0,8,16,24))&255u);}
uint packColor(ivec4 a){return uint(a.x)|(uint(a.y)<<8)|(uint(a.z)<<16)|(uint(a.w)<<24);}
ivec4 expand16(uint v){return ivec4((v&31u)<<3,(v>>2)&248u,(v>>7)&248u,(v>>8)&128u);}
uint framebufferRGBA(int p,uint rawColor){
    if(p==2||p==10)return packColor(expand16(rawColor));
    if(p==1)return (rawColor&0x00ffffffu)|0x80000000u;
    return rawColor;
}
void main(){
    ivec2 origin=ivec2(int(originPacked&0xffffu),int(originPacked>>16u));
    ivec2 xy=origin+ivec2(gl_GlobalInvocationID.xy);
    if(xy.x>=int(width)||xy.y>=512)return;
    uint idxGuest=uint(xy.y)*width+uint(xy.x);
    uint flags=shadowMask[idxGuest];
    shadowMask[idxGuest]=0u;
    if(flags==0u)return;
    uint colorAddr=addr(int(fp),baseBlock,int(fbw),xy);
    if((flags&1u)!=0u){
        ivec4 c0,c1,c2,c3;
        uint stride=width*2u,row=uint(xy.y)*2u,col=uint(xy.x)*2u;
        uint s0=shadowColor[row*stride+col],s1=shadowColor[row*stride+col+1u];
        uint s2=shadowColor[(row+1u)*stride+col],s3=shadowColor[(row+1u)*stride+col+1u];
        if(fp==2u||fp==10u){c0=expand16(s0);c1=expand16(s1);c2=expand16(s2);c3=expand16(s3);}
        else{c0=rgba(s0);c1=rgba(s1);c2=rgba(s2);c3=rgba(s3);}
        ivec3 avg=(c0.rgb+c1.rgb+c2.rgb+c3.rgb+ivec3(2))/4;
        uint raw;
        if(fp==2u||fp==10u){
            int alpha=(c0.a+c1.a+c2.a+c3.a)>=256?255:0;
            uint pixel=packColor(ivec4(avg,alpha));
            raw=((pixel>>3)&31u)|((pixel>>6)&992u)|((pixel>>9)&31744u)|((pixel>>16)&32768u);
            putHalf(colorAddr,raw);
        }else if(fp==1u){
            raw=uint(avg.r)|(uint(avg.g)<<8)|(uint(avg.b)<<16);
            mem[colorAddr>>5u]=(mem[colorAddr>>5u]&0xff000000u)|(raw&0x00ffffffu);
        }else{
            raw=packColor(ivec4(avg,(c0.a+c1.a+c2.a+c3.a+2)/4));
            mem[colorAddr>>5u]=raw;
        }
    }
    if((flags&2u)!=0u){
        uint stride=width*2u,row=uint(xy.y)*2u,col=uint(xy.x)*2u;
        uint maxDepth=max(max(shadowDepth[row*stride+col],shadowDepth[row*stride+col+1u]),
                          max(shadowDepth[(row+1u)*stride+col],shadowDepth[(row+1u)*stride+col+1u]));
        uint depthAddr=addr(int(zp),zbaseBlock,int(fbw),xy);
        if(zp==50u||zp==58u)putHalf(depthAddr,maxDepth&65535u);
        else if(zp==49u)mem[depthAddr>>5u]=(mem[depthAddr>>5u]&0xff000000u)|(maxDepth&0x00ffffffu);
        else mem[depthAddr>>5u]=maxDepth;
    }
}
)GLSL";
inline constexpr char shaderFast[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) buffer Memory {uint mem[];};
layout(std430,binding=1) readonly buffer Commands {uint data[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=3) readonly buffer TileTable {uint tiles[];};
layout(std430,binding=4) readonly buffer TileIndices {uint indices[];};
layout(location=0) uniform uint start;
layout(location=1) uniform uint count;
layout(location=2) uniform uint originPacked;
layout(location=3) uniform uint tileInfo;
layout(location=4) uniform uint tileTableBase;
uint D(uint b,int i){return data[b+uint(i)];}
int K(uint b,int i){return int(D(b,i));}
float F(uint b,int i){return uintBitsToFloat(D(b,i));}
ivec4 rgba(uint v){return ivec4((uvec4(v)>>uvec4(0,8,16,24))&255u);}
uint packColor(ivec4 a){return uint(a.x)|(uint(a.y)<<8)|(uint(a.z)<<16)|(uint(a.w)<<24);}
ivec4 expand16(uint v){return ivec4((v&31u)<<3,(v>>2)&248u,(v>>7)&248u,(v>>8)&128u);}
bool narrow(int p){return (p&2)!=0 && (p<16||p>=48);}
uint addr(int p,uint base,int bw,ivec2 xy){
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(narrow(p)){h=64;off=((p&8)!=0)?6144:2048;}
    uint a=tab[off+(xy.y&(h-1))*w+(xy.x&(w-1))];
    if(p>=48)a^=49152u;
    return (base*2048u+uint((xy.y/h)*(bw*64/w)+xy.x/w)*65536u+a)&33554431u;
}
void putHalf(uint a,uint v){
    uint index=a>>5,sh=a&16u,old=mem[index],desired;
    do{
        desired=(old&~(65535u<<sh))|((v&65535u)<<sh);
        uint previous=atomicCompSwap(mem[index],old,desired);
        if(previous==old)break;
        old=previous;
    }while(true);
}
int wrapCoord(int x,int n,int mode,int lo,int hi){
    if(mode==0)return x&(n-1);
    if(mode==1)return clamp(x,0,n-1);
    if(mode==2)return clamp(x,lo,max(lo,hi));
    return (x&lo)|hi;
}
void depthAdd(inout vec2 acc,float x){
    float s=acc.x+x,v=s-acc.x,e=(acc.x-(s-v))+(x-v);
    float t=acc.y+e,u=t-acc.y,f=(acc.y-(t-u))+(e-u);
    float h=s+t,z=h-s,l=(s-(h-z))+(t-z)+f;
    float n=h+l;
    acc=vec2(n,l-(n-h));
}
void depthProduct(inout vec2 acc,uint d,float w){
    float hi=float(d>>16u)*65536.0,lo=float(d&65535u);
    float p=hi*w;
    depthAdd(acc,p);depthAdd(acc,fma(hi,w,-p));
    p=lo*w;
    depthAdd(acc,p);depthAdd(acc,fma(lo,w,-p));
}
uint roundedDepth(uint d0,uint d1,uint d2,vec3 w){
    vec2 acc=vec2(0.0);
    depthProduct(acc,d0,w.x);depthProduct(acc,d1,w.y);depthProduct(acc,d2,w.z);
    depthAdd(acc,0.5);
    if(acc.x<0.0||(acc.x==0.0&&acc.y<0.0))return 0u;
    const float depthMax=4294967040.0;
    if(acc.x>depthMax||(acc.x==depthMax&&acc.y>0.0))return 4294967040u;
    float high=floor(acc.x/65536.0)*65536.0;
    float low=(acc.x-high)+acc.y;
    if(low<0.0){high-=65536.0;low+=65536.0;}
    else if(low>=65536.0){high+=65536.0;low-=65536.0;}
    return uint(high)+uint(floor(low));
}
struct TextureConfig{
    uint command;int psm;uint base;int bw,width,height,modeU,modeV,minU,maxU,minV,maxV;
    int texa0,texa1,texa2;bool palette,narrowFormat,linear,alphaFix;
    int addrW,addrH,addrOff,addrStride;uint addrBase,addrXor,readShift,readMask;
};
TextureConfig loadTexture(uint b){
    TextureConfig c;
    int textureFlags=K(b,17),p=K(b,14);
    c.command=b;c.psm=p;c.base=D(b,12);c.bw=K(b,13);
    c.width=K(b,15);c.height=K(b,16);
    c.modeU=textureFlags&3;c.modeV=(textureFlags>>2)&3;
    c.minU=K(b,18);c.maxU=K(b,19);c.minV=K(b,20);c.maxV=K(b,21);
    c.texa0=K(b,24);c.texa1=K(b,23);c.texa2=K(b,22);
    c.palette=p>=16&&p<48;
    c.narrowFormat=narrow(p);c.linear=K(b,25)!=0;
    c.alphaFix=p==1||p==2||p==10;
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(c.narrowFormat){h=64;off=((p&8)!=0)?6144:2048;}
    c.addrW=w;c.addrH=h;c.addrOff=off;c.addrStride=c.bw*64/w;
    c.addrBase=c.base*2048u;c.addrXor=p>=48?49152u:0u;
    c.readShift=(p==27||p==36)?24u:(p==44?28u:0u);
    if(p==19||p==27)c.readMask=255u;
    else if(p==20||p==36||p==44)c.readMask=15u;
    else if(c.narrowFormat)c.readMask=65535u;
    else c.readMask=(p&1)!=0?16777215u:0xffffffffu;
    return c;
}
uint configAddr(TextureConfig c,ivec2 t){
    uint a=tab[c.addrOff+(t.y&(c.addrH-1))*c.addrW+(t.x&(c.addrW-1))]^c.addrXor;
    return (c.addrBase+uint((t.y/c.addrH)*c.addrStride+t.x/c.addrW)*65536u+a)&33554431u;
}
ivec4 texelAt(TextureConfig c,ivec2 t){
    uint a=configAddr(c,t);
    uint word=mem[a>>5];
    if(c.psm==0)return rgba(word);
    if(c.psm==19)return rgba(D(c.command,64+int((word>>(a&31u))&255u)));
    if(c.psm==20)return rgba(D(c.command,64+int((word>>(a&31u))&15u)));
    uint v=c.psm==1?(word&0x00ffffffu):((word>>(a&31u)>>c.readShift)&c.readMask);
    if(c.palette)return rgba(D(c.command,64+int(v&255u)));
    ivec4 px=c.narrowFormat?expand16(v):rgba(v);
    if(c.alphaFix)px.w=px.w!=0?c.texa1:(c.texa0!=0&&all(equal(px.xyz,ivec3(0)))?0:c.texa2);
    return px;
}
int wrapU(TextureConfig c,int x){return wrapCoord(x,c.width,c.modeU,c.minU,c.maxU);}
int wrapV(TextureConfig c,int y){return wrapCoord(y,c.height,c.modeV,c.minV,c.maxV);}
ivec4 textureTexel(TextureConfig c,ivec2 t){return texelAt(c,ivec2(wrapU(c,t.x),wrapV(c,t.y)));}
ivec4 sampleTexture(TextureConfig c,vec2 uv){
    if(!c.linear)return textureTexel(c,ivec2(uv));
    vec2 p=uv-0.5;
    ivec2 i=ivec2(floor(p));
    vec2 d=fract(p);
    int x0=wrapU(c,i.x),y0=wrapV(c,i.y);
    if(d.x==0.0&&d.y==0.0)return texelAt(c,ivec2(x0,y0));
    int x1=wrapU(c,i.x+1),y1=wrapV(c,i.y+1);
    if(d.x==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x0,y1))),d.y)+0.5);
    if(d.y==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x)+0.5);
    return ivec4(mix(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x),
                     mix(vec4(texelAt(c,ivec2(x0,y1))),vec4(texelAt(c,ivec2(x1,y1))),d.x),d.y)+0.5);
}
ivec4 combineTexture(ivec4 col,ivec4 s,int mode,bool tcc){
    ivec4 outc=s;
    if(mode==0){
        outc.rgb=clamp((s.rgb*col.rgb)>>7,0,255);
        outc.a=tcc?clamp((s.a*col.a)>>7,0,255):col.a;
    }else if(mode==1){
        outc.a=tcc?s.a:col.a;
    }else if(mode==2){
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?clamp(s.a+col.a,0,255):col.a;
    }else{
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?s.a:col.a;
    }
    return outc;
}
vec2 pos(uint b,int i){return vec2(F(b,i),F(b,i+1));}
vec3 stq(uint b,int i){return vec3(F(b,i+4),F(b,i+5),F(b,i+6));}
void main(){
    ivec2 origin=ivec2(int(originPacked&0xffffu),int(originPacked>>16u));
    ivec2 xy=origin+ivec2(gl_GlobalInvocationID.xy);
    int fp=K(start,4),zp=K(start,7);
    uint fbBase=D(start,2),fbw=D(start,3),zBase=D(start,6);
    uint colorAddr=addr(fp,fbBase,int(fbw),xy),depthAddr=addr(zp,zBase,int(fbw),xy);
    uint rawColor=0,rawDepth=0;
    bool touchedColor=false,touchedDepth=false,depthLoaded=false;
    uint drkListOff=0u,drkListCnt=count;
    bool drkSequential=(tileInfo&0x80000000u)!=0u;
    if(!drkSequential){
        int drkTx=int(xy.x>>5)-int(tileInfo&0xFFu);
        int drkTy=int(xy.y>>5)-int((tileInfo>>8u)&0xFFu);
        uint drkCellsW=(tileInfo>>16u)&0xFFu;
        uint drkEntry=(tileTableBase+uint(drkTy)*drkCellsW+uint(drkTx))*2u;
        drkListOff=tiles[drkEntry];
        drkListCnt=tiles[drkEntry+1u];
        drkListCnt=min(drkListCnt,count);
    }
    for(uint j=0;j<drkListCnt;j++){
        uint drkIndex=drkSequential?j:indices[drkListOff+j];
        uint b=start+drkIndex*320u;
        if(xy.x<K(b,0)||xy.y<K(b,1)||xy.x>K(b,30)||xy.y>K(b,31))continue;
        vec2 a=pos(b,32),v1=pos(b,40),v2=pos(b,48),p=vec2(xy)+0.5;
        float den=(v1.y-v2.y)*(a.x-v2.x)+(v2.x-v1.x)*(a.y-v2.y);
        if(abs(den)<0.001)continue;
        float winding=den<0.0?-1.0:1.0,invAbsDenom=1.0/abs(den);
        vec3 w;
        w.x=(((v1.y-v2.y)*(p.x-v2.x)+(v2.x-v1.x)*(p.y-v2.y))*winding)*invAbsDenom;
        w.y=(((v2.y-a.y)*(p.x-v2.x)+(a.x-v2.x)*(p.y-v2.y))*winding)*invAbsDenom;
        w.z=1.0-w.x-w.y;
        if(any(lessThan(w,vec3(-0.0001))))continue;
        uint z=roundedDepth(D(b,34),D(b,42),D(b,50),w);
        int test=K(b,8),zt=(test>>17)&3;
        if(zt==0)continue;
        if(zt==2||zt==3){
            if(!depthLoaded&&!touchedDepth){
                uint dv=mem[depthAddr>>5];
                rawDepth=(zp==50||zp==58)?((dv>>(depthAddr&31u))&65535u):
                         (zp==49?(dv&0x00ffffffu):dv);
                depthLoaded=true;
            }
            if(zt==2&&z<rawDepth)continue;
            if(zt==3&&z<=rawDepth)continue;
        }
        int flags=K(b,26);
        ivec4 col;
        if((flags&32)!=0){
            col=clamp(ivec4(vec4(rgba(D(b,35)))*w.x+vec4(rgba(D(b,43)))*w.y+
                            vec4(rgba(D(b,51)))*w.z),0,255);
        }else col=rgba(D(b,51));
        if((flags&1)!=0){
            vec3 q=stq(b,32)*w.x+stq(b,40)*w.y+stq(b,48)*w.z;
            float qq=abs(q.z)>1e-8?q.z:1.0;
            col=combineTexture(col,sampleTexture(loadTexture(b),q.xy/qq),K(b,28)&3,(K(b,28)&4)!=0);
        }
        if((flags&64)!=0){
            int fog=clamp(int(dot(w,vec3(D(b,39),D(b,47),D(b,55)))),0,255);
            ivec3 fogColor=rgba(D(b,29)).rgb;
            col.rgb=((col.rgb*fog)>>8)+(fogColor*(255-fog)>>8);
        }
        if((flags&16)!=0&&fp!=1)col.a|=128;
        uint pixel=packColor(clamp(col,0,255));
        if(fp==2||fp==10)
            rawColor=((pixel>>3)&31u)|((pixel>>6)&992u)|((pixel>>9)&31744u)|((pixel>>16)&32768u);
        else rawColor=pixel;
        touchedColor=true;
        if(D(b,11)==0u){
            rawDepth=(zp==50||zp==58)?(z&65535u):(zp==49?(z&0x00ffffffu):z);
            touchedDepth=true;depthLoaded=true;
        }
    }
    if(touchedColor){
        if(fp==2||fp==10)putHalf(colorAddr,rawColor);
        else if(fp==1)mem[colorAddr>>5]=(mem[colorAddr>>5]&0xff000000u)|(rawColor&0x00ffffffu);
        else mem[colorAddr>>5]=rawColor;
    }
    if(touchedDepth){
        if(zp==50||zp==58)putHalf(depthAddr,rawDepth);
        else if(zp==49)mem[depthAddr>>5]=(mem[depthAddr>>5]&0xff000000u)|(rawDepth&0x00ffffffu);
        else mem[depthAddr>>5]=rawDepth;
    }
}
)GLSL";
inline constexpr char shaderTri[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) buffer Memory {uint mem[];};
layout(std430,binding=1) readonly buffer Commands {uint data[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=3) readonly buffer TileTable {uint tiles[];};
layout(std430,binding=4) readonly buffer TileIndices {uint indices[];};
layout(location=0) uniform uint start;
layout(location=1) uniform uint count;
layout(location=2) uniform uint originPacked;
layout(location=3) uniform uint tileInfo;
layout(location=4) uniform uint tileTableBase;
uint D(uint b,int i){return data[b+uint(i)];}
int K(uint b,int i){return int(D(b,i));}
float F(uint b,int i){return uintBitsToFloat(D(b,i));}
ivec4 rgba(uint v){return ivec4((uvec4(v)>>uvec4(0,8,16,24))&255u);}
uint packColor(ivec4 a){return uint(a.x)|(uint(a.y)<<8)|(uint(a.z)<<16)|(uint(a.w)<<24);}
ivec4 expand16(uint v){return ivec4((v&31u)<<3,(v>>2)&248u,(v>>7)&248u,(v>>8)&128u);}
bool narrow(int p){return (p&2)!=0 && (p<16||p>=48);}
uint addr(int p,uint base,int bw,ivec2 xy){
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(narrow(p)){h=64;off=((p&8)!=0)?6144:2048;}
    uint a=tab[off+(xy.y&(h-1))*w+(xy.x&(w-1))];
    if(p>=48)a^=49152u;
    return (base*2048u+uint((xy.y/h)*(bw*64/w)+xy.x/w)*65536u+a)&33554431u;
}
void putHalf(uint a,uint v){
    uint index=a>>5,sh=a&16u,old=mem[index],desired;
    do{
        desired=(old&~(65535u<<sh))|((v&65535u)<<sh);
        uint previous=atomicCompSwap(mem[index],old,desired);
        if(previous==old)break;
        old=previous;
    }while(true);
}
int wrapCoord(int x,int n,int mode,int lo,int hi){
    if(mode==0)return x&(n-1);
    if(mode==1)return clamp(x,0,n-1);
    if(mode==2)return clamp(x,lo,max(lo,hi));
    return (x&lo)|hi;
}
void depthAdd(inout vec2 acc,float x){
    float s=acc.x+x,v=s-acc.x,e=(acc.x-(s-v))+(x-v);
    float t=acc.y+e,u=t-acc.y,f=(acc.y-(t-u))+(e-u);
    float h=s+t,z=h-s,l=(s-(h-z))+(t-z)+f;
    float n=h+l;
    acc=vec2(n,l-(n-h));
}
void depthProduct(inout vec2 acc,uint d,float w){
    float hi=float(d>>16u)*65536.0,lo=float(d&65535u);
    float p=hi*w;
    depthAdd(acc,p);depthAdd(acc,fma(hi,w,-p));
    p=lo*w;
    depthAdd(acc,p);depthAdd(acc,fma(lo,w,-p));
}
uint roundedDepth(uint d0,uint d1,uint d2,vec3 w){
    vec2 acc=vec2(0.0);
    depthProduct(acc,d0,w.x);depthProduct(acc,d1,w.y);depthProduct(acc,d2,w.z);
    depthAdd(acc,0.5);
    if(acc.x<0.0||(acc.x==0.0&&acc.y<0.0))return 0u;
    const float depthMax=4294967040.0;
    if(acc.x>depthMax||(acc.x==depthMax&&acc.y>0.0))return 4294967040u;
    float high=floor(acc.x/65536.0)*65536.0;
    float low=(acc.x-high)+acc.y;
    if(low<0.0){high-=65536.0;low+=65536.0;}
    else if(low>=65536.0){high+=65536.0;low-=65536.0;}
    return uint(high)+uint(floor(low));
}
struct TextureConfig{
    uint command;int psm;uint base;int bw,width,height,modeU,modeV,minU,maxU,minV,maxV;
    int texa0,texa1,texa2;bool palette,narrowFormat,linear,alphaFix;
    int addrW,addrH,addrOff,addrStride;uint addrBase,addrXor,readShift,readMask;
};
TextureConfig loadTexture(uint b){
    TextureConfig c;
    int textureFlags=K(b,17),p=K(b,14);
    c.command=b;c.psm=p;c.base=D(b,12);c.bw=K(b,13);
    c.width=K(b,15);c.height=K(b,16);
    c.modeU=textureFlags&3;c.modeV=(textureFlags>>2)&3;
    c.minU=K(b,18);c.maxU=K(b,19);c.minV=K(b,20);c.maxV=K(b,21);
    c.texa0=K(b,24);c.texa1=K(b,23);c.texa2=K(b,22);
    c.palette=p>=16&&p<48;
    c.narrowFormat=narrow(p);c.linear=K(b,25)!=0;
    c.alphaFix=p==1||p==2||p==10;
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(c.narrowFormat){h=64;off=((p&8)!=0)?6144:2048;}
    c.addrW=w;c.addrH=h;c.addrOff=off;c.addrStride=c.bw*64/w;
    c.addrBase=c.base*2048u;c.addrXor=p>=48?49152u:0u;
    c.readShift=(p==27||p==36)?24u:(p==44?28u:0u);
    if(p==19||p==27)c.readMask=255u;
    else if(p==20||p==36||p==44)c.readMask=15u;
    else if(c.narrowFormat)c.readMask=65535u;
    else c.readMask=(p&1)!=0?16777215u:0xffffffffu;
    return c;
}
uint configAddr(TextureConfig c,ivec2 t){
    uint a=tab[c.addrOff+(t.y&(c.addrH-1))*c.addrW+(t.x&(c.addrW-1))]^c.addrXor;
    return (c.addrBase+uint((t.y/c.addrH)*c.addrStride+t.x/c.addrW)*65536u+a)&33554431u;
}
ivec4 texelAt(TextureConfig c,ivec2 t){
    uint a=configAddr(c,t);
    uint word=mem[a>>5];
    if(c.psm==0)return rgba(word);
    if(c.psm==19)return rgba(D(c.command,64+int((word>>(a&31u))&255u)));
    if(c.psm==20)return rgba(D(c.command,64+int((word>>(a&31u))&15u)));
    uint v=c.psm==1?(word&0x00ffffffu):((word>>(a&31u)>>c.readShift)&c.readMask);
    if(c.palette)return rgba(D(c.command,64+int(v&255u)));
    ivec4 px=c.narrowFormat?expand16(v):rgba(v);
    if(c.alphaFix)px.w=px.w!=0?c.texa1:(c.texa0!=0&&all(equal(px.xyz,ivec3(0)))?0:c.texa2);
    return px;
}
int wrapU(TextureConfig c,int x){return wrapCoord(x,c.width,c.modeU,c.minU,c.maxU);}
int wrapV(TextureConfig c,int y){return wrapCoord(y,c.height,c.modeV,c.minV,c.maxV);}
ivec4 textureTexel(TextureConfig c,ivec2 t){return texelAt(c,ivec2(wrapU(c,t.x),wrapV(c,t.y)));}
ivec4 sampleTexture(TextureConfig c,vec2 uv){
    if(!c.linear)return textureTexel(c,ivec2(uv));
    vec2 p=uv-0.5;
    ivec2 i=ivec2(floor(p));
    vec2 d=fract(p);
    int x0=wrapU(c,i.x),y0=wrapV(c,i.y);
    if(d.x==0.0&&d.y==0.0)return texelAt(c,ivec2(x0,y0));
    int x1=wrapU(c,i.x+1),y1=wrapV(c,i.y+1);
    if(d.x==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x0,y1))),d.y)+0.5);
    if(d.y==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x)+0.5);
    return ivec4(mix(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x),
                     mix(vec4(texelAt(c,ivec2(x0,y1))),vec4(texelAt(c,ivec2(x1,y1))),d.x),d.y)+0.5);
}
bool passTest(int a,int b,int test){
    if(test<2)return test==1;
    if(test<4)return test==2?a<b:a<=b;
    if(test<6)return test==4?a==b:a>=b;
    return test==6?a>b:a!=b;
}
int pickRGB(int sel,int src,int dst){return sel==0?src:sel==1?dst:0;}
ivec4 combineTexture(ivec4 col,ivec4 s,int mode,bool tcc){
    ivec4 outc=s;
    if(mode==0){
        outc.rgb=clamp((s.rgb*col.rgb)>>7,0,255);
        outc.a=tcc?clamp((s.a*col.a)>>7,0,255):col.a;
    }else if(mode==1){
        outc.a=tcc?s.a:col.a;
    }else if(mode==2){
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?clamp(s.a+col.a,0,255):col.a;
    }else{
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?s.a:col.a;
    }
    return outc;
}
uint framebufferRGBA(int fp,uint rawColor){
    if(fp==2||fp==10)return packColor(expand16(rawColor));
    if(fp==1)return (rawColor&0x00ffffffu)|0x80000000u;
    return rawColor;
}
ivec3 blendRGB(ivec4 src,ivec4 dst,int alphaReg,int alphaFix,bool clampResult){
    int asel=alphaReg&3,bsel=(alphaReg>>2)&3,csel=(alphaReg>>4)&3,dsel=(alphaReg>>6)&3;
    int cAlpha=csel==0?src.a:csel==1?dst.a:alphaFix;
    ivec3 blended;
    if((alphaReg&255)==0x44)blended=(((src.rgb-dst.rgb)*src.a)>>7)+dst.rgb;
    else{
        ivec3 av=ivec3(pickRGB(asel,src.r,dst.r),pickRGB(asel,src.g,dst.g),pickRGB(asel,src.b,dst.b));
        ivec3 bv=ivec3(pickRGB(bsel,src.r,dst.r),pickRGB(bsel,src.g,dst.g),pickRGB(bsel,src.b,dst.b));
        ivec3 dv=ivec3(pickRGB(dsel,src.r,dst.r),pickRGB(dsel,src.g,dst.g),pickRGB(dsel,src.b,dst.b));
        blended=((av-bv)*cAlpha>>7)+dv;
    }
    return clampResult?clamp(blended,0,255):(blended&255);
}
void localWritePixel(ivec4 src,uint z,int fog,int fp,int zp,uint colorAddr,uint depthAddr,
                     int flags,int test,int alphaReg,int alphaFix,bool clampBlend,
                     bool depthWrite,ivec3 fogColor,
                     inout uint rawColor,inout uint rawDepth,
                     inout bool colorLoaded,inout bool depthLoaded,
                     inout bool touchedColor,inout bool touchedDepth){
    int fail=0;
    if((flags&64)!=0){
        int f=clamp(fog,0,255),inverseFog=255-f;
        src.rgb=((src.rgb*f)>>8)+((fogColor*inverseFog)>>8);
    }
    bool pass=(test&1)==0||passTest(src.a,(test>>4)&255,(test>>1)&7);
    bool writeRgb=true,writeAlpha=true,writeDepth=true;
    if(!pass){
        fail=(test>>12)&3;
        if(fail==0)return;
        if(fail==1)writeDepth=false;
        else if(fail==2){writeRgb=false;writeAlpha=false;}
        else{writeDepth=false;if(fp==0)writeAlpha=false;}
    }
    bool preserveDestinationAlpha=writeRgb&&!writeAlpha&&fp==0;
    if(writeRgb||writeAlpha){
        if((flags&2)!=0){
            if(!colorLoaded&&!touchedColor){
                uint v=mem[colorAddr>>5];
                rawColor=(fp==2||fp==10)?((v>>(colorAddr&31u))&65535u):v;
                colorLoaded=true;
            }
            ivec4 dst=rgba(framebufferRGBA(fp,rawColor));
            if(!((flags&4)!=0&&(src.a&128)==0))src.rgb=blendRGB(src,dst,alphaReg,alphaFix,clampBlend);
        }
        if(writeAlpha&&(flags&16)!=0&&fp!=1)src.a|=128;
        uint pixel=packColor(clamp(src,0,255));
        if(preserveDestinationAlpha){
            uint cur=(touchedColor||colorLoaded)?rawColor:mem[colorAddr>>5];
            pixel=(pixel&0x00ffffffu)|(cur&0xff000000u);
        }
        if(fp==2||fp==10)
            pixel=((pixel>>3)&31u)|((pixel>>6)&992u)|((pixel>>9)&31744u)|((pixel>>16)&32768u);
        rawColor=(fp==2||fp==10)?(pixel&65535u):pixel;
        touchedColor=true;colorLoaded=true;
    }
    if(writeDepth&&depthWrite){
        rawDepth=(zp==50||zp==58)?(z&65535u):(zp==49?(z&0x00ffffffu):z);
        touchedDepth=true;depthLoaded=true;
    }
}
vec2 pos(uint b,int i){return vec2(F(b,i),F(b,i+1));}
vec3 stq(uint b,int i){return vec3(F(b,i+4),F(b,i+5),F(b,i+6));}
void main(){
    ivec2 origin=ivec2(int(originPacked&0xffffu),int(originPacked>>16u));
    ivec2 xy=origin+ivec2(gl_GlobalInvocationID.xy);
    int fp=K(start,4),zp=K(start,7);
    uint fbBase=D(start,2),fbw=D(start,3),zBase=D(start,6);
    uint colorAddr=addr(fp,fbBase,int(fbw),xy),depthAddr=addr(zp,zBase,int(fbw),xy);
    uint rawColor=0,rawDepth=0;
    bool colorLoaded=false,depthLoaded=false,touchedColor=false,touchedDepth=false;
    uint drkListOff=0u,drkListCnt=count;
    bool drkSequential=(tileInfo&0x80000000u)!=0u;
    if(!drkSequential){
        int drkTx=int(xy.x>>5)-int(tileInfo&0xFFu);
        int drkTy=int(xy.y>>5)-int((tileInfo>>8u)&0xFFu);
        uint drkCellsW=(tileInfo>>16u)&0xFFu;
        uint drkEntry=(tileTableBase+uint(drkTy)*drkCellsW+uint(drkTx))*2u;
        drkListOff=tiles[drkEntry];
        drkListCnt=tiles[drkEntry+1u];
        drkListCnt=min(drkListCnt,count);
    }
    for(uint j=0;j<drkListCnt;j++){
        uint drkIndex=drkSequential?j:indices[drkListOff+j];
        uint b=start+drkIndex*320u;
        if(xy.x<K(b,0)||xy.y<K(b,1)||xy.x>K(b,30)||xy.y>K(b,31))continue;
        vec2 a=pos(b,32),v1=pos(b,40),v2=pos(b,48),p=vec2(xy)+0.5;
        float den=(v1.y-v2.y)*(a.x-v2.x)+(v2.x-v1.x)*(a.y-v2.y);
        if(abs(den)<0.001)continue;
        float winding=den<0.0?-1.0:1.0,invAbsDenom=1.0/abs(den);
        vec3 w;
        w.x=(((v1.y-v2.y)*(p.x-v2.x)+(v2.x-v1.x)*(p.y-v2.y))*winding)*invAbsDenom;
        w.y=(((v2.y-a.y)*(p.x-v2.x)+(a.x-v2.x)*(p.y-v2.y))*winding)*invAbsDenom;
        w.z=1.0-w.x-w.y;
        if(any(lessThan(w,vec3(-0.0001))))continue;
        int flags=K(b,26);
        ivec4 col;
        if((flags&32)!=0)
            col=clamp(ivec4(vec4(rgba(D(b,35)))*w.x+vec4(rgba(D(b,43)))*w.y+
                            vec4(rgba(D(b,51)))*w.z),0,255);
        else col=rgba(D(b,51));
        int fog=0;
        if((flags&64)!=0)fog=clamp(int(dot(w,vec3(D(b,39),D(b,47),D(b,55)))),0,255);
        vec2 uv=vec2(0.0);
        if((flags&1)!=0){
            vec3 q=stq(b,32)*w.x+stq(b,40)*w.y+stq(b,48)*w.z;
            float qq=abs(q.z)>1e-8?q.z:1.0;
            uv=q.xy/qq;
        }
        uint z=roundedDepth(D(b,34),D(b,42),D(b,50),w);
        int test=K(b,8),zt=(test>>17)&3;
        if(zt==0)continue;
        if(zt==2||zt==3){
            if(!depthLoaded&&!touchedDepth){
                uint dv=mem[depthAddr>>5];
                rawDepth=(zp==50||zp==58)?((dv>>(depthAddr&31u))&65535u):
                         (zp==49?(dv&0x00ffffffu):dv);
                depthLoaded=true;
            }
            if((zt==2&&z<rawDepth)||(zt==3&&z<=rawDepth))continue;
        }
        TextureConfig texCfg;
        int textureMode=0;bool textureTcc=false;
        if((flags&1)!=0){
            int textureReg=K(b,28);
            texCfg=loadTexture(b);
            textureMode=textureReg&3;textureTcc=(textureReg&4)!=0;
        }
        uint depthMask=D(b,11);
        int alphaReg=(flags&2)!=0?K(b,9):0,alphaFix=(flags&2)!=0?K(b,10):0;
        bool clampBlend=(flags&8)!=0,depthWrite=depthMask==0u;
        ivec3 fogColor=(flags&64)!=0?rgba(D(b,29)).rgb:ivec3(0);
        if((flags&1)!=0)col=combineTexture(col,sampleTexture(texCfg,uv),textureMode,textureTcc);
        localWritePixel(col,z,fog,fp,zp,colorAddr,depthAddr,flags,test,alphaReg,alphaFix,clampBlend,
                        depthWrite,fogColor,rawColor,rawDepth,
                        colorLoaded,depthLoaded,touchedColor,touchedDepth);
    }
    if(touchedColor){
        if(fp==2||fp==10)putHalf(colorAddr,rawColor);
        else if(fp==1)mem[colorAddr>>5]=(mem[colorAddr>>5]&0xff000000u)|(rawColor&0x00ffffffu);
        else mem[colorAddr>>5]=rawColor;
    }
    if(touchedDepth){
        if(zp==50||zp==58)putHalf(depthAddr,rawDepth);
        else if(zp==49)mem[depthAddr>>5]=(mem[depthAddr>>5]&0xff000000u)|(rawDepth&0x00ffffffu);
        else mem[depthAddr>>5]=rawDepth;
    }
}
)GLSL";
inline constexpr char shaderSprite[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) buffer Memory {uint mem[];};
layout(std430,binding=1) readonly buffer Commands {uint data[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(std430,binding=3) readonly buffer TileTable {uint tiles[];};
layout(std430,binding=4) readonly buffer TileIndices {uint indices[];};
layout(location=0) uniform uint start;
layout(location=1) uniform uint count;
layout(location=2) uniform uint originPacked;
layout(location=3) uniform uint tileInfo;
layout(location=4) uniform uint tileTableBase;
uint D(uint b,int i){return data[b+uint(i)];}
int K(uint b,int i){return int(D(b,i));}
float F(uint b,int i){return uintBitsToFloat(D(b,i));}
ivec4 rgba(uint v){return ivec4((uvec4(v)>>uvec4(0,8,16,24))&255u);}
uint packColor(ivec4 a){return uint(a.x)|(uint(a.y)<<8)|(uint(a.z)<<16)|(uint(a.w)<<24);}
ivec4 expand16(uint v){return ivec4((v&31u)<<3,(v>>2)&248u,(v>>7)&248u,(v>>8)&128u);}
bool narrow(int p){return (p&2)!=0 && (p<16||p>=48);}
uint addr(int p,uint base,int bw,ivec2 xy){
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(narrow(p)){h=64;off=((p&8)!=0)?6144:2048;}
    uint a=tab[off+(xy.y&(h-1))*w+(xy.x&(w-1))];
    if(p>=48)a^=49152u;
    return (base*2048u+uint((xy.y/h)*(bw*64/w)+xy.x/w)*65536u+a)&33554431u;
}
void putHalf(uint a,uint v){
    uint index=a>>5,sh=a&16u,old=mem[index],desired;
    do{
        desired=(old&~(65535u<<sh))|((v&65535u)<<sh);
        uint previous=atomicCompSwap(mem[index],old,desired);
        if(previous==old)break;
        old=previous;
    }while(true);
}
int wrapCoord(int x,int n,int mode,int lo,int hi){
    if(mode==0)return x&(n-1);
    if(mode==1)return clamp(x,0,n-1);
    if(mode==2)return clamp(x,lo,max(lo,hi));
    return (x&lo)|hi;
}
struct TextureConfig{
    uint command;int psm;uint base;int bw,width,height,modeU,modeV,minU,maxU,minV,maxV;
    int texa0,texa1,texa2;bool palette,narrowFormat,linear,alphaFix;
    int addrW,addrH,addrOff,addrStride;uint addrBase,addrXor,readShift,readMask;
};
TextureConfig loadTexture(uint b){
    TextureConfig c;
    int textureFlags=K(b,17),p=K(b,14);
    c.command=b;c.psm=p;c.base=D(b,12);c.bw=K(b,13);
    c.width=K(b,15);c.height=K(b,16);
    c.modeU=textureFlags&3;c.modeV=(textureFlags>>2)&3;
    c.minU=K(b,18);c.maxU=K(b,19);c.minV=K(b,20);c.maxV=K(b,21);
    c.texa0=K(b,24);c.texa1=K(b,23);c.texa2=K(b,22);
    c.palette=p>=16&&p<48;
    c.narrowFormat=narrow(p);c.linear=K(b,25)!=0;
    c.alphaFix=p==1||p==2||p==10;
    int w=64,h=32,off=0;
    if(p==19){w=128;h=64;off=10240;}
    else if(p==20){w=128;h=128;off=18432;}
    else if(c.narrowFormat){h=64;off=((p&8)!=0)?6144:2048;}
    c.addrW=w;c.addrH=h;c.addrOff=off;c.addrStride=c.bw*64/w;
    c.addrBase=c.base*2048u;c.addrXor=p>=48?49152u:0u;
    c.readShift=(p==27||p==36)?24u:(p==44?28u:0u);
    if(p==19||p==27)c.readMask=255u;
    else if(p==20||p==36||p==44)c.readMask=15u;
    else if(c.narrowFormat)c.readMask=65535u;
    else c.readMask=(p&1)!=0?16777215u:0xffffffffu;
    return c;
}
uint configAddr(TextureConfig c,ivec2 t){
    uint a=tab[c.addrOff+(t.y&(c.addrH-1))*c.addrW+(t.x&(c.addrW-1))]^c.addrXor;
    return (c.addrBase+uint((t.y/c.addrH)*c.addrStride+t.x/c.addrW)*65536u+a)&33554431u;
}
ivec4 texelAt(TextureConfig c,ivec2 t){
    uint a=configAddr(c,t);
    uint word=mem[a>>5];
    if(c.psm==0)return rgba(word);
    if(c.psm==19)return rgba(D(c.command,64+int((word>>(a&31u))&255u)));
    if(c.psm==20)return rgba(D(c.command,64+int((word>>(a&31u))&15u)));
    uint v=c.psm==1?(word&0x00ffffffu):((word>>(a&31u)>>c.readShift)&c.readMask);
    if(c.palette)return rgba(D(c.command,64+int(v&255u)));
    ivec4 px=c.narrowFormat?expand16(v):rgba(v);
    if(c.alphaFix)px.w=px.w!=0?c.texa1:(c.texa0!=0&&all(equal(px.xyz,ivec3(0)))?0:c.texa2);
    return px;
}
int wrapU(TextureConfig c,int x){return wrapCoord(x,c.width,c.modeU,c.minU,c.maxU);}
int wrapV(TextureConfig c,int y){return wrapCoord(y,c.height,c.modeV,c.minV,c.maxV);}
ivec4 textureTexel(TextureConfig c,ivec2 t){return texelAt(c,ivec2(wrapU(c,t.x),wrapV(c,t.y)));}
ivec4 sampleTexture(TextureConfig c,vec2 uv){
    if(!c.linear)return textureTexel(c,ivec2(uv));
    vec2 p=uv-0.5;
    ivec2 i=ivec2(floor(p));
    vec2 d=fract(p);
    int x0=wrapU(c,i.x),y0=wrapV(c,i.y);
    if(d.x==0.0&&d.y==0.0)return texelAt(c,ivec2(x0,y0));
    int x1=wrapU(c,i.x+1),y1=wrapV(c,i.y+1);
    if(d.x==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x0,y1))),d.y)+0.5);
    if(d.y==0.0)return ivec4(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x)+0.5);
    return ivec4(mix(mix(vec4(texelAt(c,ivec2(x0,y0))),vec4(texelAt(c,ivec2(x1,y0))),d.x),
                     mix(vec4(texelAt(c,ivec2(x0,y1))),vec4(texelAt(c,ivec2(x1,y1))),d.x),d.y)+0.5);
}
bool passTest(int a,int b,int test){
    if(test<2)return test==1;
    if(test<4)return test==2?a<b:a<=b;
    if(test<6)return test==4?a==b:a>=b;
    return test==6?a>b:a!=b;
}
int pickRGB(int sel,int src,int dst){return sel==0?src:sel==1?dst:0;}
ivec4 combineTexture(ivec4 col,ivec4 s,int mode,bool tcc){
    ivec4 outc=s;
    if(mode==0){
        outc.rgb=clamp((s.rgb*col.rgb)>>7,0,255);
        outc.a=tcc?clamp((s.a*col.a)>>7,0,255):col.a;
    }else if(mode==1){
        outc.a=tcc?s.a:col.a;
    }else if(mode==2){
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?clamp(s.a+col.a,0,255):col.a;
    }else{
        outc.rgb=clamp(((s.rgb*col.rgb)>>7)+col.a,0,255);
        outc.a=tcc?s.a:col.a;
    }
    return outc;
}
uint framebufferRGBA(int fp,uint rawColor){
    if(fp==2||fp==10)return packColor(expand16(rawColor));
    if(fp==1)return (rawColor&0x00ffffffu)|0x80000000u;
    return rawColor;
}
ivec3 blendRGB(uint b,ivec4 src,ivec4 dst){
    int alphaReg=K(b,9);
    int asel=alphaReg&3,bsel=(alphaReg>>2)&3,csel=(alphaReg>>4)&3,dsel=(alphaReg>>6)&3;
    int cAlpha=csel==0?src.a:csel==1?dst.a:K(b,10);
    ivec3 blended;
    if((alphaReg&255)==0x44)blended=(((src.rgb-dst.rgb)*src.a)>>7)+dst.rgb;
    else{
        ivec3 av=ivec3(pickRGB(asel,src.r,dst.r),pickRGB(asel,src.g,dst.g),pickRGB(asel,src.b,dst.b));
        ivec3 bv=ivec3(pickRGB(bsel,src.r,dst.r),pickRGB(bsel,src.g,dst.g),pickRGB(bsel,src.b,dst.b));
        ivec3 dv=ivec3(pickRGB(dsel,src.r,dst.r),pickRGB(dsel,src.g,dst.g),pickRGB(dsel,src.b,dst.b));
        blended=((av-bv)*cAlpha>>7)+dv;
    }
    return (K(b,26)&8)!=0?clamp(blended,0,255):(blended&255);
}
void localWritePixel(uint b,ivec4 src,uint z,int fp,int zp,uint colorAddr,uint depthAddr,
                     inout uint rawColor,inout uint rawDepth,
                     inout bool colorLoaded,inout bool depthLoaded,
                     inout bool touchedColor,inout bool touchedDepth){
    int test=K(b,8),fail=0;
    bool pass=(test&1)==0||passTest(src.a,(test>>4)&255,(test>>1)&7);
    bool writeRgb=true,writeAlpha=true,writeDepth=true;
    if(!pass){
        fail=(test>>12)&3;
        if(fail==0)return;
        if(fail==1)writeDepth=false;
        else if(fail==2){writeRgb=false;writeAlpha=false;}
        else{writeDepth=false;if(fp==0)writeAlpha=false;}
    }
    bool preserveDestinationAlpha=writeRgb&&!writeAlpha&&fp==0;
    if(writeRgb||writeAlpha){
        int flags=K(b,26);
        if((flags&2)!=0){
            if(!colorLoaded&&!touchedColor){
                uint v=mem[colorAddr>>5];
                rawColor=(fp==2||fp==10)?((v>>(colorAddr&31u))&65535u):v;
                colorLoaded=true;
            }
            ivec4 dst=rgba(framebufferRGBA(fp,rawColor));
            if(!((flags&4)!=0&&(src.a&128)==0))src.rgb=blendRGB(b,src,dst);
        }
        if(writeAlpha&&(flags&16)!=0&&fp!=1)src.a|=128;
        uint pixel=packColor(clamp(src,0,255));
        if(preserveDestinationAlpha){
            uint cur=(touchedColor||colorLoaded)?rawColor:mem[colorAddr>>5];
            pixel=(pixel&0x00ffffffu)|(cur&0xff000000u);
        }
        if(fp==2||fp==10)
            pixel=((pixel>>3)&31u)|((pixel>>6)&992u)|((pixel>>9)&31744u)|((pixel>>16)&32768u);
        rawColor=(fp==2||fp==10)?(pixel&65535u):pixel;
        touchedColor=true;colorLoaded=true;
    }
    if(writeDepth&&D(b,11)==0u){
        rawDepth=(zp==50||zp==58)?(z&65535u):(zp==49?(z&0x00ffffffu):z);
        touchedDepth=true;depthLoaded=true;
    }
}
vec2 pos(uint b,int i){return vec2(F(b,i),F(b,i+1));}
vec3 stq(uint b,int i){return vec3(F(b,i+4),F(b,i+5),F(b,i+6));}
void main(){
    ivec2 origin=ivec2(int(originPacked&0xffffu),int(originPacked>>16u));
    ivec2 xy=origin+ivec2(gl_GlobalInvocationID.xy);
    int fp=K(start,4),zp=K(start,7);
    uint fbBase=D(start,2),fbw=D(start,3),zBase=D(start,6);
    uint colorAddr=addr(fp,fbBase,int(fbw),xy),depthAddr=addr(zp,zBase,int(fbw),xy);
    uint rawColor=0,rawDepth=0;
    bool colorLoaded=false,depthLoaded=false,touchedColor=false,touchedDepth=false;
    uint drkListOff=0u,drkListCnt=count;
    bool drkSequential=(tileInfo&0x80000000u)!=0u;
    if(!drkSequential){
        int drkTx=int(xy.x>>5)-int(tileInfo&0xFFu);
        int drkTy=int(xy.y>>5)-int((tileInfo>>8u)&0xFFu);
        uint drkCellsW=(tileInfo>>16u)&0xFFu;
        uint drkEntry=(tileTableBase+uint(drkTy)*drkCellsW+uint(drkTx))*2u;
        drkListOff=tiles[drkEntry];
        drkListCnt=tiles[drkEntry+1u];
        drkListCnt=min(drkListCnt,count);
    }
    for(uint j=0;j<drkListCnt;j++){
        uint drkIndex=drkSequential?j:indices[drkListOff+j];
        uint b=start+drkIndex*320u;
        if(xy.x<K(b,0)||xy.y<K(b,1)||xy.x>K(b,30)||xy.y>K(b,31))continue;
        vec2 a=pos(b,32),v1=pos(b,40),p=vec2(xy)+0.5;
        vec2 t=(p-min(a,v1))/max(abs(v1-a),vec2(1));
        vec2 uv=mix(stq(b,32).xy,stq(b,40).xy,t);
        uint z=D(b,42);
        int test=K(b,8),zt=(test>>17)&3;
        if(zt==0)continue;
        if(zt==2||zt==3){
            if(!depthLoaded&&!touchedDepth){
                uint dv=mem[depthAddr>>5];
                rawDepth=(zp==50||zp==58)?((dv>>(depthAddr&31u))&65535u):
                         (zp==49?(dv&0x00ffffffu):dv);
                depthLoaded=true;
            }
            if((zt==2&&z<rawDepth)||(zt==3&&z<=rawDepth))continue;
        }
        int flags=K(b,26);
        ivec4 col=rgba(D(b,43));
        if((flags&1)!=0)col=combineTexture(col,sampleTexture(loadTexture(b),uv),K(b,28)&3,(K(b,28)&4)!=0);
        if((flags&64)!=0){
            int fog=clamp(int(D(b,47)),0,255);
            ivec3 fogColor=rgba(D(b,29)).rgb;
            col.rgb=((col.rgb*fog)>>8)+(fogColor*(255-fog)>>8);
        }
        localWritePixel(b,col,z,fp,zp,colorAddr,depthAddr,rawColor,rawDepth,
                        colorLoaded,depthLoaded,touchedColor,touchedDepth);
    }
    if(touchedColor){
        if(fp==2||fp==10)putHalf(colorAddr,rawColor);
        else if(fp==1)mem[colorAddr>>5]=(mem[colorAddr>>5]&0xff000000u)|(rawColor&0x00ffffffu);
        else mem[colorAddr>>5]=rawColor;
    }
    if(touchedDepth){
        if(zp==50||zp==58)putHalf(depthAddr,rawDepth);
        else if(zp==49)mem[depthAddr>>5]=(mem[depthAddr>>5]&0xff000000u)|(rawDepth&0x00ffffffu);
        else mem[depthAddr>>5]=rawDepth;
    }
}
)GLSL";
}
