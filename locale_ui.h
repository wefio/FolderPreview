#pragma once
#include <windows.h>
#include <shlwapi.h>
#include <cstdint>
#include <cwchar>

namespace ui {
inline LANGID resourceLanguage(LANGID id) {
    switch(PRIMARYLANGID(id)) {
    case LANG_CHINESE:
        switch(SUBLANGID(id)) {
        case SUBLANG_CHINESE_TRADITIONAL:
        case SUBLANG_CHINESE_HONGKONG:
        case SUBLANG_CHINESE_MACAU:
        case 0x1f: // zh-Hant
            return MAKELANGID(LANG_CHINESE,SUBLANG_CHINESE_TRADITIONAL);
        default: return MAKELANGID(LANG_CHINESE,SUBLANG_CHINESE_SIMPLIFIED);
        }
    case LANG_JAPANESE: return MAKELANGID(LANG_JAPANESE,SUBLANG_JAPANESE_JAPAN);
    case LANG_KOREAN: return MAKELANGID(LANG_KOREAN,SUBLANG_KOREAN);
    default: return MAKELANGID(LANG_ENGLISH,SUBLANG_ENGLISH_US);
    }
}

// STRINGTABLE blocks contain 16 length-prefixed UTF-16 strings each.
// Select both blocks explicitly so the host's fallback chain cannot mix languages.
struct Labels {
    wchar_t data[32][64]{};
    explicit Labels(HMODULE module,LANGID lang=GetThreadUILanguage()) {
        for(int block=0;block<2;++block) {
            auto resource=FindResourceExW(module,RT_STRING,MAKEINTRESOURCEW(block+1),resourceLanguage(lang));
            if(!resource) continue;
            auto ptr=static_cast<const wchar_t*>(LockResource(LoadResource(module,resource)));
            if(!ptr) continue;
            auto end=ptr+SizeofResource(module,resource)/sizeof(wchar_t);
            for(int i=0;i<16 && ptr<end;++i) {
                auto len=*ptr++;
                if(end-ptr<len) break;
                auto& dest=data[16*block+i];
                wcsncpy_s(dest,ptr,len<64?len:63);
                ptr+=len;
            }
        }
    }
    const wchar_t* operator[](int i) const { return data[i]; }
};

inline void formattedNumber(const wchar_t* raw,unsigned decimals,wchar_t (&out)[64],
                            LPCWSTR locale=LOCALE_NAME_USER_DEFAULT) {
    wchar_t decimal[16]=L".",separator[16]=L",",group[32]=L"3;0";
    GetLocaleInfoEx(locale,LOCALE_SDECIMAL,decimal,16);
    GetLocaleInfoEx(locale,LOCALE_STHOUSAND,separator,16);
    GetLocaleInfoEx(locale,LOCALE_SGROUPING,group,32);
    // Windows uses "3;2;0" for repeating Indian grouping, NUMBERFMT uses 32.
    UINT grouping=0;
    for(auto ch:group) {
        if(!ch || ch==L'0') break;
        if(ch>=L'1' && ch<=L'9') grouping=grouping*10+ch-L'0';
    }
    if(*group && group[wcslen(group)-1]!=L'0') grouping*=10;
    NUMBERFMTW fmt{decimals,1,grouping,decimal,separator,1};
    if(!GetNumberFormatEx(locale,0,raw,&fmt,out,64)) wcscpy_s(out,raw);
}
inline void number(uint64_t n,wchar_t (&out)[64],LPCWSTR locale=LOCALE_NAME_USER_DEFAULT) {
    wchar_t raw[32]{};
    swprintf_s(raw,L"%llu",n);
    formattedNumber(raw,0,out,locale);
}
inline void byteSize(uint64_t bytes,const Labels& labels,wchar_t (&out)[80]) {
    if(bytes>=1024) {
        StrFormatByteSizeW(bytes,out,80);
        return;
    }
    wchar_t count[64]{};
    number(bytes,count);
    swprintf_s(out,L"%s %s",count,labels[bytes==1?31:30]);
}
}
