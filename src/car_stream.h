#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

// Read only requested entries from PC wheel and vinyl archives. Repack
// the directory for the existing parsers, leaving payloads byte-exact.
// Unknown layouts go through the normal full-file reader.
namespace nfsu::car_stream {
using Bytes = std::vector<unsigned char>;
using Hashes = std::vector<std::uint32_t>;
enum class Result { ok, unsupported, damaged };

inline std::uint32_t word(const Bytes& b, std::size_t i) {
    return b[i] | (b[i+1] << 8) | (b[i+2] << 16) | (std::uint32_t(b[i+3]) << 24);
}
inline void put(Bytes& b, std::size_t i, std::uint32_t v) {
    for (unsigned j=0; j<4; ++j) b[i+j]=static_cast<unsigned char>(v >> (8*j));
}

// One bounded pair per immutable garage source or grid. A decal changes
// the list of installed part hashes, but rarely its intersection with
// the wheel archive. Keep the directory to prove the selection is equal.
struct ArchiveCache {
    struct Entry {
        std::filesystem::path path;
        Hashes directory,selection;
        Bytes data;
    } entries[2];
    std::mutex lock;
    bool reuse(const std::filesystem::path& path,bool vinyl,const Hashes& wanted,Bytes& out) {
        std::lock_guard<std::mutex> guard(lock);
        const auto& e=entries[vinyl];
        if(e.directory.empty()||path!=e.path)return false;
        std::size_t n=0;
        for(auto h:e.directory)if(std::find(wanted.begin(),wanted.end(),h)!=wanted.end()) {
            if(n==e.selection.size()||e.selection[n++]!=h)return false;
        }
        if(n!=e.selection.size())return false;
        out=e.data;
        return true;
    }
};
inline Result read(const std::filesystem::path& path, bool vinyl, const Hashes& wanted, Bytes& out,
                   ArchiveCache* cache=nullptr) {
    out.clear();
    if(cache)try {
        if(cache->reuse(path,vinyl,wanted,out))return Result::ok;
    } catch(const std::bad_alloc&) {out.clear();}
    std::ifstream stream(path, std::ios::binary);
    stream.seekg(0,std::ios::end);
    const auto length=static_cast<std::streamoff>(stream.tellg());
    if (!stream || length<24 || length>256*1024*1024) return Result::damaged;
    auto fetch=[&](std::size_t offset, unsigned char* dst, std::size_t count) {
        return bool(stream.seekg(offset).read(reinterpret_cast<char*>(dst), count));
    };
    Bytes info(24);
    if (!fetch(0,info.data(),24)) return Result::damaged;
    if (word(info,0)!=(vinyl?0xb3300000u:0x80134000u) || word(info,8) || word(info,12) ||
        word(info,16)!=(vinyl?0xb3310000u:0x80134001u)) return Result::unsupported;
    const auto size=static_cast<std::size_t>(length);
    if (word(info,4)>size-8 || word(info,4)<16 || word(info,20)>word(info,4)-16)
        return Result::damaged;
    const std::size_t end=8+word(info,4), index_end=24+word(info,20);
    if (index_end>4*1024*1024) return Result::unsupported;
    // A file may have more than one root. Ignore only explicit padding.
    // A second geometry root can supply a requested wheel, so let the
    // full parser see it. Bound the number of random reads on bad input.
    Bytes padding(8);
    std::size_t tail=end;
    for (unsigned n=0; tail<size; ++n) {
        if (n==8) return Result::unsupported;
        if (size-tail<8 || !fetch(tail,padding.data(),8)) return Result::damaged;
        if (word(padding,0)!=0) return Result::unsupported;
        if (word(padding,4)>size-tail-8) return Result::damaged;
        tail+=8+word(padding,4);
    }
    // The texture data header and alignment chunks follow the tables.
    info.resize(std::min(end,index_end+512));
    if (!fetch(24,info.data()+24,info.size()-24)) return Result::damaged;
    std::size_t cursor=24, hashes=0, entries=0, records=0, formats=0;
    const auto chunk=[&](unsigned id,std::size_t bytes,std::size_t limit) {
        if (cursor>limit || limit-cursor<8 || word(info,cursor)!=id ||
            word(info,cursor+4)!=bytes || bytes>limit-cursor-8) return false;
        cursor+=8+bytes;
        return true;
    };
    if (!chunk(vinyl?0x33310001:0x134002,vinyl?124:128,index_end) || index_end-cursor<8)
        return Result::unsupported;
    const std::size_t count=word(info,cursor+4)/8;
    if (!count || count>16384) return Result::unsupported;
    hashes=cursor+8;
    if (!chunk(vinyl?0x33310002:0x134003,count*8,index_end)) return Result::unsupported;
    entries=cursor+8;
    if (!chunk(vinyl?0x33310003:0x134004,count*20,index_end)) return Result::unsupported;
    std::size_t data_header=0, first=index_end;
    if (vinyl) {
        records=cursor+8;
        if (!chunk(0x33310004,count*124,index_end)) return Result::unsupported;
        formats=cursor+8;
        if (!chunk(0x33310005,count*32,index_end) || cursor!=index_end) return Result::unsupported;
        const auto skip_padding=[&]() {
            return info.size()-cursor>=8 && (word(info,cursor)!=0 ||
                   chunk(0,word(info,cursor+4),info.size()));
        };
        if (!skip_padding() || info.size()-cursor<8 || word(info,cursor)!=0xb3320000 ||
            word(info,cursor+4)!=end-cursor-8) return Result::unsupported;
        cursor+=8;
        data_header=cursor;
        if (!chunk(0x33320001,24,info.size()) || !skip_padding() || info.size()-cursor<8 ||
            word(info,cursor)!=0x33320002 || word(info,cursor+4)!=end-cursor-8) return Result::unsupported;
        first=(cursor+8+127)&~std::size_t(127);
        // Match the full parser before repacking (which writes fresh padding).
        if (first>info.size()) return Result::unsupported;
        for (auto i=cursor+8; i<first; ++i)
            if (info[i]!=0x11) return Result::unsupported;
    } else if (!chunk(0x80134008,0,index_end) || cursor!=index_end) return Result::unsupported;

    std::vector<std::size_t> selected;
    std::size_t total=0;
    for (std::size_t i=0; i<count; ++i) {
        const auto h=word(info,hashes+i*8);
        const auto at=entries+i*20;
        const std::size_t pos=word(info,at+4), bytes=word(info,at+8);
        if (h!=word(info,at) || pos>end || !bytes || bytes>end-pos) return Result::damaged;
        // A texture can be addressed by the info record or the directory.
        // Do not filter an archive with different aliases by just one key.
        if (vinyl && word(info,records+i*124+36)!=h) return Result::unsupported;
        if (pos<first || (!vinyl && pos%128)) return Result::unsupported;
        first=pos+bytes;
        if (std::find(wanted.begin(),wanted.end(),h)==wanted.end()) continue;
        selected.push_back(i);
        total+=bytes;
    }
    // Factory rims can be entirely local to the body geometry. An empty
    // directory is not a usable mesh source. Return no extra archive.
    const auto remember=[&]() {
        if(cache&&out.capacity()<=512*1024)try {
            ArchiveCache::Entry entry;
            entry.path=path;
            entry.directory.reserve(count);
            for(std::size_t i=0;i<count;++i)entry.directory.push_back(word(info,hashes+i*8));
            for(auto i:selected)entry.selection.push_back(entry.directory[i]);
            entry.data=out;
            std::lock_guard<std::mutex> guard(cache->lock);
            cache->entries[vinyl]=std::move(entry);
        } catch(const std::bad_alloc&) {} // The caller already has the complete selection.
        return Result::ok;
    };
    if (!vinyl && selected.empty()) return remember();
    out.reserve(512+total+selected.size()*200);
    out.assign(info.begin(),info.begin()+hashes-8);
    if (!vinyl) put(out,44,selected.size());
    auto append=[&](std::size_t at,std::size_t bytes) {
        out.insert(out.end(),info.begin()+at,info.begin()+at+bytes);
    };
    auto table=[&](std::size_t at,std::size_t stride) {
        append(at-8,8);
        put(out,out.size()-4,selected.size()*stride);
        const auto base=out.size();
        for (auto i:selected) append(at+stride*i,stride);
        return base;
    };
    table(hashes,8);
    const auto directory=table(entries,20);
    std::size_t data=0, payload=0;
    if (vinyl) {
        table(records,124);
        table(formats,32);
        put(out,20,out.size()-24);
        data=out.size();
        append(data_header-8,40);
        payload=out.size();
        append(cursor,8);
        out.resize((out.size()+127)&~std::size_t(127),0x11);
    } else {
        append(index_end-8,8);
        put(out,20,out.size()-24);
    }
    for (std::size_t j=0; j<selected.size(); ++j) {
        if (!vinyl) {
            const auto pad=out.size();
            out.resize((pad+8+127)&~std::size_t(127));
            put(out,pad+4,out.size()-pad-8);
        }
        const auto at=directory+j*20, offset=out.size();
        const std::size_t pos=word(out,at+4), bytes=word(out,at+8);
        put(out,at+4,offset);
        out.resize(offset+bytes);
        if (!fetch(pos,out.data()+offset,bytes)) return Result::damaged;
        if (!vinyl && (bytes<8 || word(out,offset)!=0x80134010 || word(out,offset+4)!=bytes-8))
            return Result::damaged;
    }
    if (vinyl) {
        out.resize((out.size()+3)&~std::size_t(3));
        put(out,data+4,out.size()-data-8);
        put(out,payload+4,out.size()-payload-8);
    }
    put(out,4,out.size()-8);
    return remember();
}
} // namespace nfsu::car_stream
