#pragma once
// Installed recipes are trusted build artifacts. A fingerprint locates candidates;
// complete bytecode equality is still required before parsing or binding a recipe.
class IndexedCatalog {
    struct Entry { uint64_t hash, code_size, offset, size; };
    static_assert(sizeof(Entry) == 32);
    std::vector<Entry> index;
    std::unordered_map<std::string, std::vector<Region>> loaded;
    int fd = -1;
    uint64_t queries=0, records=0, regions=0, bytes_read=0, init_ns=0, load_ns=0;
    using Clock = std::chrono::steady_clock;
    static uint64_t elapsed(Clock::time_point t) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-t).count();
    }
    void read_at(void* data, size_t n, uint64_t offset) {
        auto* out=static_cast<char*>(data);
        while(n) {
            auto got=pread(fd,out,n,static_cast<off_t>(offset));
            if(got<0 && errno==EINTR)continue;
            require(got>0); out+=got; n-=got; offset+=got; bytes_read+=got;
        }
    }
public:
    IndexedCatalog() {
        const auto start=Clock::now();
        const char* path=std::getenv("HEPHA_REGION_INDEX"); require(path);
        std::ifstream f(std::string(path)+".idx",std::ios::binary);
        char magic[8]; uint64_t count=0;
        f.read(magic,8); f.read(reinterpret_cast<char*>(&count),8);
        require(bool(f) && std::memcmp(magic,"HEPHIDX1",8)==0 && count<=1000000);
        index.resize(count); f.read(reinterpret_cast<char*>(index.data()),count*sizeof(Entry));
        require(bool(f) && f.peek()==std::char_traits<char>::eof());
        fd=open((std::string(path)+".records").c_str(),O_RDONLY|O_CLOEXEC); require(fd>=0);
        try {
        struct stat st{}; require(fstat(fd,&st)==0 && st.st_size>=0);
        uint64_t previous=0;
        for(const auto& x:index) {
            require(x.hash>=previous && x.code_size<=x.size && x.size<=128ULL*1024*1024);
            require(x.offset<=uint64_t(st.st_size) && x.size<=uint64_t(st.st_size)-x.offset);
            previous=x.hash;
        }
        } catch (...) { close(fd); fd=-1; throw; }
        init_ns=elapsed(start);
    }
    ~IndexedCatalog() {
        if(fd>=0)close(fd);
        if(const char* path=std::getenv("HEPHA_CATALOG_REPORT")) {
            std::ofstream f(path);
            f<<json{{"index_entries",index.size()},{"index_bytes",16+32*index.size()},
                {"queries",queries},{"loaded_codes",records},{"parsed_regions",regions},
                {"record_bytes_read",bytes_read},{"index_init_ns",init_ns},{"load_ns",load_ns}}.dump()<<'\n';
        }
    }
    auto end() const { return loaded.cend(); }
    decltype(loaded)::const_iterator find(const std::string& code) {
        ++queries;
        auto cached=loaded.find(code); if(cached!=loaded.end())return cached;
        uint64_t hash=14695981039346656037ULL;
        for(unsigned char c:code)hash=(hash^c)*1099511628211ULL;
        const auto start=Clock::now();
        auto it=std::lower_bound(index.begin(),index.end(),hash,[](const Entry& x,uint64_t h){return x.hash<h;});
        for(;it!=index.end() && it->hash==hash;++it) {
            if(it->code_size!=code.size())continue;
            std::string exact(code.size(),'\0'); read_at(exact.data(),exact.size(),it->offset);
            if(exact!=code)continue;
            std::string payload(it->size-it->code_size,'\0');
            read_at(payload.data(),payload.size(),it->offset+it->code_size);
            auto rows=json::parse(payload);
            std::vector<Region> result; result.reserve(rows.size());
            for(const auto& r:rows)if(recipe_enabled(r))result.push_back(parse(r));
            regions+=result.size(); ++records;
            auto inserted=loaded.emplace(code,std::move(result));
            load_ns+=elapsed(start); return decltype(loaded)::const_iterator(inserted.first);
        }
        load_ns+=elapsed(start); return loaded.cend();
    }
};
