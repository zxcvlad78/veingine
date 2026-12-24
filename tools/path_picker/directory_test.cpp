#include "directory.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
using namespace veingine::tools::path_picker;
static void check(bool valid,const char *message){if(!valid){fprintf(stderr,"Path picker: %s\n",message);exit(1);}}
static void finish(DirectoryScan &s,Listing &l,int *err){for(unsigned i=0;i<2000;++i){if(scan_poll(s,&l,err))return;usleep(1000);}check(false,"timeout");}
int main(){
    char root[]="/tmp/vein-path-picker-XXXXXX";check(mkdtemp(root),"root");
    char dir[path_capacity],link[path_capacity],file[path_capacity],child[path_capacity];
    check(join_path(root,"sub",dir)&&join_path(root,"link",link)&&join_path(root,"asset.tex",file)&&join_path(dir,"inside",child),"path helpers");
    check(mkdir(dir,0700)==0&&symlink(dir,link)==0,"directory/link");
    FILE *f=fopen(file,"wb");check(f&&fclose(f)==0,"file");f=fopen(child,"wb");check(f&&fclose(f)==0,"child");
    DirectoryScan scan{};Listing list{};int error{};
    check(scan_start(scan,root,32)==0,"start scan");finish(scan,list,&error);
    check(!error&&list.count==3&&list.entries[0].kind==EntryKind::directory&&!listing_find(list,"inside"),"nonrecursive sorted listing");
    check(listing_find(list,"link")->kind==EntryKind::symlink,"no symlink follow");
    check(scan_start(scan,link,32)==0,"start symlink scan");finish(scan,list,&error);check(error==ELOOP&&list.count==3,"symlink refused, previous listing intact");
    check(scan_start(scan,root,1)==0,"bounded scan");finish(scan,list,&error);check(!error&&list.count<=1&&list.truncated,"bounded entry visit");
    check(!name_valid("../x")&&!name_valid("bad\nname")&&!name_valid("\xC0\x80"),"unsafe names");
    char up[path_capacity];check(parent_path(dir,up)&&!strcmp(up,root),"parent");
    scan_destroy(scan);listing_destroy(list);unlink(child);unlink(link);unlink(file);rmdir(dir);rmdir(root);
}
