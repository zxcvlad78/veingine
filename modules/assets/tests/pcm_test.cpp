#include "../src/internal.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/assets/server.hpp"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace a = veingine::assets;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "PCM assets: %s\n", label);
        exit(1);
    }
}
#if defined(__linux__)
static bool track_allocations;
static size_t allocation_calls,release_calls;
static void *tracked_pcm;
enum class FileFailure {none,header_read,sample_read,close,changed,allocation};
static FileFailure file_failure{};
static bool track_file;
static int tracked_fd=-1;
static int fixture_fd=-1;
static unsigned close_calls{};
static size_t positioned_bytes{};
extern "C" void *__real_malloc(size_t);
extern "C" void __real_free(void *);
extern "C" ssize_t __real_pread(int,void *,size_t,off_t);
extern "C" int __real_close(int);
extern "C" void *__wrap_malloc(size_t size) {
    if(track_allocations){
        ++allocation_calls;
        if(file_failure==FileFailure::allocation)return nullptr;
        return tracked_pcm=__real_malloc(size);
    }
    return __real_malloc(size);
}
extern "C" void __wrap_free(void *p){
    if(p&&p==tracked_pcm){++release_calls;tracked_pcm=nullptr;}
    __real_free(p);
}
extern "C" ssize_t __wrap_pread(int fd,void *output,size_t size,off_t offset){
    if(!track_file)return __real_pread(fd,output,size,offset);
    tracked_fd=fd;
    if(file_failure==FileFailure::header_read||
       (file_failure==FileFailure::sample_read&&offset==44)){
        errno=EACCES;return -1;
    }
    const auto result=__real_pread(fd,output,size,offset);
    if(result>0)positioned_bytes+=size_t(result);
    if(file_failure==FileFailure::changed&&offset==44)
        check(ftruncate(fixture_fd,49)==0,"change fixture after PCM transfer");
    return result;
}
extern "C" int __wrap_close(int fd){
    const int result=__real_close(fd);
    if(track_file&&fd==tracked_fd){
        ++close_calls;
        if(file_failure==FileFailure::close||file_failure==FileFailure::header_read||
           file_failure==FileFailure::sample_read){errno=EIO;return -1;}
    }
    return result;
}
static void begin_file_test(FileFailure mode){
    file_failure=mode;track_allocations=true;track_file=true;
    allocation_calls=release_calls=positioned_bytes=close_calls=0;
    tracked_pcm=nullptr;tracked_fd=-1;
}
static void end_file_test(){
    track_allocations=false;track_file=false;
    check(close_calls==1&&tracked_fd>=0&&fcntl(tracked_fd,F_GETFD)<0&&errno==EBADF,
          "positioned source closed exactly once");
}
#endif
static a::AssetInfo await(a::AssetServer *server, a::AssetHandle h) {
    for (unsigned i = 0; i < 2000; ++i) {
        a::asset_pump(server, 4);
        a::AssetInfo info{};
        check(a::asset_info(server, h, &info) == a::ASSET_OK, "asset info");
        if (!info.pending)
            return info;
        usleep(1000);
    }
    check(false, "asset wait timeout");
    return {};
}
static constexpr uint8_t wave[]{'R', 'I', 'F', 'F',  40, 0, 0,    0, 'W', 'A', 'V', 'E',  'f',
                                'm', 't', ' ', 16,   0,  0, 0,    1, 0,   1,   0,   0x80, 0xbb,
                                0,   0,   0,   0x77, 1,  0, 2,    0, 16,  0,   'd', 'a',  't',
                                'a', 4,   0,   0,    0,  0, 0x80, 0, 0x40}; // -1, 0.5 at 48 kHz
