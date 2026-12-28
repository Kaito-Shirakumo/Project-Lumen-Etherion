#define NOMINMAX
#include "../runtime.h"
#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mftransform.h>
#include <wrl/client.h>
#include <deque>
#include <cmath>

namespace {
using Microsoft::WRL::ComPtr;
constexpr GUID h264Decoder = {0x62ce7e72,0x4c71,0x4d20,{0xb1,0x5d,0x45,0x28,0x31,0xa8,0x7d,0x9d}};
constexpr DWORD width=1280,height=720,bytes=width*height*3/2;
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){if(SUCCEEDED(hr)) CoUninitialize();}
};
void enterCOM(){static thread_local Apartment apartment;}
#define TRYMF(expr) do { HRESULT hr_=(expr); if(FAILED(hr_)){LOG("[movie] %s: %08X",#expr,unsigned(hr_)); return false;} }while(0)

// The CNFP01 demuxer supplies Annex B access units. The game owns a single
// decoder and a ring of 32 NV12 images. Retain one slot per delayed frame.
struct Movie {
    ComPtr<IMFTransform> decoder;
    std::deque<uint32_t> slots;
    uint32_t callback=0,user=0,data=0,length=0,frames=0;
    double pts=0;
    DWORD size=bytes;
    bool outputType(){
        for(DWORD i=0;;++i){
            ComPtr<IMFMediaType> type;
            TRYMF(decoder->GetOutputAvailableType(0,i,&type));
            GUID subtype{};
            if(FAILED(type->GetGUID(MF_MT_SUBTYPE,&subtype)) || subtype!=MFVideoFormat_NV12) continue;
            UINT32 w=0,h=0;
            TRYMF(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&h));
            LOG("[movie] output type %ux%u",w,h);
            if(w!=width || h!=height) return false;
            TRYMF(decoder->SetOutputType(0,type.Get(),0));
            MFT_OUTPUT_STREAM_INFO info{};
            TRYMF(decoder->GetOutputStreamInfo(0,&info));
            size=std::max<DWORD>(bytes,info.cbSize);
            return true;
        }
    }
    bool open(){
        enterCOM();
        TRYMF(CoCreateInstance(h264Decoder,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&decoder)));
        ComPtr<IMFAttributes> attrs;
        constexpr GUID lowLatency={0x9c27891a,0xed7a,0x40e1,{0x88,0xe8,0xb2,0x27,0x27,0xa0,0x24,0xee}};
        if(SUCCEEDED(decoder->GetAttributes(&attrs))) attrs->SetUINT32(lowLatency,TRUE);
        ComPtr<IMFMediaType> type;
        TRYMF(MFCreateMediaType(&type));
        TRYMF(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
        TRYMF(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264));
        TRYMF(MFSetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,width,height));
        TRYMF(MFSetAttributeRatio(type.Get(),MF_MT_FRAME_RATE,2997,100));
        TRYMF(type->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive));
        TRYMF(decoder->SetInputType(0,type.Get(),0));
        if(!outputType()) return false;
        TRYMF(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0));
        TRYMF(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0));
        return true;
    }
    bool receive(Cpu* c,uint32_t work){
        while(!slots.empty()){
            ComPtr<IMFSample> sample;
            ComPtr<IMFMediaBuffer> buffer;
            TRYMF(MFCreateSample(&sample));
            TRYMF(MFCreateMemoryBuffer(size,&buffer));
            TRYMF(sample->AddBuffer(buffer.Get()));
            MFT_OUTPUT_DATA_BUFFER output{};
            output.pSample=sample.Get();
            DWORD status=0;
            HRESULT hr=decoder->ProcessOutput(0,1,&output,&status);
            if(output.pEvents) output.pEvents->Release();
            if(hr==MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
            if(hr==MF_E_TRANSFORM_STREAM_CHANGE){if(!outputType()) return false; continue;}
            TRYMF(hr);
            LONGLONG time=0;
            TRYMF(sample->GetSampleTime(&time));
            BYTE* p=nullptr;
            DWORD length=0;
            TRYMF(buffer->Lock(&p,nullptr,&length));
            const uint32_t addr=slots.front();
            if(length>=bytes) std::memcpy(mem::ptr(addr),p,bytes);
            buffer->Unlock();
            if(length<bytes) return false;
            slots.pop_front();
            // H264DEC output list and frame fields read by 024375BC / 02436248.
            st32(work,1); st32(work+4,work+16); st32(work+8,user);
            st32(work+16,work+32);
            stf64(work+40,double(time)/10000.);
            st32(work+32+68,addr);
            if(++frames==1 || frames%300==0)
                LOG("[movie] NV12 frame %u pts %.1f buffer %08X",frames,double(time)/10000.,addr);
            guest_call(c,callback,{work});
        }
        return true;
    }
    bool execute(Cpu* c,uint32_t work,uint32_t addr){
        enterCOM();
        if(!data || !length || !addr || !callback || !user || slots.size()>=32) return false;
        if(!decoder && !open()) return false;
        ComPtr<IMFSample> sample;
        ComPtr<IMFMediaBuffer> buffer;
        TRYMF(MFCreateSample(&sample));
        TRYMF(MFCreateMemoryBuffer(length,&buffer));
        BYTE* p=nullptr;
        TRYMF(buffer->Lock(&p,nullptr,nullptr));
        std::memcpy(p,mem::ptr(data),length);
        buffer->Unlock();
        TRYMF(buffer->SetCurrentLength(length));
        TRYMF(sample->AddBuffer(buffer.Get()));
        TRYMF(sample->SetSampleTime(std::llround(pts*10000.)));
        TRYMF(sample->SetSampleDuration(333667));
        TRYMF(decoder->ProcessInput(0,sample.Get(),0));
        slots.push_back(addr);
        return receive(c,work);
    }
};
#elif defined(__ANDROID__)
#include "pmcs_movie_android.h"
#else
#include <deque>
#include <memory>
#include <cstring>
extern "C" {
#include <libavcodec/avcodec.h>
}

