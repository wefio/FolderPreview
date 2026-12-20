#pragma once
#include <windows.h>
#include <stop_token>
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

#include <unordered_map>
#include <array>
#include <algorithm>

struct Share {
    uint64_t bytes{};
    wchar_t name[256]{};
};
struct Exclusion {
    DWORD tag{}, error{};
    wchar_t path[512]{};
};
struct Counts {
    std::array<Share,32> largest{};
    std::array<Share,4> types{};
    uint64_t elapsedMs{}, direct{};
    std::array<std::array<uint64_t,4>,32> byType{};
    size_t include(const Share& entry) {
        if (!entry.bytes || entry.bytes<largest.back().bytes) return largest.size();
        for(size_t i=0;i<largest.size();++i) {
            auto& current=largest[i];
            if(entry.bytes<current.bytes ||
               (entry.bytes==current.bytes && wcscmp(entry.name,current.name)>=0)) continue;
            std::move_backward(largest.begin()+i,largest.end()-1,largest.end());
            current=entry;
            return i;
        }
        return largest.size();
    }
    uint64_t bytes{}, files{}, dirs{}, errors{}, links{}, otherReparse{};
    // Bound snapshot size even when a whole tree is inaccessible.
    std::array<Exclusion,5> excluded{};
    size_t shown{};
    uint64_t skipped() const { return errors+links+otherReparse; }
    void record(std::wstring_view path,DWORD tag,DWORD error) {
        if(error) ++errors;
        else if(tag==IO_REPARSE_TAG_MOUNT_POINT || tag==IO_REPARSE_TAG_SYMLINK) ++links;
        else ++otherReparse;
        // Keep read failures first, evicting a link when necessary.
        size_t pos=error?size_t(errors-1):shown;
        if(pos>=excluded.size()) return;
        shown=std::min(shown+1,excluded.size());
        if(pos+1<shown)
            std::move_backward(excluded.begin()+pos,excluded.begin()+shown-1,excluded.begin()+shown);
        auto& item=excluded[pos];
        item.tag=tag;
        item.error=error;
        auto dest=item.path;
        constexpr size_t capacity=std::size(Exclusion{}.path)-1;
        if(path.size()>capacity) {
            *dest++=L'…';
            path=path.substr(path.size()-capacity+1);
            if(IS_LOW_SURROGATE(path.front())) path.remove_prefix(1);
        }
        *std::copy(path.begin(),path.end(),dest)=0;
    }
    bool done{};
};
inline std::wstring extended(std::wstring path) {
    if (path.starts_with(LR"(\\?\)")) return path;
    if (path.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + path.substr(2);
    return LR"(\\?\)" + path;
}

// Only the four leaders travel with progress updates. Map entries stay on the scan thread.
struct Extensions {
    std::unordered_map<std::wstring,uint64_t> totals;
    std::wstring key;
    void add(Counts& c,std::wstring_view name,uint64_t bytes) {
        if(!bytes) return;
        auto dot=name.rfind(L'.');
        key.clear();
        if(dot!=name.npos && dot && dot+1<name.size()) {
            key.assign(name.substr(dot));
            for(auto& ch:key) {
                if(ch>127) {
                    CharLowerBuffW(key.data(),DWORD(key.size()));
                    break;
                }
                if(ch>=L'A' && ch<=L'Z') ch+=L'a'-L'A';
            }
        }
        auto sum=(totals[key]+=bytes);
        auto& top=c.types;
        if(sum<top.back().bytes) return;
        auto pos=top.begin();
        while(pos!=top.end() && (pos->bytes>sum ||
              (pos->bytes==sum && key.compare(pos->name)>0))) ++pos;
        if(pos==top.end()) return;
        // A growing type can only move up. Remove its previous rank if present.
        auto old=std::find_if(pos,top.end(),[&](const Share& s){return s.bytes && key==s.name;});
        if(old==pos) { pos->bytes=sum; return; }
        if(old==top.end()) old=top.end()-1;
        if(pos!=old) std::move_backward(pos,old,old+1);
        pos->bytes=sum;
        wcscpy_s(pos->name,key.c_str());
    }
};

template<class Publish>
void scan(std::wstring root, std::stop_token stop, Publish publish) {
    Counts total;
    Extensions extensions;
    // Keep full extension totals only for retained subtrees and the current one.
    // The global top four may change after any subtree finishes.
    using Histogram=decltype(extensions.totals);
    std::array<Histogram,32> retained;
    Histogram current;
    std::vector<std::wstring> todo{extended(std::move(root))};
    const size_t prefix=todo.front().size()+(todo.front().back()!=L'\\');
    auto relative=[prefix](std::wstring_view path) -> std::wstring_view {
        if(path.size()<=prefix) return L".";
        if(path.back()==L'\\') path.remove_suffix(1);
        return path.substr(prefix);
    };
    const auto started=GetTickCount64();
    auto next=started+100;
    // DFS completes an entire first-level subtree before its next sibling.
    size_t siblings=0;
    bool atRoot=true;
    uint64_t baseline=0;
    Share active;
    auto report=[&](bool done) {
        auto snapshot=total;
        active.bytes=total.bytes-baseline;
        auto rank=active.name[0]?snapshot.include(active):retained.size();
        for(size_t i=0;i<retained.size() && snapshot.largest[i].bytes;++i) {
            const auto& counts=i==rank?current:retained[i-(i>rank)];
            for(size_t j=0;j<snapshot.types.size() && snapshot.types[j].bytes;++j) {
                auto it=counts.find(snapshot.types[j].name);
                if(it!=counts.end()) snapshot.byType[i][j]=it->second;
            }
        }
        snapshot.elapsedMs=GetTickCount64()-started;
        snapshot.done=done;
        publish(snapshot);
    };
    while (!todo.empty() && !stop.stop_requested()) {
        auto dir = std::move(todo.back());
        todo.pop_back();
        const bool rootDir=atRoot;
        atRoot=false;
        if(!rootDir && todo.size()<siblings) {
            active.bytes=total.bytes-baseline;
            if(active.name[0]) {
                auto rank=total.include(active);
                if(rank<retained.size()) {
                    std::move_backward(retained.begin()+rank,retained.end()-1,retained.end());
                    retained[rank]=std::move(current);
                }
                current.clear();
            }
            baseline=total.bytes;
            siblings=todo.size();
            wcsncpy_s(active.name,dir.c_str()+dir.find_last_of(L'\\')+1,_TRUNCATE);
        }
        DWORD attr = GetFileAttributesW(dir.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            total.record(relative(dir),0,attr==INVALID_FILE_ATTRIBUTES?GetLastError():ERROR_DIRECTORY);
            continue;
        }
        if(attr & FILE_ATTRIBUTE_REPARSE_POINT) {
            WIN32_FIND_DATAW entry{};
            HANDLE f=FindFirstFileW(dir.c_str(),&entry);
            if(f!=INVALID_HANDLE_VALUE) FindClose(f);
            total.record(relative(dir),entry.dwReserved0,0);
            continue;
        }
        if (dir.back() != L'\\') dir += L'\\';
        WIN32_FIND_DATAW data{};
        std::unique_ptr<void, decltype(&FindClose)> handle(
            FindFirstFileExW((dir+L"*").c_str(), FindExInfoBasic, &data,
                             FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH), FindClose);
        if (handle.get() == INVALID_HANDLE_VALUE) {
            DWORD error=GetLastError();
            handle.release();
            if (error != ERROR_FILE_NOT_FOUND) total.record(relative(dir),0,error);
            continue;
        }
        do {
            if (stop.stop_requested()) return;
            std::wstring_view name(data.cFileName);
            if (name == L"." || name == L"..") continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                if(total.shown<total.excluded.size())
                    total.record(relative(dir+data.cFileName),data.dwReserved0,0);
                else
                    total.record({},data.dwReserved0,0);
            } else if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                ++total.dirs;
                todo.push_back(dir + data.cFileName);
                if(rootDir) siblings=todo.size();
            } else {
                ++total.files;
                auto bytes=(uint64_t(data.nFileSizeHigh)<<32) + data.nFileSizeLow;
                total.bytes+=bytes;
                extensions.add(total,name,bytes);
                if(!rootDir && bytes) current[extensions.key]+=bytes;
                if(rootDir) total.direct=total.bytes;
            }
            auto now = GetTickCount64();
            if (now >= next) {
                report(false);
                next = now + 100;
            }
        } while (FindNextFileW(handle.get(), &data));
        DWORD error=GetLastError();
        if (error != ERROR_NO_MORE_FILES) total.record(relative(dir),0,error);
    }
    if (!stop.stop_requested()) {
        report(true);
    }
}
