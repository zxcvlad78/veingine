#pragma once
#include <stdio.h>
#include <string.h>
namespace veinbash_test {
// Compare exact persisted bytes, including truncation and read errors.
inline bool files_equal(const char *a,const char *b){
    FILE *f=fopen(a,"rb"),*h=fopen(b,"rb");
    if(!f||!h){if(f)fclose(f);if(h)fclose(h);return false;}
    bool ok=true;
    for(;;){
        unsigned char x[4096],y[4096];const auto nx=fread(x,1,sizeof(x),f),ny=fread(y,1,sizeof(y),h);
        if(nx!=ny||memcmp(x,y,nx)){ok=false;break;}
        if(!nx){ok=!ferror(f)&&!ferror(h);break;}
    }
    fclose(f);fclose(h);return ok;
}
}
