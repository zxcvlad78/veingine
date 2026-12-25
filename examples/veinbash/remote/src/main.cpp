#include "session.hpp"
#include <stdio.h>
int main(int argc,char **argv){
    namespace r=veingine::examples::veinbash::remote;
    r::Options options{};
    if(!r::parse(argc,argv,&options)){fprintf(stderr,"Usage: veinbash_remote --assets DIRECTORY --map KEY --port PORT [--address IP_OR_LOCALHOST] [--map-seed N] [--tls-ca PEM --tls-host DNS_OR_IP] [--principal ID --ticket-file PRIVATE_FILE] [--smoke --capture PATH | --environment-smoke --capture PATH | --work-smoke --capture PATH | --mobility-work-smoke --capture PATH | --service-stall-smoke --capture PATH]\n");return 2;}
    return r::launch(options)?0:1;
}
