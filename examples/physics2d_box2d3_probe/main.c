/* Native-only diagnostic fixture. Not a Veingine backend or a replacement for existing 2D semantics. */
#define _POSIX_C_SOURCE 200809L
#include <box2d/box2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

typedef struct Actor { b2BodyId id, floor; float x,y; } Actor;
static void check(int valid,const char *label){
    if(!valid){fprintf(stderr,"Box2D v3 probe: %s\n",label);exit(1);}
}
static double now_ms(void){
    struct timespec ts;
    check(clock_gettime(CLOCK_MONOTONIC,&ts)==0,"monotonic timer");
    return (double)ts.tv_sec*1000.0+(double)ts.tv_nsec/1000000.0;
}
static int compare(const void *a,const void *b){
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static unsigned parse(const char *arg,unsigned max){
    char *end=NULL;
    unsigned long n=strtoul(arg,&end,10);
    check(end&&*end=='\0'&&n>0&&n<=max,"invalid input");
    return (unsigned)n;
}
// Separate native control, not a production solver policy. The body would
// cross the thin floor in one discrete time step from its authored velocity.
static float crossing(int continuous){
    b2WorldDef wd=b2DefaultWorldDef();wd.gravity=(b2Vec2){0,0};wd.maximumLinearSpeed=100;
    wd.enableContinuous=continuous!=0;
    b2WorldId world=b2CreateWorld(&wd);
    check(B2_IS_NON_NULL(world)&&b2World_IsContinuousEnabled(world)==(continuous!=0),"CCD control world");
    b2BodyDef floorDef=b2DefaultBodyDef();b2BodyId floor=b2CreateBody(world,&floorDef);
    b2ShapeDef fixture=b2DefaultShapeDef();fixture.density=0;
    b2Polygon thin=b2MakeBox(5,.01f);
    check(B2_IS_NON_NULL(b2CreatePolygonShape(floor,&fixture,&thin)),"thin floor");
    b2BodyDef bodyDef=b2DefaultBodyDef();bodyDef.type=b2_dynamicBody;
    bodyDef.position=(b2Vec2){0,1};bodyDef.linearVelocity=(b2Vec2){0,-100};
    b2BodyId body=b2CreateBody(world,&bodyDef);
    b2Circle circle={{0,0},.1f};fixture.density=1;
    check(B2_IS_NON_NULL(b2CreateCircleShape(body,&fixture,&circle)),"CCD circle");
    b2World_Step(world,.016666667f,1);
    float y=b2Body_GetPosition(body).y;
    b2DestroyWorld(world);
    return y;
}
int main(int argc,char **argv){
    const b2Version version=b2GetVersion();
    check(version.major==3&&version.minor==1&&version.revision==1,"expected official 3.1.1 SDK");
    if(argc==2&&strcmp(argv[1],"--ccd")==0){
        float continuous=crossing(1),discrete=crossing(0);
        printf("Native CCD thin floor control: continuous_y=%.9f discrete_y=%.9f\n",(double)continuous,(double)discrete);
        return isfinite(continuous)&&isfinite(discrete)&&continuous>=.08f&&discrete<-.11f?0:1;
    }
    check(argc==4,"usage: bodies ticks substeps | --ccd");
    unsigned bodies=parse(argv[1],100000),ticks=parse(argv[2],10000),substeps=parse(argv[3],64);
    check(ticks>20,"need warm ticks");
    unsigned columns=(unsigned)ceil(sqrt((double)bodies)),rows=(bodies+columns-1)/columns;
    const float spacing=2.0f,lane=6.0f,height=3.0f,radius=.5f,mass=2.0f;
    const float extent=(float)columns*spacing*.5f+1.0f;
    Actor *actors=calloc(bodies,sizeof(*actors));
    double *samples=calloc(ticks,sizeof(*samples));
    check(actors&&samples,"fixture allocation");
    b2WorldDef worldDef=b2DefaultWorldDef();
    worldDef.gravity=(b2Vec2){0,-9.81f};
    worldDef.maximumLinearSpeed=100.0f;
    check(worldDef.enableContinuous&&worldDef.enqueueTask==NULL&&worldDef.finishTask==NULL,"native default continuous and one worker");
    double totalStart=now_ms(),spawnStart=totalStart;
    b2WorldId world=b2CreateWorld(&worldDef);
    check(B2_IS_NON_NULL(world)&&b2World_IsContinuousEnabled(world),"world creation with continuous collision");
    b2Polygon floorShape=b2MakeBox(extent,.5f);
    b2Circle circle={{0,0},radius};
    b2ShapeDef floor=b2DefaultShapeDef(),ball=b2DefaultShapeDef();
    floor.material.friction=.7f;floor.material.restitution=0;floor.density=0;
    floor.filter.categoryBits=1;floor.filter.maskBits=1;
    ball.material.friction=.7f;ball.material.restitution=0;
    ball.density=mass/(3.14159265358979323846f*radius*radius);
    ball.filter.categoryBits=1;ball.filter.maskBits=1;ball.enableContactEvents=true;
    unsigned spawned=0;
    for(unsigned row=0;row<rows;++row){
        float floorY=(float)row*lane;
        b2BodyDef fd=b2DefaultBodyDef();fd.type=b2_staticBody;fd.position=(b2Vec2){0,floorY-.5f};
        b2BodyId ground=b2CreateBody(world,&fd);check(B2_IS_NON_NULL(ground),"floor body");
        check(B2_IS_NON_NULL(b2CreatePolygonShape(ground,&floor,&floorShape)),"floor shape");
        for(unsigned col=0;col<columns&&spawned<bodies;++col){
            float x=((float)col+.5f-(float)columns*.5f)*spacing;
            b2BodyDef bd=b2DefaultBodyDef();bd.type=b2_dynamicBody;
            bd.position=(b2Vec2){x,floorY+height};bd.linearDamping=.02f;bd.angularDamping=.02f;bd.isBullet=false;
            b2BodyId id=b2CreateBody(world,&bd);check(B2_IS_NON_NULL(id),"dynamic body");
            check(B2_IS_NON_NULL(b2CreateCircleShape(id,&ball,&circle)),"dynamic shape");
            check(fabsf(b2Body_GetMass(id)-mass)<=.0001f,"actual mass");
            actors[spawned++]=(Actor){id,ground,x,floorY+radius};
        }
    }
    check(spawned==bodies,"all actors spawned");
    double spawnMs=now_ms()-spawnStart;
    double sum=0,max=0,maxBullet=0;
    unsigned maxTick=0;
    uint64_t begins=0,ends=0;
    for(unsigned tick=1;tick<=ticks;++tick){
        double start=now_ms();
        b2World_Step(world,.016666667f,(int)substeps);
        double elapsed=now_ms()-start;
        samples[tick-1]=elapsed;sum+=elapsed;
        if(elapsed>max){max=elapsed;maxTick=tick;}
        b2Profile profile=b2World_GetProfile(world);
        if(profile.bullets>maxBullet)maxBullet=profile.bullets;
        b2ContactEvents ev=b2World_GetContactEvents(world);
        begins+=(uint64_t)ev.beginCount;ends+=(uint64_t)ev.endCount;
    }
    double verifyStart=now_ms(),maxDriftX=0,maxDriftY=0,maxSpeed=0;
    unsigned contacts=0,verified=0;
    for(unsigned i=0;i<bodies;++i){
        Actor a=actors[i];b2Vec2 p=b2Body_GetPosition(a.id),v=b2Body_GetLinearVelocity(a.id);
        double dx=fabs((double)p.x-a.x),dy=fabs((double)p.y-a.y);
        double speed=hypot((double)v.x,(double)v.y);
        maxDriftX=fmax(maxDriftX,dx);maxDriftY=fmax(maxDriftY,dy);maxSpeed=fmax(maxSpeed,speed);
        if(!(dx<=.03&&dy<=.03&&speed<=.03&&fabsf(b2Body_GetAngularVelocity(a.id))<=.03f))continue;
        b2ContactData data[4];
        int n=b2Body_GetContactData(a.id,data,4);
        if(n!=1)continue;
        b2BodyId A=b2Shape_GetBody(data[0].shapeIdA),B=b2Shape_GetBody(data[0].shapeIdB);
        if((B2_ID_EQUALS(A,a.id)&&B2_ID_EQUALS(B,a.floor))||(B2_ID_EQUALS(B,a.id)&&B2_ID_EQUALS(A,a.floor))){++contacts;++verified;}
    }
    const b2Counters counters=b2World_GetCounters(world);
    check(counters.bodyCount==(int)(bodies+rows)&&counters.shapeCount==(int)(bodies+rows),"actual native body and shape count");
    double verifyMs=now_ms()-verifyStart,first=samples[0];
    qsort(samples+20,ticks-20,sizeof(*samples),compare);
    double p50=samples[20+(ticks-21)*50/100],p95=samples[20+(ticks-21)*95/100];
    double destroyStart=now_ms();b2DestroyWorld(world);double destroyMs=now_ms()-destroyStart;
    printf("Box2D3 native-only version=%d.%d.%d workers=1 continuous=1 substeps=%u bodies=%u floors=%u ticks=%u verified=%u floor_contacts=%u begin=%llu end=%llu\n",
       version.major,version.minor,version.revision,substeps,bodies,rows,ticks,verified,contacts,(unsigned long long)begins,(unsigned long long)ends);
    printf("Native probe_ms spawn=%.6f first=%.6f p50=%.6f p95=%.6f max=%.6f max_tick=%u total_steps=%.6f max_bullet_phase=%.6f verify=%.6f destroy=%.6f wall=%.6f\n",
       spawnMs,first,p50,p95,max,maxTick,sum,maxBullet,verifyMs,destroyMs,now_ms()-totalStart);
    printf("Native final drift_x_max=%.9f drift_y_max=%.9f speed_max=%.9f\n",maxDriftX,maxDriftY,maxSpeed);
    free(samples);free(actors);
    return verified==bodies&&contacts==bodies&&begins>=ends&&begins-ends==bodies?0:1;
}
