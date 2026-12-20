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
struct Counts {
    std::array<Share,3> largest{};
    uint64_t elapsedMs{}, direct{};
    void include(const Share& entry) {
        if (!entry.bytes) return;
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
    void skipReparse(DWORD tag) {
        if(tag==IO_REPARSE_TAG_MOUNT_POINT || tag==IO_REPARSE_TAG_SYMLINK) ++links;
        else ++otherReparse;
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
            ++total.errors;
            continue;
        }
        if(attr & FILE_ATTRIBUTE_REPARSE_POINT) {
            WIN32_FIND_DATAW entry{};
            HANDLE f=FindFirstFileW(dir.c_str(),&entry);
            if(f!=INVALID_HANDLE_VALUE) FindClose(f);
            total.skipReparse(entry.dwReserved0);
            continue;
        }
        if (dir.back() != L'\\') dir += L'\\';
        WIN32_FIND_DATAW data{};
        std::unique_ptr<void, decltype(&FindClose)> handle(
            FindFirstFileExW((dir+L"*").c_str(), FindExInfoBasic, &data,
                             FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH), FindClose);
        if (handle.get() == INVALID_HANDLE_VALUE) {
            handle.release();
            if (GetLastError() != ERROR_FILE_NOT_FOUND) ++total.errors;
            continue;
        }
        do {
            if (stop.stop_requested()) return;
            std::wstring_view name(data.cFileName);
            if (name == L"." || name == L"..") continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                total.skipReparse(data.dwReserved0);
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
        if (GetLastError() != ERROR_NO_MORE_FILES) ++total.errors;
    }
    if (!stop.stop_requested()) {
        report(true);
    }
}
