#pragma once
namespace drakengard::gpu_detail {
inline constexpr char shader[] = R"GLSL(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(std430,binding=0) buffer Memory {uint mem[];};
layout(std430,binding=1) readonly buffer Commands {uint data[];};
layout(std430,binding=2) readonly buffer Swizzle {uint tab[];};
layout(location=0) uniform uint start;
uint c(int i){return data[start+uint(i)];}
int k(int i){return int(c(i));}
float f(int i){return uintBitsToFloat(c(i));}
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
uint readAt(int p,uint a){
    uint v=mem[a>>5]>>(a&31u);
    if(p==19)return v&255u;
    if(p==20)return v&15u;
    if(p==27)return v>>24;
    if(p==36)return (v>>24)&15u;
    if(p==44)return v>>28;
    if(narrow(p))return v&65535u;
    return (p&1)!=0?v&16777215u:v;
}
void put(int p,uint a,uint v){
    if(narrow(p)){
        uint sh=a&16u;
        atomicAnd(mem[a>>5],~(65535u<<sh));
        atomicOr(mem[a>>5],(v&65535u)<<sh);
    }else if((p&1)!=0)mem[a>>5]=(mem[a>>5]&0xff000000u)|(v&16777215u);
    else mem[a>>5]=v;
}
int wrapCoord(int x,int n,int mode,int lo,int hi){
    if(mode==0)return x&(n-1);
    if(mode==1)return clamp(x,0,n-1);
    if(mode==2)return clamp(x,lo,max(lo,hi));
    return (x&lo)|hi;
}
ivec4 texel(ivec2 t){
    t.x=wrapCoord(t.x,k(15),k(17)&3,k(18),k(19));
    t.y=wrapCoord(t.y,k(16),(k(17)>>2)&3,k(20),k(21));
    int p=k(14);
    uint v=readAt(p,addr(p,c(12),k(13),t));
    if(p>=16&&p<48)return rgba(c(64+int(v&255u)));
    ivec4 a=narrow(p)?expand16(v):rgba(v);
    if(narrow(p)||(p&1)!=0)a.w=a.w!=0?k(23):(k(24)!=0&&all(equal(a.xyz,ivec3(0)))?0:k(22));
    return a;
}
ivec4 filtered(vec2 uv){
    if(k(25)==0)return texel(ivec2(uv));
    vec2 p=uv-0.5;
    ivec2 i=ivec2(floor(p));
    vec2 d=fract(p);
    return ivec4(mix(mix(vec4(texel(i)),vec4(texel(i+ivec2(1,0))),d.x),
                     mix(vec4(texel(i+ivec2(0,1))),vec4(texel(i+ivec2(1,1))),d.x),d.y)+0.5);
}
bool passTest(int a,int b,int test){
    if(test<2)return test==1;
    if(test<4)return test==2?a<b:a<=b;
    if(test<6)return test==4?a==b:a>=b;
    return test==6?a>b:a!=b;
}
ivec3 operand(int id,ivec4 src,ivec4 dst){
    return id==0?src.rgb:id==1?dst.rgb:ivec3(0);
}
void writePixel(ivec2 xy,ivec4 src,uint z){
    int test=k(8),fail=0;
    if((test&1)!=0&&!passTest(src.a,(test>>4)&255,(test>>1)&7)){
        fail=(test>>12)&3;
        if(fail==0)return;
    }
    int fp=k(4),zp=k(7);
    uint a=addr(fp,c(2),k(3),xy),b=addr(zp,c(6),k(3),xy);
    uint old=readAt(fp,a);
    ivec4 dst=narrow(fp)?expand16(old):rgba(old);
    if((fp&1)!=0)dst.a=128;
    else if((test&16384)!=0&&((test>>15)&1)!=(dst.a>>7))return;
    int zt=(test>>17)&3;
    if(zt==0||(zt==2&&z<readAt(zp,b))||(zt==3&&z<=readAt(zp,b)))return;
    int flags=k(26);
    if(fail!=2){
        if((flags&2)!=0&&((flags&4)==0||src.a>=128)){
            int r=k(9),m=(r>>4)&3;
            int fac=m==0?src.a:m==1?dst.a:k(10);
            ivec3 rgb=((operand(r&3,src,dst)-operand((r>>2)&3,src,dst))*fac>>7)+operand((r>>6)&3,src,dst);
            src.rgb=(flags&8)!=0?clamp(rgb,0,255):(rgb&255);
        }
        if((flags&16)!=0)src.a|=128;
        if(fail==3)src.a=dst.a;
        uint outv=packColor(src);
        outv=(outv&~c(5))|(packColor(dst)&c(5));
        if(narrow(fp))outv=((outv>>3)&31u)|((outv>>6)&992u)|((outv>>9)&31744u)|((outv>>16)&32768u);
        put(fp,a,outv);
    }
    if(fail!=1&&fail!=3&&k(11)==0)put(zp,b,z);
}
vec2 pos(int i){return vec2(f(i),f(i+1));}
vec3 stq(int i){return vec3(f(i+4),f(i+5),f(i+6));}
float edge(vec2 a,vec2 b){return a.x*b.y-a.y*b.x;}
void main(){
    ivec2 xy=ivec2(gl_GlobalInvocationID.xy)+ivec2(k(0),k(1));
    if(xy.x>k(30)||xy.y>k(31))return;
    vec2 p=vec2(xy)+0.5,a=pos(32),b=pos(40),d=pos(48);
    int typ=k(27),flags=k(26);
    vec3 w=vec3(1,0,0);
    int last=32;
    vec2 uv=vec2(0);
    if(typ==6){
        last=40;
        vec2 t=(p-min(a,b))/max(abs(b-a),vec2(1));
        uv=mix(stq(32).xy,stq(40).xy,t);
        w=vec3(0,1,0);
    }else if(typ>=3){
        float den=edge(b-a,d-a);
        if(den==0.0)return;
        w=vec3(edge(b-p,d-p),edge(d-p,a-p),edge(a-p,b-p))/den;
        if(any(lessThan(w,vec3(0))))return;
        last=48;
    }else if(typ!=0){
        vec2 v=b-a;
        float t=clamp(dot(p-a,v)/max(dot(v,v),0.00001),0.0,1.0);
        if(length(a+t*v-p)>0.71)return;
        w=vec3(1-t,t,0);last=40;
    }
    ivec4 col=rgba(c(last+3));
    if((flags&32)!=0&&typ!=6)col=ivec4(vec4(rgba(c(35)))*w.x+vec4(rgba(c(43)))*w.y+vec4(rgba(c(51)))*w.z+0.5);
    if((flags&1)!=0){
        if(typ!=6){
            vec3 q=stq(32)*w.x+stq(40)*w.y+stq(48)*w.z;
            uv=q.xy/max(abs(q.z),0.0000001);
        }
        ivec4 s=filtered(uv);
        int mode=k(28)&3;
        ivec4 r=s;
        if(mode!=1)r.rgb=(s.rgb*col.rgb>>7)+(mode>=2?col.a:0);
        if(mode==0)r.a=(s.a*col.a)>>7;
        if(mode==2)r.a+=col.a;
        if((k(28)&4)==0)r.a=col.a;
        col=clamp(r,0,255);
    }
    if((flags&64)!=0){
        int fog=int(dot(w,vec3(k(39),k(47),k(55))));
        col.rgb=(col.rgb*fog>>8)+(rgba(c(29)).rgb*(255-fog)>>8);
    }
    uint z=c(last+2);
    if(typ!=6&&typ!=0)z=uint(clamp(dot(w,vec3(c(34),c(42),c(50))),0.0,4294967040.0));
    writePixel(xy,col,z);
}
)GLSL";
}
