#pragma once
#include <windows.h>
#include <stop_token>
#include <chrono>
#include <mutex>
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
    struct Type : Share { uint64_t files{}; };
    static constexpr int typeLimit=8;
    using Breakdown=std::array<uint64_t,typeLimit>;
    std::array<Type,typeLimit> types{};
    uint64_t emptyDirs{};
    uint64_t elapsedMs{}, direct{};
    std::array<Breakdown,32> byType{};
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
        if(error) {
            ++errors;
            if(path==L".") rootFailed=true;
        }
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
    bool done{},cached{},rootFailed{};
};
// Process-local snapshots. No file handles, tasks or COM objects are retained.
class RecentScans {
    struct Entry {
        std::wstring path;
        ULONGLONG at{};
        Counts value;
    };
    std::mutex lock;
    std::array<std::unique_ptr<Entry>,8> slots;
public:
    static constexpr ULONGLONG threshold=2000, lifetime=60000;
    bool read(const std::wstring& path,Counts& out,ULONGLONG now=GetTickCount64()) {
        std::lock_guard guard(lock);
        for(auto& slot:slots) {
            if(slot && now>=slot->at && now-slot->at>=lifetime) slot.reset();
            if(slot && slot->path==path) {
                out=slot->value;
                out.done=false;
                out.cached=true;
                return true;
            }
        }
        return false;
    }
    void remember(const std::wstring& path,const Counts& c,ULONGLONG now=GetTickCount64()) {
        if(!c.done || c.cached || path.empty() || path.size()>1024) return;
        std::lock_guard guard(lock);
        const bool keep=!c.rootFailed && (!c.errors || c.files) && c.elapsedMs>threshold;
        auto victim=slots.begin();
        for(auto it=slots.begin();it!=slots.end();++it) {
            if(*it && (*it)->path==path) {
                if(!keep) it->reset();
                victim=it;
                break;
            }
            if(!*it || (*victim && (*it)->at<(*victim)->at)) victim=it;
        }
        if(!keep) return;
        auto entry=std::make_unique<Entry>();
        entry->path=path;
        entry->at=now;
        entry->value=c;
        *victim=std::move(entry);
    }
};

inline std::wstring extended(std::wstring path) {
    if (path.starts_with(LR"(\\?\)")) return path;
    if (path.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + path.substr(2);
    return LR"(\\?\)" + path;
}

// Only the leading types travel with progress updates. Map entries stay on the scan thread.
struct Extensions {
    struct Stats { uint64_t bytes{},files{}; };
    using Table=std::unordered_map<std::wstring,Stats>;
    using Entry=Table::value_type;
    Table totals;
    // Rehashing does not invalidate entry pointers. Avoid copying names in the hot loop.
    std::array<const Entry*,Counts::typeLimit> leaders{};
    std::wstring key;
    const Entry* add(std::wstring_view name,uint64_t bytes) {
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
        auto entry=&*totals.try_emplace(key).first;
        entry->second.bytes+=bytes;
        ++entry->second.files;
        auto pos=leaders.begin();
        while(pos!=leaders.end() && *pos) {
            if(*pos==entry) return entry;
            if((*pos)->second.bytes<entry->second.bytes ||
               ((*pos)->second.bytes==entry->second.bytes && (*pos)->first>key)) break;
            ++pos;
        }
        if(pos!=leaders.end()) {
            auto old=std::find(pos,leaders.end(),entry);
            if(old==leaders.end()) old=leaders.end()-1;
            if(old!=pos) std::move_backward(pos,old,old+1);
            *pos=entry;
        }
        return entry;
    }
};

template<class Publish>
void scan(std::wstring root, std::stop_token stop, Publish publish) {
    const auto started=std::chrono::steady_clock::now();
    Counts total;
    Extensions extensions;
    // Keep full extension totals only for retained subtrees and the current one.
    // The global ranking may change after any subtree finishes.
    using Histogram=std::unordered_map<const Extensions::Entry*,uint64_t>;
    std::array<Histogram,32> retained;
    Histogram current;
    std::vector<std::wstring> todo{extended(std::move(root))};
    const size_t prefix=todo.front().size()+(todo.front().back()!=L'\\');
    auto relative=[prefix](std::wstring_view path) -> std::wstring_view {
        if(path.size()<=prefix) return L".";
        if(path.back()==L'\\') path.remove_suffix(1);
        return path.substr(prefix);
    };
    auto next=GetTickCount64()+100;
    // DFS completes an entire first-level subtree before its next sibling.
    size_t siblings=0;
    bool atRoot=true;
    uint64_t baseline=0;
    Share active;
    auto report=[&](bool done) {
        auto snapshot=total;
        for(size_t j=0;j<extensions.leaders.size() && extensions.leaders[j];++j) {
            const auto& [name,stats]=*extensions.leaders[j];
            auto& type=snapshot.types[j];
            wcscpy_s(type.name,name.c_str());
            type.bytes=stats.bytes;
            type.files=stats.files;
        }
        active.bytes=total.bytes-baseline;
        auto rank=active.name[0]?snapshot.include(active):retained.size();
        for(size_t i=0;i<retained.size() && snapshot.largest[i].bytes;++i) {
            const auto& counts=i==rank?current:retained[i-(i>rank)];
            for(size_t j=0;j<snapshot.types.size() && snapshot.types[j].bytes;++j) {
                auto it=counts.find(extensions.leaders[j]);
                if(it!=counts.end()) snapshot.byType[i][j]=it->second;
            }
        }
        snapshot.elapsedMs=std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now()-started).count();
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
            else if(!rootDir) ++total.emptyDirs;
            continue;
        }
        bool empty=true;
        do {
            if (stop.stop_requested()) return;
            std::wstring_view name(data.cFileName);
            if (name == L"." || name == L"..") continue;
            empty=false;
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
                auto entry=extensions.add(name,bytes);
                if(!rootDir && bytes) current[entry]+=bytes;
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
        else if(empty && !rootDir) ++total.emptyDirs;
    }
    if (!stop.stop_requested()) {
        report(true);
    }
}
