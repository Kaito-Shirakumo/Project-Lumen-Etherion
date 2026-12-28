// Included from pmcs_movie.cpp. CNFP01 supplies one Annex B access unit per call.
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <deque>
#include <memory>
#include <cstring>

namespace {
constexpr int width=1280,height=720;
struct Movie {
    struct Close {
        void operator()(AMediaCodec* codec) const {
            AMediaCodec_stop(codec);
            AMediaCodec_delete(codec);
        }
    };
    std::unique_ptr<AMediaCodec,Close> decoder;
    std::deque<uint32_t> slots;
    uint32_t callback=0,user=0,data=0,length=0,frames=0;
    double pts=0;
    int32_t stride=width,slice=height,color=19;

    bool open() {
        // Request the Android software AVC decoder for predictable planar YUV.
        decoder.reset(AMediaCodec_createCodecByName("c2.android.avc.decoder"));
        if (!decoder) decoder.reset(AMediaCodec_createDecoderByType("video/avc"));
        if (!decoder) return false;
        AMediaFormat* format=AMediaFormat_new();
        AMediaFormat_setString(format,AMEDIAFORMAT_KEY_MIME,"video/avc");
        AMediaFormat_setInt32(format,AMEDIAFORMAT_KEY_WIDTH,width);
        AMediaFormat_setInt32(format,AMEDIAFORMAT_KEY_HEIGHT,height);
        AMediaFormat_setInt32(format,AMEDIAFORMAT_KEY_COLOR_FORMAT,19);
        bool ok=AMediaCodec_configure(decoder.get(),format,nullptr,nullptr,0)==AMEDIA_OK;
        AMediaFormat_delete(format);
        if (!ok || AMediaCodec_start(decoder.get())!=AMEDIA_OK) {
            decoder.reset();
            return false;
        }
        return true;
    }

    bool receive(Cpu* c,uint32_t work,int64_t timeout) {
        while (!slots.empty()) {
            AMediaCodecBufferInfo info{};
            auto index=AMediaCodec_dequeueOutputBuffer(decoder.get(),&info,timeout);
            if (index==AMEDIACODEC_INFO_TRY_AGAIN_LATER) return true;
            if (index==AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
            if (index==AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                AMediaFormat* fmt=AMediaCodec_getOutputFormat(decoder.get());
                if (!fmt) return false;
                AMediaFormat_getInt32(fmt,"stride",&stride);
                AMediaFormat_getInt32(fmt,"slice-height",&slice);
                AMediaFormat_getInt32(fmt,AMEDIAFORMAT_KEY_COLOR_FORMAT,&color);
                AMediaFormat_delete(fmt);
                if (!slice) slice=height;
                continue;
            }
            if (index<0) return false;
            size_t size=0;
            auto* src=AMediaCodec_getOutputBuffer(decoder.get(),index,&size);
            const size_t plane=size_t(stride)*slice;
            const bool valid=src && info.size>0 && info.offset>=0 && stride>=width && slice>=height &&
                plane+plane/2+info.offset<=size && (color==19 || color==21 || color==0x7f420888);
            const uint32_t addr=slots.front();
            if (valid) {
                src+=info.offset;
                auto* dst=(uint8_t*)mem::ptr(addr);
                for (int y=0;y<height;++y) std::memcpy(dst+y*width,src+y*stride,width);
                dst+=width*height; src+=plane;
                for (int y=0;y<height/2;++y) {
                    if (color==21) { std::memcpy(dst,src+y*stride,width); dst+=width; }
                    else for (int x=0;x<width/2;++x) {
                        auto uv=y*(stride/2)+x;
                        *dst++=src[uv];
                        *dst++=src[plane/4+uv];
                    }
                }
            }
            AMediaCodec_releaseOutputBuffer(decoder.get(),index,false);
            if (!valid) return (info.flags&AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)!=0;
            slots.pop_front();
            st32(work,1); st32(work+4,work+16); st32(work+8,user);
            st32(work+16,work+32); stf64(work+40,double(info.presentationTimeUs)/1000.);
            st32(work+32+68,addr);
            ++frames;
            guest_call(c,callback,{work});
            if (info.flags&AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) break;
        }
        return true;
    }

    bool execute(Cpu* c,uint32_t work,uint32_t addr) {
        if (!length || !data || !addr || !callback || !user || (!decoder && !open())) return false;
        if (!receive(c,work,0) || slots.size()>=32) return false;
        auto index=AMediaCodec_dequeueInputBuffer(decoder.get(),100000);
        if (index<0) return false;
        size_t size=0;
        auto* dst=AMediaCodec_getInputBuffer(decoder.get(),index,&size);
        if (!dst || size<length) { decoder.reset(); slots.clear(); return false; }
        std::memcpy(dst,mem::ptr(data),length);
        if (AMediaCodec_queueInputBuffer(decoder.get(),index,0,length,uint64_t(pts*1000),0)!=AMEDIA_OK)
            return false;
        slots.push_back(addr);
        return receive(c,work,1000);
    }
    void finish(Cpu* c,uint32_t work) {
        auto index=AMediaCodec_dequeueInputBuffer(decoder.get(),100000);
        if (index>=0) AMediaCodec_queueInputBuffer(decoder.get(),index,0,0,0,AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
        receive(c,work,100000);
        decoder.reset();
    }
};