int main() {
    float samples[]{-1, .5f};
    uint8_t native[20]{};
    check(a::pcm_asset_size(2, 1) == sizeof(native) &&
              a::pcm_asset_encode(native, sizeof(native), samples, 2, 1, 48000),
          "encode PCM");
    float overlap[8]{-1, .5f};
    check(!a::pcm_asset_encode(overlap, sizeof(overlap), overlap, 2, 1, 48000) && overlap[0] == -1 &&
              overlap[1] == .5f,
          "overlapping output/input unchanged");
    a::AssetArena detached{};
    a::PcmData marker{}, *output = &marker;
    check(a::pcm_decode_native({native, sizeof(native), "n", 0}, &detached, &output).status ==
                  a::ASSET_INVALID &&
              output == &marker &&
              a::pcm_decode_wav({wave, sizeof(wave), "w", 0}, &detached, &output).status ==
                  a::ASSET_INVALID &&
              output == &marker,
          "detached arena rejects both formats");
    auto *server = a::asset_server_create({nullptr, 8, 2, 4, 1, 128, 4096, 65536, 256});
    a::AssetTypeId nt{}, wt{};
    check(server &&
              a::asset_register(server, a::pcm_source_loader(a::PcmEncoding::native), &nt) == a::ASSET_OK &&
              a::asset_register(server, a::pcm_source_loader(a::PcmEncoding::wav), &wt) == a::ASSET_OK,
          "registry");
    check(a::asset_type_matches(server,nt,a::pcm_source_type_tag())&&a::asset_type_matches(server,wt,a::pcm_source_type_tag()),"shared PCM source type");
    a::AssetHandle n{}, w{};
    check(a::asset_request_memory(server, nt, "pcm", 0, native, sizeof(native), &n) == a::ASSET_OK &&
              a::asset_request_memory(server, wt, "wav", 0, wave, sizeof(wave), &w) == a::ASSET_OK,
          "request");
    check(await(server, n).state == a::ASSET_READY && await(server, w).state == a::ASSET_READY,
          "both CPU payloads ready");
    const a::AssetHandle handles[]{n, w};
    const a::AssetTypeId types[]{nt, wt};
    for (unsigned i = 0; i < 2; ++i) {
        const auto *pcm = static_cast<const a::PcmData *>(a::asset_get(server, handles[i], types[i]));
        check(pcm && pcm->rate == 48000 && pcm->frames == 2 && pcm->channels == 1 && pcm->samples[0] == -1 &&
                  pcm->samples[1] == .5f,
              "decoded PCM");
    }
    check(a::asset_release(server, n) == a::ASSET_OK && a::asset_release(server, w) == a::ASSET_OK,
          "release");
    uint8_t invalid[sizeof(wave)];
    memcpy(invalid, wave, sizeof(wave));
    a::write_u32_le(invalid + 40, UINT32_MAX);
    check(a::asset_request_memory(server, wt, "bad-wav", 0, invalid, sizeof(invalid), &w) == a::ASSET_OK &&
              await(server, w).error.status == a::ASSET_DECODE && a::asset_release(server, w) == a::ASSET_OK,
          "malformed extent rejected");
    check(a::asset_stats(server).payload_bytes == 0, "CPU payload reclaimed");
    a::asset_server_destroy(server);
    char path[] = "/tmp/veingine-pcm-assets-XXXXXX";
    const int fd = mkstemp(path);
    check(fd >= 0 && write(fd, wave, sizeof(wave)) == sizeof(wave) && close(fd) == 0, "write direct WAV");
    a::PcmData owned{};
#if defined(__linux__)
    allocation_calls = 0;
    track_allocations = true;
#endif
    const auto limited = a::pcm_read_wav_file(path, 4, &owned);
#if defined(__linux__)
    track_allocations = false;
    check(allocation_calls == 0, "decoded budget checked before malloc");
#endif
    check(limited.status == a::ASSET_LIMIT && !owned.samples, "file exceeding budget rejected");
    check(a::pcm_read_wav_file(path, 8, &owned).status == a::ASSET_OK && owned.samples[0] == -1 &&
              owned.samples[1] == .5f,
          "read owned PCM");
    a::pcm_free_file(&owned);
#if defined(__linux__)
    fixture_fd=open(path,O_WRONLY|O_CLOEXEC);
    check(fixture_fd>=0,"fixture writer");
    const a::PcmData sentinel{7,2,123,nullptr};
    const FileFailure failures[]{FileFailure::close,FileFailure::header_read,FileFailure::sample_read,
        FileFailure::changed,FileFailure::allocation};
    for(const auto failure:failures){
        owned=sentinel;
        begin_file_test(failure);
        const auto result=a::pcm_read_wav_file(path,8,&owned);
        end_file_test();
        const auto expected=failure==FileFailure::allocation?a::ASSET_MEMORY:a::ASSET_IO;
        const int detail=failure==FileFailure::allocation?0:failure==FileFailure::close?EIO:
            failure==FileFailure::changed?EAGAIN:EACCES;
        if(result.status!=expected||result.detail!=detail)
            fprintf(stderr,"file failure %u: actual status=%u detail=%d, expected status=%u detail=%d\n",
                    unsigned(failure),unsigned(result.status),result.detail,unsigned(expected),detail);
        check(result.status==expected&&result.detail==detail,"first error and status");
        check(owned.frames==sentinel.frames&&owned.channels==sentinel.channels&&owned.rate==sentinel.rate&&
              owned.samples==nullptr,"failed file read leaves all output unchanged");
        const size_t wanted_alloc=failure==FileFailure::header_read?0:1;
        const size_t wanted_release=failure==FileFailure::header_read||failure==FileFailure::allocation?0:1;
        check(allocation_calls==wanted_alloc&&release_calls==wanted_release&&!tracked_pcm,"staged PCM allocation reclaimed");
        check(ftruncate(fixture_fd,sizeof(wave))==0,"restore fixture extent");
    }
    // Domain decode error after successful native admission still owns and
    // releases its partial PCM buffer, with no publication.
    uint8_t invalid_float[52]{};
    memcpy(invalid_float,wave,44);
    a::write_u32_le(invalid_float+4,44);
    invalid_float[20]=3; // IEEE float32
    a::write_u32_le(invalid_float+28,192000);
    invalid_float[32]=4;invalid_float[34]=32;
    a::write_u32_le(invalid_float+40,8);
    a::write_f32_le(invalid_float+44,.25f);
    a::write_u32_le(invalid_float+48,0x7fc00000); // NaN
    check(pwrite(fixture_fd,invalid_float,sizeof(invalid_float),0)==sizeof(invalid_float),"invalid float fixture");
    owned=sentinel;begin_file_test(FileFailure::none);
    const auto invalid_result=a::pcm_read_wav_file(path,8,&owned);
    end_file_test();
    check(invalid_result.status==a::ASSET_DECODE&&!owned.samples&&owned.frames==sentinel.frames&&
          allocation_calls==1&&release_calls==1&&!tracked_pcm,"decode failure releases staged output");
    // A real skipped unknown chunk plus trailing bytes: positioned read
    // consumes headers and PCM only, not the whole input.
    uint8_t header[20]{};
    memcpy(header,wave,12);memcpy(header+12,"JUNK",4);
    constexpr uint32_t junk_bytes=1u<<20;
    a::write_u32_le(header+4,40+junk_bytes+8);
    a::write_u32_le(header+16,junk_bytes);
    check(ftruncate(fixture_fd,0)==0&&pwrite(fixture_fd,header,sizeof(header),0)==sizeof(header)&&
          pwrite(fixture_fd,wave+12,sizeof(wave)-12,20+junk_bytes)==sizeof(wave)-12&&
          ftruncate(fixture_fd,sizeof(wave)+junk_bytes+9)==0,"sparse chunk fixture");
    owned={};begin_file_test(FileFailure::none);
    const auto success=a::pcm_read_wav_file(path,8,&owned);
    end_file_test();
    check(success.status==a::ASSET_OK&&owned.frames==2&&owned.samples[0]==-1&&owned.samples[1]==.5f&&
          allocation_calls==1&&release_calls==0&&positioned_bytes==sizeof(wave)+8,
          "one PCM allocation, unused RIFF chunk and trailing byte skipped");
    a::pcm_free_file(&owned);
    check(release_calls==1&&!tracked_pcm&&close(fixture_fd)==0,"single successful allocation released");
#endif
    check(!owned.samples && unlink(path) == 0, "owned PCM release");
    puts("CPU PCM native/WAV decode, owned data and bounded file load passed");
}
