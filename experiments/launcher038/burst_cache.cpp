// Cache v5 in the bundled Android GPU library. Only the warm-up iterator is
// filtered. A cache miss compiles the requested specialization during gameplay.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>
#ifndef SOP_CACHE_TEST
#include <dlfcn.h>
#endif

namespace {
using Bytes = std::vector<uint8_t>;
using Visit = std::function<void(Bytes&&)>;
constexpr unsigned PipelineKey = 2; // Storage::BlobType::PipelineKey
static bool is_burst_key(const Bytes& b) {
    if (b.size()!=1600) return false;
    uint32_t version;
    uint64_t stage;
    std::memcpy(&version,b.data(),4);
    std::memcpy(&stage,b.data()+8,8);
    // Fragment stage keys for 74e6b657 permutations 1 and 0 respectively,
    // from 0x0000074f640de348.meta and 0x0000074f640de349.meta on the S25.
    return version==5 && (stage==UINT64_C(0x74f640de348) || stage==UINT64_C(0x74f640de349));
}
using Iterate = void(*)(void *,unsigned,const Visit&);
static unsigned iterate(Iterate original,void* db,unsigned kind,const Visit& visitor,bool enabled) {
    if (!enabled || kind!=PipelineKey) {
        original(db,kind,visitor);
        return 0;
    }
    // DataBase::ForEachBlob enumerates the files synchronously.
    unsigned excluded=0;
    original(db,kind,[&](Bytes&& b) {
        if(is_burst_key(b)) {++excluded;return;}
        visitor(std::move(b));
    });
    return excluded;
}
}

#ifndef SOP_CACHE_TEST
#define DB_ITER "_ZN7Storage8DataBase11ForEachBlobENS_8BlobTypeERKNSt6__ndk18functionIFvONS2_6vectorIhNS2_9allocatorIhEEEEEEE"
extern "C" __attribute__((visibility("default")))
void sop_iterate(void*,unsigned,const Visit&) __asm__(DB_ITER);
extern "C" void sop_iterate(void* db,unsigned kind,const Visit& visitor) {
    auto original=reinterpret_cast<Iterate>(dlsym(RTLD_NEXT,DB_ITER));
    if (!original) {
        std::fprintf(stderr,"SOP cache: storage iterator unavailable\n");
        return;
    }
    const char* value=std::getenv("SOP_BURST_REBUILD");
    bool enabled=value && value[0]=='1';
    unsigned n=iterate(original,db,kind,visitor,enabled);
    if(kind==PipelineKey)
        std::fprintf(stderr,"SOP cache: fs_74e6b657 rebuild=%u deferred=%u\n",unsigned(enabled),n);
}
#endif
