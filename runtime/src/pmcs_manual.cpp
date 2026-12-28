#include "runtime.h"
#include "imgui_internal.h"
#include <cmath>
#include <cstring>
#include "game_languages.h"
#include "Cafe/HW/Latte/Core/Latte.h"
#include "Cafe/HW/Latte/LatteAddrLib/LatteAddrLib.h"
#include "gfx/vulkan/bc_reference.h"
#include <fstream>
#include <filesystem>

extern "C" void imp_gx2_GX2InitTextureRegs(Cpu*);
namespace pmcs::manual {
bool expand_layout(const uint8_t*,size_t,uint8_t*,size_t);
using Bytes=std::vector<uint8_t>;
inline uint32_t be(const Bytes& b,size_t i,int n=4) {
    unsigned v=0;
    while(n--) v=v*256+b.at(i++);
    return v;
}
inline Bytes load(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary);
    if(!f) throw std::runtime_error("Missing manual asset");
    Bytes b{std::istreambuf_iterator<char>(f),{}};
    unsigned size=be(b,4,1)+256*be(b,5,1)+65536*be(b,6,1);
    if (!size || size>0x800000) throw std::runtime_error("Invalid layout size");
    Bytes out(size);
    if(b.size()<16 || !expand_layout(b.data(),b.size(),out.data(),size))
        throw std::runtime_error("Invalid compressed layout");
    return out;
}
inline Bytes decode(const Bytes& b,size_t base,unsigned width,unsigned height,unsigned pitch,unsigned type) {
    unsigned step=gfxvk::bc::block_bytes(type);
    Bytes pixels(width*height*4);
    for(unsigned y=0;y<height;y+=4) for(unsigned x=0;x<width;x+=4) {
        auto off=LatteAddrLib::ComputeSurfaceAddrFromCoordMacroTiled(x/4,y/4,0,0,step*8,pitch,(height+3)/4,1,Latte::E_HWTILEMODE(4),false,0,0);
        if(base+off+step>b.size()) throw std::runtime_error("Invalid texture");
        uint8_t block[64];
        gfxvk::bc::decode_block(b.data()+base+off,type,false,block);
        for(unsigned j=0;j<4 && y+j<height;++j)
            memcpy(&pixels[4*((y+j)*width+x)],block+j*16,4*std::min(4u,width-x));
    }
    return pixels;
}

// Console language order, matching game_languages.h.
static constexpr const char* labels[][2] = {
    {"メニューを開く","ワールドマップにもどる"},
    {"Open menu","Return to world map"},
    {"Ouvrir le menu","Retour à la carte du monde"},
    {"Menü öffnen","Zurück zur Weltkarte"},
    {"Apri il menu","Torna alla mappa del mondo"},
    {"Abrir el menú","Volver al mapa del mundo"},
    {"打开菜单","返回世界地图"},
    {"메뉴 열기","월드맵으로 돌아가기"},
    {"Menu openen","Terug naar de wereldkaart"},
    {"Abrir menu","Voltar ao mapa do mundo"},
    {"Открыть меню","Вернуться на карту мира"},
    {"開啟選單","返回世界地圖"}
};
static_assert(std::size(labels)==game_lang::kLanguages);
// Read the installed font's CMAP and CWDH. The manual uses pop at its
// native cell size, not the larger title font.
inline int glyph(const Bytes& font,unsigned ch) {
    for(unsigned m=be(font,48),k=0;m && k<32;m=be(font,m+8),++k) {
        unsigned lo=be(font,m,2),hi=be(font,m+2,2);
        if(ch<lo || ch>hi) continue;
        switch(be(font,m+4,2)) {
        case 0: return be(font,m+12,2)+ch-lo;
        case 1: return be(font,m+12+2*(ch-lo),2);
        case 2:
            for(unsigned i=0;i<be(font,m+12,2);++i)
                if(be(font,m+14+i*4,2)==ch) return be(font,m+16+i*4,2);
        }
    }
    return -1;
}

struct Letter { int x,y,left,width,advance; };
inline std::vector<Letter> layout(const Bytes& font,const char* text,int& length) {
    std::vector<Letter> result;
    auto metrics=be(font,44);
    while(*text) {
        unsigned ch;
        text+=ImTextCharFromUtf8(&ch,text,nullptr);
        int j=glyph(font,ch);
        if(j<0 || j>be(font,metrics+2,2) || j>=17*31) return {};
        auto p=metrics+8+3*j;
        Letter g{1+j%17*29,1+j/17*33,int8_t(font.at(p)),font.at(p+1),font.at(p+2)};
        result.push_back(g);
        length+=g.advance;
    }
    return result;
}

// The retired manual banner is a quad below Manual/SRT, just like
// BarA and BarB. Bake both rows into one transparent sRGB texture, so
// the game applies its own transforms, visibility, clipping and opacity.
constexpr int width=576, height=224, left=710, top=396;

