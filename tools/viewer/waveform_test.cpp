#include "waveform.hpp"
#include "veingine/assets/file.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace a=veingine::assets;namespace v=veingine::tools::viewer;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Waveform: %s\n",label);exit(1);}}
struct Payload {const void *bytes;size_t size;};
static bool write_payload(FILE *file,void *opaque){const auto &p=*static_cast<const Payload *>(opaque);return fwrite(p.bytes,1,p.size,file)==p.size;}
int main(int argc,char **argv){
    // Numeric stereo algorithm fixture, not rendered or synthesized audio.
    const float samples[]{-.2f,.7f, -.8f,.1f, .4f,-.5f};
    v::WaveformEnvelope envelope{};
    check(v::waveform_reduce({3,2,48000,samples},&envelope)&&envelope.meta.peak==.8f&&envelope.meta.channels==2,"stereo peak and channel separation");
    check(envelope.bins[0][0].min==-.2f&&envelope.bins[1][0].max==.7f&&
          envelope.bins[0][v::waveform_width-1].max==.4f&&envelope.bins[1][v::waveform_width-1].min==-.5f,"short clip bins");
    const float invalid[]{1.1f};const auto prior=envelope;
    check(!v::waveform_reduce({1,1,1,invalid},&envelope)&&!memcmp(&prior,&envelope,sizeof(prior)),"invalid amplitude fails without output mutation");
    // A malformed encoded payload must fail before any GL finalizer runs.
    auto *invalid_server=a::asset_server_create({nullptr,1,1,1,1,128,4096,65536,256});
    a::AssetTypeId invalid_type{};a::AssetHandle invalid_handle{};const uint8_t malformed[12]{};
    check(invalid_server&&a::asset_register(invalid_server,v::waveform_asset_loader(a::PcmEncoding::wav),&invalid_type)==a::ASSET_OK&&
          a::asset_request_memory(invalid_server,invalid_type,"invalid.wav",0,malformed,sizeof(malformed),&invalid_handle)==a::ASSET_OK,"malformed waveform request");
    a::AssetInfo bad_info{};
    for(unsigned i=0;i<2000;++i){a::asset_pump(invalid_server,1);check(a::asset_info(invalid_server,invalid_handle,&bad_info)==a::ASSET_OK,"malformed asset info");if(!bad_info.pending)break;usleep(1000);}
    check(!bad_info.pending&&bad_info.state==a::ASSET_FAILED&&bad_info.error.status==a::ASSET_DECODE,"malformed waveform refused");
    check(a::asset_release(invalid_server,invalid_handle)==a::ASSET_OK&&a::asset_stats(invalid_server).payload_bytes==0,"failure payload reclaimed");a::asset_server_destroy(invalid_server);
    if(argc==1)return 0;
    if(argc>3)return 2;
    a::PcmData pcm{};
    check(a::pcm_read_wav_file(argv[1],16u*1024u*1024u,&pcm).status==a::ASSET_OK,"read actual WAV");
    check(v::waveform_reduce(pcm,&envelope),"actual decoded PCM envelope");
    float peak=0;
    for(size_t i=0;i<size_t(pcm.frames)*pcm.channels;++i)peak=fmaxf(peak,fabsf(pcm.samples[i]));
    check(envelope.meta.frames==pcm.frames&&envelope.meta.rate==pcm.rate&&envelope.meta.channels==pcm.channels&&envelope.meta.peak==peak,"exact native metadata and independent peak");
    constexpr size_t rgba_size=size_t(v::waveform_width)*v::waveform_height*4;
    auto *rgba=static_cast<uint8_t *>(malloc(rgba_size));check(rgba,"raster allocation");
    check(v::waveform_raster(envelope,rgba,rgba_size),"actual raster");
    size_t cyan=0;for(size_t i=0;i<rgba_size;i+=4)cyan+=rgba[i]==70&&rgba[i+1]==203&&rgba[i+2]==219;
    check(cyan>=v::waveform_width,"measured waveform drawn");free(rgba);
    // Native conversion fixture uses ONLY the provided recording's decoded samples.
    const size_t bytes=a::pcm_asset_size(pcm.frames,pcm.channels);
    void *encoded=malloc(bytes);check(encoded&&a::pcm_asset_encode(encoded,bytes,pcm.samples,pcm.frames,pcm.channels,pcm.rate),"native encode actual recording");
    auto *server=a::asset_server_create({nullptr,2,1,1,1,256,16u*1024u*1024u,32u*1024u*1024u,64*1024});
    a::AssetTypeId type{};a::AssetHandle handle{};
    check(server&&a::asset_register(server,a::pcm_source_loader(a::PcmEncoding::native),&type)==a::ASSET_OK&&
          a::asset_request_memory(server,type,"recording.pcm",0,encoded,bytes,&handle)==a::ASSET_OK,"native AssetServer decode");
    a::AssetInfo info{};
    for(unsigned i=0;i<3000;++i){a::asset_pump(server,2);check(a::asset_info(server,handle,&info)==a::ASSET_OK,"asset_info");if(!info.pending)break;usleep(1000);}
    const auto *decoded=static_cast<const a::PcmData *>(a::asset_get(server,handle,type));
    v::WaveformEnvelope native{};check(decoded&&v::waveform_reduce(*decoded,&native),"native waveform");
    check(native.meta.frames==envelope.meta.frames&&native.meta.channels==envelope.meta.channels&&native.meta.rate==envelope.meta.rate&&
          native.meta.peak==envelope.meta.peak&&!memcmp(native.bins,envelope.bins,sizeof(native.bins)),"native/WAV exact waveform parity");
    if(argc==3){Payload p{encoded,bytes};check(a::write_file_atomic(argv[2],true,write_payload,&p),"new native fixture (no overwrite)");}
    printf("Waveform actual recording: %u frames, %u Hz, %u channels, peak %.9f, colored pixels %zu\n",pcm.frames,pcm.rate,pcm.channels,double(peak),cyan);
    a::asset_release(server,handle);a::asset_server_destroy(server);free(encoded);a::pcm_free_file(&pcm);
}
