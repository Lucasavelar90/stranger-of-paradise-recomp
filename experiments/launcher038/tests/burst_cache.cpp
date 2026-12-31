#define SOP_CACHE_TEST 1
#include "../burst_cache.cpp"
#include <cassert>
#include <fstream>
#include <iterator>
#include <string>
struct Row {std::string name; Bytes bytes;};
struct Db {std::vector<Row> files;};
static void enumerate(void* p,unsigned,const Visit& f) {
    for(auto& row:static_cast<Db*>(p)->files)f(Bytes(row.bytes));
}
int main(int argc,char**argv) {
    assert(argc==2);
    std::ifstream src(argv[1],std::ios::binary);
    Db db;
    std::string name;
    while(std::getline(src,name)){
        uint32_t size=0;src.read(reinterpret_cast<char*>(&size),4);
        assert(size>0 && size<65536);
        Bytes b(size);src.read(reinterpret_cast<char*>(b.data()),size);assert(src.good());
        db.files.push_back(Row{name,std::move(b)});
    }
    assert(!db.files.empty());
    unsigned total=0;
    for (bool enabled:{false,true}) for(unsigned type=0;type<4;type++) {
        std::vector<Bytes> received;
        auto deferred=iterate(enumerate,&db,type,[&](Bytes&& b){received.emplace_back(std::move(b));},enabled);
        size_t cursor=0;unsigned expected=0;
        for(auto& row:db.files) {
            if(enabled && type==2 && row.name[0]=='1') {expected++;continue;}
            assert(cursor<received.size() && row.bytes==received[cursor]);cursor++;
        }
        assert(cursor==received.size()&&deferred==expected);
        if(enabled && type==2)total=deferred;
    }
    assert(total>0);
    printf("PASS %zu graphics/compute keys, %u deferred, remaining keys byte-identical; disabled and non-key passes unchanged\n",db.files.size(),total);
    for(auto&row:db.files)if(row.name[0]=='1'){
        Bytes b=row.bytes;
        b[0]=6;assert(!is_burst_key(b));
        b[0]=5;b[8]^=2;assert(!is_burst_key(b));
        b.resize(15);assert(!is_burst_key(b));b.clear();assert(!is_burst_key(b));
    }
}
