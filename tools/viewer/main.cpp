#include "app.hpp"
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
bool options(int argc,char **argv,Options *out){
    for(int i=1;i<argc;++i){
        const char *name=argv[i];if(++i==argc||!*argv[i])return false;
        const char **dest=!strcmp(name,"--pack")?&out->pack:!strcmp(name,"--font-key")?&out->font:!strcmp(name,"--font-file")?&out->font_file:
            !strcmp(name,"--smoke-key")?&out->smoke:!strcmp(name,"--capture")?&out->capture:!strcmp(name,"--switch-key")?&out->switch_key:!strcmp(name,"--ops-root")?&out->ops_root:!strcmp(name,"--ops-capture")?&out->ops_capture:!strcmp(name,"--picker-capture")?&out->picker_capture:!strcmp(name,"--list-capture")?&out->list_capture:!strcmp(name,"--rig-key")?&out->rig_key:!strcmp(name,"--wrong-rig-key")?&out->wrong_rig_key:!strcmp(name,"--convert-root")?&out->convert_root:!strcmp(name,"--convert-capture")?&out->convert_capture:!strcmp(name,"--atlas-key")?&out->atlas_key:!strcmp(name,"--wrong-atlas-key")?&out->wrong_atlas_key:!strcmp(name,"--bad-clip-key")?&out->bad_clip_key:nullptr;
        if(!dest||*dest)return false;
        *dest=argv[i];
    }
    return ((out->pack&&out->font&&!out->font_file)||(!out->font&&out->font_file))&&(!out->capture||out->smoke)&&(!out->switch_key||out->smoke)&&(!out->ops_root||out->smoke)&&(!out->ops_capture||out->ops_root)&&(!out->picker_capture||out->ops_root)&&(!out->list_capture||out->smoke)&&(!out->rig_key||out->smoke)&&(!out->wrong_rig_key||out->rig_key)&&(!out->convert_root||out->smoke)&&(!out->convert_capture||out->convert_root)&&(!out->atlas_key||out->smoke)&&(!out->wrong_atlas_key||out->atlas_key)&&(!out->bad_clip_key||out->atlas_key);
}
}
int run(int argc,char **argv){
    Options opt{};if(!options(argc,argv,&opt)){fprintf(stderr,"Usage: veingine_viewer [--pack FILE --font-key FONT.ttf | --font-file FONT.ttf [--pack FILE]] [--smoke-key ENTRY --switch-key OTHER_ENTRY --capture FRAME.bmp --ops-root DIR --ops-capture FRAME.bmp --picker-capture FRAME.bmp --list-capture FRAME.bmp --rig-key RIG --wrong-rig-key RIG --convert-root DIR --convert-capture FRAME.bmp --atlas-key TEXTURE --wrong-atlas-key TEXTURE --bad-clip-key ENTRY]\n");return 2;}
    App app{};const bool ok=init(app,opt)&&(opt.smoke?smoke(app,opt):interactive(app));
    if(!ok)fprintf(stderr,"Viewer failed: %s %s\n",app.window_error.message,app.error.message);
    cleanup(app);return ok?0:1;
}
}
int main(int argc,char **argv){return veingine::tools::viewer::run(argc,argv);}