static void connector(Bytes& image,int i,int endX,int endY) {
    struct Point {float x,y;};
    const float key=i?454.f:422.f;
    const Point path[]={{832,key},{i?876.f:920.f,key},{i?876.f:990.f,i?503.f:float(endY)},
                        {float(endX),float(endY)}};
    for(int y=int(key)-11;y<=endY+3;++y) for(int x=812;x<=993;++x) {
        const float px=x+.5f,py=y+.5f;
        float dist=std::abs(std::hypot(px-823,py-key)-9)-1.5f;
        for(int j=0;j<(i?3:2);++j) {
            const float dx=path[j+1].x-path[j].x,dy=path[j+1].y-path[j].y;
            const float u=px-path[j].x,v=py-path[j].y;
            const float t=std::clamp((u*dx+v*dy)/(dx*dx+dy*dy),0.f,1.f);
            dist=std::min(dist,std::hypot(u-dx*t,v-dy*t)-2.5f);
        }
        if(dist>=.5f) continue;
        auto dst=&image[((y-top)*width+x-left)*4];
        dst[0]=44;dst[1]=131;dst[2]=129;
        dst[3]=uint8_t(255*std::min(1.f,.5f-dist)+.5f);
    }
}

static Bytes compose(int lang) {
    Bytes image(width*height*4);
    const auto root=std::filesystem::u8path(config::game_dir)/"content";
    auto manual=load(root/"Graphics/UI/Fld/Manual.bfres.lz");
    auto font=load(root/"fonts/pop.bffnt.lz");
    if(be(manual,0)!=0x46524553 || be(font,0)!=0x46464e54 ||
       be(font,60,2)!=0x1c20 || be(font,72)!=0x0011001f || be(font,76)!=0x02000400)
        throw std::runtime_error("Unsupported manual or font");
    auto sheet=decode(font,be(font,80),512,1024,128,4);
    // CNFP01 Manual.bfres FTEX records for BarA, BarB and BarSelect.
    auto texture=[&](unsigned pos,unsigned w) {
        if(be(manual,pos)!=0x46544558 || be(manual,pos+8)!=w ||
           be(manual,pos+12)!=86 || be(manual,pos+24)!=0x433 || be(manual,pos+64)!=96)
            throw std::runtime_error("Unexpected manual texture");
        return decode(manual,pos+176+be(manual,pos+176),w,86,96,3);
    };
    auto select=texture(0x7194,368);
    for(int i=0;i<2;++i) {
        auto bar=texture(i?0x7014:0x6f54,342);
        int length=0;
        auto letters=layout(font,labels[lang][i],length);
        if(letters.empty()) throw std::runtime_error("Missing manual glyph");
        // Keep the bevels, circle, paper grain and baked shadow at 1:1.
        // Only stretch the middle strip for longer translations.
        int extra=std::max(0,length-218);
        int w=342+extra;
        if(w>width) throw std::runtime_error("Manual text too wide");
        Bytes pixels(w*86*4);
        for(int y=0;y<86;++y) for(int x=0;x<w;++x) {
            int sx=x;
            if(x>=80) sx=x>=300+extra ? x-extra : 80+(x-80)*220/(220+extra);
            auto* src=&bar[(y*342+sx)*4];
            int dx=x-47,dy=y-(i?38:43);
            // BarSelect contains the native +. Keep its horizontal stroke
            // for minus, sampling unprinted paper above and below it.
            if(dx*dx+dy*dy<=18*18) {
                bool erase=i && std::abs(dy)>1 && std::abs(dx)<=3;
                int u=erase ? 8 : dx, v=erase ? 6 : dy;
                src=&select[((42+v)*368+39+u)*4];
            }
            memcpy(&pixels[(y*w+x)*4],src,4);
        }
        // Match the native font pass: blend coverage in linear light.
        auto linear=[](int v) {
            float t=v/255.f;
            return t<=.04045f?t/12.92f:std::pow((t+.055f)/1.055f,2.4f);
        };
        auto srgb=[](float v) {
            float t=v<=.0031308f?v*12.92f:1.055f*std::pow(v,1/2.4f)-.055f;
            return uint8_t(t*255+.5f);
        };
        for(int shadow=1;shadow>=0;--shadow) {
            int pen=(extra ? 194 : 190)+extra/2-length/2;
            for(auto g:letters) {
                for(int y=0;y<32;++y) for(int x=0;x<g.width;++x) {
                    int alpha=sheet.at(4*((1023-g.y-y)*512+g.x+x));
                    if(!alpha) continue;
                    int col=pen+g.left+x;
                    if(col<0 || col>=w) continue;
                    auto* dst=&pixels[((24+y+shadow)*w+col)*4];
                    constexpr int ink[]={255,253,239};
                    float a=alpha/255.f*(shadow?.28f:1.f);
                    for(int c=0;c<3;++c)
                        dst[c]=srgb(linear(dst[c])*(1-a)+(shadow?0.f:linear(ink[c]))*a);
                }
                pen+=g.advance;
            }
        }
        const int startX=1286-w, centerY=i?567:455;
        connector(image,i,startX+47,centerY);
        for(int y=0;y<86;++y) for(int x=0;x<w;++x) {
            auto src=&pixels[4*(y*w+x)];
            auto dst=&image[4*((centerY-43+y-top)*width+startX+x-left)];
            if(!src[3]) continue;
            if(!dst[3] || src[3]==255) { memcpy(dst,src,4); continue; }
            float a=src[3]/255.f,b=(1-a)*dst[3]/255.f;
            for(int c=0;c<3;++c) dst[c]=srgb((linear(src[c])*a+linear(dst[c])*b)/(a+b));
            dst[3]=uint8_t((a+b)*255+.5f);
        }
    }
    return image;
}