namespace {
constexpr unsigned width=1280,height=720;
struct Movie {
    struct Free {
        void operator()(AVCodecContext* p) const { avcodec_free_context(&p); }
        void operator()(AVFrame* p) const { av_frame_free(&p); }
        void operator()(AVPacket* p) const { av_packet_free(&p); }
    };
    std::unique_ptr<AVCodecContext,Free> decoder;
    std::deque<uint32_t> slots;
    uint32_t callback=0,user=0,data=0,length=0,frames=0;
    double pts=0;

    bool receive(Cpu* c,uint32_t work) {
        std::unique_ptr<AVFrame,Free> f(av_frame_alloc());
        if (!f) return false;
        while (!slots.empty()) {
            int rc=avcodec_receive_frame(decoder.get(),f.get());
            if (rc==AVERROR(EAGAIN) || rc==AVERROR_EOF) return true;
            if (rc<0 || f->width!=width || f->height!=height ||
                (f->format!=AV_PIX_FMT_YUV420P && f->format!=AV_PIX_FMT_YUVJ420P)) return false;
            uint32_t addr=slots.front();
            slots.pop_front();
            auto* out=(uint8_t*)mem::ptr(addr);
            for (int y=0;y<int(height);++y)
                std::memcpy(out+y*width,f->data[0]+y*f->linesize[0],width);
            out+=width*height;
            for (int y=0;y<int(height/2);++y)
                for (unsigned x=0;x<width/2;++x) {
                    *out++=f->data[1][y*f->linesize[1]+int(x)];
                    *out++=f->data[2][y*f->linesize[2]+int(x)];
                }
            st32(work,1); st32(work+4,work+16); st32(work+8,user);
            st32(work+16,work+32); stf64(work+40,double(f->pts)/10000.);
            st32(work+32+68,addr);
            ++frames;
            guest_call(c,callback,{work});
        }
        return true;
    }
    bool execute(Cpu* c,uint32_t work,uint32_t addr) {
        if (!data || !length || !addr || !callback || !user || slots.size()>=32) return false;
        if (!decoder) {
            auto* codec=avcodec_find_decoder(AV_CODEC_ID_H264);
            decoder.reset(avcodec_alloc_context3(codec));
            if (!codec || !decoder || avcodec_open2(decoder.get(),codec,nullptr)<0) {
                decoder.reset();
                return false;
            }
        }
        std::unique_ptr<AVPacket,Free> packet(av_packet_alloc());
        if (!packet || av_new_packet(packet.get(),length)<0) return false;
        std::memcpy(packet->data,mem::ptr(data),length);
        packet->pts=int64_t(pts*10000.);
        if (avcodec_send_packet(decoder.get(),packet.get())<0) return false;
        slots.push_back(addr);
        return receive(c,work);
    }
};
#endif
Movie movie;

}
HLE(h264,H264DECMemoryRequirement){
    st32(arg(c,4),256);
    ret(c,(arg(c,2)==width && arg(c,3)==height)?0:0x100);
}
HLE(h264,H264DECInitParam){movie=Movie{};ret(c,0);}
HLE(h264,H264DECSetParam_FPTR_OUTPUT){movie.callback=arg(c,1);ret(c,0);}
HLE(h264,H264DECSetParam_OUTPUT_PER_FRAME){ret(c,0);}
HLE(h264,H264DECSetParam_USER_MEMORY){movie.user=ld32(arg(c,1));ret(c,0);}
#ifndef _WIN32
HLE(h264,H264DECOpen){ret(c,0);}
#else
HLE(h264,H264DECOpen){enterCOM();auto hr=MFStartup(MF_VERSION,MFSTARTUP_LITE);LOG("[movie] startup %08X",unsigned(hr));ret(c,SUCCEEDED(hr)?0:0x100);}
#endif
HLE(h264,H264DECBegin){ret(c,0);}
HLE(h264,H264DECSetBitstream){
    movie.data=arg(c,1);movie.length=arg(c,2);movie.pts=c->f[1].ps0;
    ret(c,0);
}
HLE(h264,H264DECExecute){
    ret(c,movie.execute(c,arg(c,0),arg(c,1))?0x80:0x100);
}
HLE(h264,H264DECEnd){
    if(movie.decoder){
#ifdef _WIN32
        enterCOM();
        movie.decoder->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN,0);
        movie.receive(c,arg(c,0));
        movie.decoder.Reset();
#elif defined(__ANDROID__)
        movie.finish(c,arg(c,0));
#else
        avcodec_send_packet(movie.decoder.get(), nullptr);
        movie.receive(c,arg(c,0));
        movie.decoder.reset();
#endif
        movie.slots.clear();
    }
    ret(c,0);
}
HLE(h264,H264DECClose){
    LOG("[movie] closed after %u frames",movie.frames);
    movie=Movie{};
#ifdef _WIN32
    MFShutdown();
#endif
    ret(c,0);
}

// CNFP01's only DMA client copies one NV12 frame as unswapped words.
// Complete synchronously before publishing the fence to the guest.
HLE(dmae,DMAECopyMem){
    uint32_t dst=arg(c,0),src=arg(c,1);
    uint64_t count=uint64_t(arg(c,2))*4;
    if(!dst || !src || arg(c,3) || count+dst>0x100000000ull || count+src>0x100000000ull)
        return ret64(c,0);
    std::memmove(mem::ptr(dst),mem::ptr(src),count);
    ret64(c,1);
}
HLE(dmae,DMAEWaitDone){ret(c,arg(c,1)!=0);}
