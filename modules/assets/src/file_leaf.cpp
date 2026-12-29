#include "veingine/assets/file_leaf.hpp"
#include "path_internal.hpp"
#include <string.h>

namespace veingine::assets {
namespace {
char ascii_upper(char c){return c>='a'&&c<='z'?char(c-'a'+'A'):c;}
bool equal_ascii(const char *s,size_t n,const char *literal){
    if(strlen(literal)!=n)return false;
    for(size_t i=0;i<n;++i)if(ascii_upper(s[i])!=literal[i])return false;
    return true;
}
bool reserved_leaf(const char *name,size_t n){
    // Microsoft Win32 filename restrictions (including names with extensions).
    size_t stem=0;while(stem<n&&name[stem]!='.')++stem;
    while(stem&&name[stem-1]==' ')--stem;
    if(equal_ascii(name,stem,"CON")||equal_ascii(name,stem,"PRN")||equal_ascii(name,stem,"AUX")||equal_ascii(name,stem,"NUL")||
       equal_ascii(name,stem,"CONIN$")||equal_ascii(name,stem,"CONOUT$"))return true;
    if(stem!=4&&stem!=5)return false;
    if(!equal_ascii(name,3,"COM")&&!equal_ascii(name,3,"LPT"))return false;
    if(stem==4)return name[3]>='1'&&name[3]<='9';
    const auto first=static_cast<unsigned char>(name[3]),second=static_cast<unsigned char>(name[4]);
    return first==0xc2&&(second==0xb9||second==0xb2||second==0xb3);
}
}
bool file_leaf_name_valid(const char *utf8,size_t bytes){
    if(!bytes||bytes>file_leaf_name_max||!detail::valid_path_utf8(utf8,bytes))return false;
    if(utf8[bytes-1]==' '||utf8[bytes-1]=='.')return false;
    for(size_t i=0;i<bytes;++i){
        const auto c=static_cast<unsigned char>(utf8[i]);
        if(c<32||c=='/'||c==':'||c=='<'||c=='>'||c=='"'||c=='|'||c=='?'||c=='*')return false;
    }
    return !reserved_leaf(utf8,bytes);
}
}