static bool attach(unsigned fres) {
    // Match the exact CNFP01 BarDJB FTEX and its four FP16 vertices.
    const unsigned texture=fres+0x70d8, quad=fres+0x9240;
    if(ld32(texture-4)!=0x46544558 || ld32(fres+0x22c8)!=0x46534850) return false;
    // The resource may be shared across successive menu instances.
    const bool original=ld32(quad)==0xd880d200 && ld32(quad+48)==0x58805200;
    const bool resized=ld32(quad)==0xdc80d700 && ld32(quad+48)==0x5c805700;
    if(!original && !resized) return false;
    // Console language is selected once at startup. Keep the texture alive
    // across menu instances, including queued frames from the closing slide.
    static const unsigned image=[] {
        int lang=game_lang::started();
        // CNFP01 contains eight European language packs.
        if(lang<1 || lang>=game_lang::kLanguages || lang==6 || lang==7 || lang==11) lang=1;
        auto rgba=compose(lang);
        // Keep the cached host overlay outside the restorable guest heap.
        auto addr=mem::host_alloc(rgba.size(),256);
        std::memcpy(mem::ptr(addr),rgba.data(),rgba.size());
        return addr;
    }();
    st32(texture+4,width); st32(texture+8,height);
    st32(texture+20,0x41a); // GX2 RGBA8 sRGB
    st32(texture+32,width*height*4); st32(texture+36,image);
    st32(texture+48,1); st32(texture+52,0); // linear aligned
    st32(texture+56,256); st32(texture+60,width);
    Cpu init{};
    init.r[3]=texture;
    imp_gx2_GX2InitTextureRegs(&init);
    // Keep UVs and vertex colours untouched. Position relative to the
    // native layout origin (centre, positive Y up), not the window.
    for(unsigned j=0;j<4;++j) {
        st16(quad+16*j,j&1 ? 0x5c80 : 0xdc80);   // +/- 288
        st16(quad+16*j+2,j&2 ? 0x5700 : 0xd700); // +/- 112
    }
    stf32(fres+0xcb0,left+width/2-640);
    stf32(fres+0xcb4,360-top-height/2);
    return true;
}
}

// Manual.bfres is shared by every CNFP01 language. Keep the native
// attachments intact but place the inactive groups outside the canvas.
extern "C" void pmcs_manual_resource(Cpu* c, unsigned resource) {
    if (!resource || ld32(c->r[28]+8)!=0x10045100) return;
    const auto fres=ld32(resource+0x27c);
    if (fres<mem::kMem2Start || fres>mem::kMem2End-0xf0000 ||
        ld32(fres)!=0x46524553 || ld32(fres+12)!=0xf0000 ||
        ld32(fres+0x61c)!=0x46534b4c) return;
    auto named=[&](unsigned entry,const char* expected) {
        const auto name=entry+ld32(entry);
        return name>=fres && name<=fres+0xf0000-16 && mem::read_cstr(name)==expected;
    };
    constexpr float hiddenX=4096.f;
    auto hide=[&](unsigned offset,const char* name) {
        if (named(fres+offset,name)) stf32(fres+offset+0x30,hiddenX);
    };
    hide(0xa80,"SRTBarSel");
    hide(0xd00,"pTxtDJB"); // retire the manual text separately from its quad
    if (named(fres+0xc80,"SRTDJB") && named(fres+0xcc0,"BarDJB")) {
        try {
            if (!pmcs::manual::attach(fres)) hide(0xc80,"SRTDJB");
        } catch (const std::exception& e) {
            hide(0xc80,"SRTDJB");
            LOG("[Manual] %s",e.what());
        }
    }
    hide(0xf80,"SRTBtn2");  // settings
    hide(0x1000,"l_BtnDJB"); // green book

    // In and Out animate vertical scale, restoring the X translation
    // from their own base transforms on every sample, even on re-entry.
    for (unsigned offset:{0x79d4u,0x7bfcu}) {
        const auto anim=fres+offset;
        if (ld32(anim)!=0x46534b41 || ld16(anim+20)!=3) continue;
        for (unsigned i:{1u,2u}) {
            const auto track=anim+60+i*24;
            if (!named(track,i==1 ? "SRTBtn2" : "l_BtnDJB")) continue;
            const auto base=track+16+ld32(track+16);
            if (base>=anim && base<=fres+0xf0000-40) stf32(base+28,hiddenX);
        }
    }
}

