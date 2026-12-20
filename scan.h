#pragma once
#include <windows.h>
#include <stop_token>
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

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
    uint64_t elapsedMs{}, direct{};
    void include(const Share& entry) {
        if (!entry.bytes || entry.bytes<largest.back().bytes) return;
        for(size_t i=0;i<largest.size();++i) {
            auto& current=largest[i];
            if(entry.bytes<current.bytes ||
               (entry.bytes==current.bytes && wcscmp(entry.name,current.name)>=0)) continue;
            std::move_backward(largest.begin()+i,largest.end()-1,largest.end());
            current=entry;
            break;
        }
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

template<class Publish>
void scan(std::wstring root, std::stop_token stop, Publish publish) {
    Counts total;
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
        if(active.name[0]) {
            active.bytes=total.bytes-baseline;
            snapshot.include(active);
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
            if(active.name[0]) total.include(active);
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
                total.bytes += (uint64_t(data.nFileSizeHigh)<<32) + data.nFileSizeLow;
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
