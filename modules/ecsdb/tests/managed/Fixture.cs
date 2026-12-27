using System;
using System.Buffers.Binary;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Veingine.Ecsdb;
namespace Veingine.Tests;
[StructLayout(LayoutKind.Sequential)]
public struct Probe
{
    public uint Mode, Created, Attached, Ticks, Detached, Destroyed, CleanupStatus;
    public Entity Own;
    public uint QueryCount, QueryGuards;
    public ulong QuerySum;
}
public static unsafe class Fixture
{
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    public static uint Entry(Plugin* plugin,uint size)
    {
        if(plugin==null||size!=(uint)sizeof(Plugin))return Abi.Invalid;
        *plugin=new Plugin { Version=Abi.PluginVersion,Size=size,
            Module=new Module {Version=Abi.Version,Size=(uint)sizeof(Module),
                RequiredCapabilities=Abi.Read|Abi.Compose|Abi.Write,
                Attach=&Attach,Tick=&Tick,Detach=&Detach},Create=&Create,Destroy=&Destroy };
        return Abi.Ok;
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    public static uint QueryEntry(Plugin* plugin,uint size)
    {
        if(plugin==null||size!=(uint)sizeof(Plugin))return Abi.Invalid;
        *plugin=new Plugin {Version=Abi.PluginVersion,Size=size,
            Module=new Module {Version=Abi.Version2,Size=(uint)sizeof(Module),
                RequiredCapabilities=Abi.Read|Abi.Query,
                Attach=&QueryAttach,Tick=&QueryTick,Detach=&Detach},Create=&Create,Destroy=&Destroy};
        return Abi.Ok;
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    public static uint ProjectedEntry(Plugin* plugin,uint size)
    {
        if(plugin==null||size!=(uint)sizeof(Plugin))return Abi.Invalid;
        *plugin=new Plugin { Version=Abi.PluginVersion,Size=size,
            Module=new Module {Version=Abi.Version3,Size=(uint)sizeof(Module),
                RequiredCapabilities=Abi.Read|Abi.Query|Abi.Project,
                Attach=&ProjectedAttach,Tick=&ProjectedTick,Detach=&Detach},Create=&Create,Destroy=&Destroy};
        return Abi.Ok;
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    public static uint BadVersion(Plugin* plugin,uint size)
    {
        if(plugin==null||size!=(uint)sizeof(Plugin))return Abi.Invalid;
        *plugin=new Plugin {Version=Abi.PluginVersion+1,Size=size};return Abi.Ok;
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint Create(void* configuration,ulong bytes,void** output)
    {
        if(configuration==null||bytes!=(ulong)sizeof(nint)||output==null)return Abi.Invalid;
        Probe* p=*(Probe**)configuration;if(p==null)return Abi.Invalid;
        try {
            ++p->Created;
            if(p->Mode==1)throw new InvalidOperationException();
            // GCHandle roots a distinct managed object per session while the
            // unmanaged table passes only an opaque token across the ABI.
            var state=new Session {Probe=(nint)p};
            *output=(void*)GCHandle.ToIntPtr(GCHandle.Alloc(state));return Abi.Ok;
        } catch {return Abi.BackendError;}
    }
    private sealed class Session {public nint Probe;public uint Component,Mark,Tag,ScoreField,TokenField,MarkField;}
    private static Session Get(void* token)=>(Session)GCHandle.FromIntPtr((nint)token).Target!;
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint Attach(void* token,Api* api)
    {
        try {
            var state=Get(token);var p=(Probe*)state.Probe;
            ++p->Attached;
            if(p->Mode==2)throw new InvalidOperationException();
            if(api->Version!=Abi.Version||api->Size!=(uint)sizeof(Api))return Abi.Invalid;
            uint index;ulong wire;
            fixed(byte* key="score\0"u8)
                if(api->ComponentFind(api->Context,key,&index,&wire)!=Abi.Ok||wire!=4)return Abi.Invalid;
            state.Component=index;return Abi.Ok;
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint Tick(void* token,Api* api,ulong delta)
    {
        try {
            var state=Get(token);var p=(Probe*)state.Probe;
            if(delta==0)return Abi.Invalid;
            ++p->Ticks;
            if(p->Mode==3)throw new InvalidOperationException();
            fixed(byte* key="score\0"u8,field="value\0"u8,value="7\0"u8,next="8\0"u8){
                if(p->Ticks==1){
                    if(api->DraftReset(api->Context)!=Abi.Ok||api->DraftAdd(api->Context,key)!=Abi.Ok||
                       api->DraftProperty(api->Context,key,field,value)!=Abi.Ok||api->DraftSpawn(api->Context,&p->Own)!=Abi.Ok)return Abi.BackendError;
                }else {
                    byte* data=stackalloc byte[4];
                    if(api->EntityRead(api->Context,p->Own,state.Component,data,4)!=Abi.Ok||
                        BinaryPrimitives.ReadUInt32LittleEndian(new ReadOnlySpan<byte>(data,4))!=7)return Abi.BackendError;
                    if(api->EntityProperty(api->Context,p->Own,state.Component,field,next)!=Abi.Ok)return Abi.BackendError;
                }
            }
            return Abi.Ok;
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint QueryAttach(void* token,Api* api)
    {
        try {
            var state=Get(token);var p=(Probe*)state.Probe;
            ++p->Attached;
            if(api->Version!=Abi.Version2||api->Size!=(uint)sizeof(ApiV2))return Abi.Invalid;
            uint index;ulong wire;
            fixed(byte* key="score\0"u8)
                if(api->ComponentFind(api->Context,key,&index,&wire)!=Abi.Ok||wire!=4)return Abi.Invalid;
            state.Component=index;return Abi.Ok;
        }catch{return Abi.BackendError;}
    }
    private struct VisitorState {public Probe* Probe;public Api* Api;public uint Component;}
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint QueryVisit(void* opaque,Entity* entities,void* wire,uint count,ulong stride)
    {
        try {
            var state=(VisitorState*)opaque;
            bool projected=state->Probe->Mode!=5&&state->Probe->Mode!=7;
            if(entities==null||count==0||(projected?(wire==null||stride!=4):(wire!=null||stride!=0)))return Abi.Invalid;
            for(uint i=0;i<count;++i){
                uint value;
                if(projected)value=BinaryPrimitives.ReadUInt32LittleEndian(new ReadOnlySpan<byte>((byte*)wire+4*i,4));
                else{
                    uint portable;
                    if(state->Api->EntityRead(state->Api->Context,entities[i],state->Component,&portable,4)!=Abi.Ok)return Abi.Invalid;
                    value=BinaryPrimitives.ReadUInt32LittleEndian(new ReadOnlySpan<byte>(&portable,4));
                }
                if(state->Probe->Mode>=4){
                    if(entities[i].Session!=entities[0].Session||entities[i].Session==0||
                       entities[i].Generation==0||value!=entities[i].Index%101)return Abi.Invalid;
                }else {
                    uint portable;
                    if(state->Api->EntityRead(state->Api->Context,entities[i],state->Component,&portable,4)!=Abi.Ok||
                       BinaryPrimitives.ReadUInt32LittleEndian(new ReadOnlySpan<byte>(&portable,4))!=value)return Abi.Invalid;
                    if(state->Api->EntityDespawn(state->Api->Context,entities[i])!=
                       ((state->Api->Capabilities&Abi.Despawn)!=0?Abi.BadState:Abi.Denied))return Abi.Invalid;
                    ++state->Probe->QueryGuards;
                }
                ++state->Probe->QueryCount;state->Probe->QuerySum+=value;
            }
            return Abi.Ok;
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint QueryTick(void* token,Api* api,ulong delta)
    {
        try {
            var state=Get(token);var p=(Probe*)state.Probe;
            if(delta==0||api->Version!=Abi.Version2||api->Size!=(uint)sizeof(ApiV2))return Abi.Invalid;
            ++p->Ticks;p->QueryCount=0;p->QuerySum=0;p->QueryGuards=0;
            uint tag;ulong wire;
            fixed(byte* key="tag\0"u8)
                if(api->ComponentFind(api->Context,key,&tag,&wire)!=Abi.Ok||wire!=0)return Abi.Invalid;
            uint* required=stackalloc uint[2]{tag,state.Component};
            const int MaxBatch=128;
            Entity* entities=stackalloc Entity[MaxBatch];
            byte* bytes=stackalloc byte[MaxBatch*4];
            uint capacity=p->Mode>=4?MaxBatch:2u;
            if(p->Mode==4||p->Mode==5)required[0]=state.Component;
            bool projected=p->Mode!=5&&p->Mode!=7;
            QuerySpec query=new(){Required=required,RequiredCount=p->Mode==4||p->Mode==5?1u:2u,
                Projection=projected?state.Component:Abi.NoProjection,
                Capacity=capacity,Entities=entities,Wire=projected?bytes:null,WireCapacity=projected?capacity*4ul:0};
            VisitorState visit=new(){Probe=p,Api=api,Component=state.Component};
            return ((ApiV2*)api)->QueryVisit(api->Context,&query,&QueryVisit,&visit);
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint ProjectedAttach(void* token,Api* api)
    {
        try {
            var state=Get(token);var p=(Probe*)state.Probe;
            ++p->Attached;
            if(api->Version!=Abi.Version3||api->Size!=(uint)sizeof(ApiV3))return Abi.Invalid;
            var v3=(ApiV3*)api;uint score,mark,tag;ulong wire;
            fixed(byte* sk="score\0"u8,mk="mark\0"u8,tk="tag\0"u8){
                if(api->ComponentFind(api->Context,sk,&score,&wire)!=Abi.Ok||wire!=4||
                   api->ComponentFind(api->Context,mk,&mark,&wire)!=Abi.Ok||wire!=12||
                   api->ComponentFind(api->Context,tk,&tag,&wire)!=Abi.Ok||wire!=0)return Abi.Invalid;
            }
            uint sf,tf,mf,missing=123;ulong unchanged=456;
            fixed(byte* vk="value\0"u8,ek="token\0"u8,hk="unreflected\0"u8){
                if(v3->FieldFind(api->Context,score,vk,&sf,&wire)!=Abi.Ok||sf!=0||wire!=4||
                   v3->FieldFind(api->Context,mark,ek,&tf,&wire)!=Abi.Ok||tf!=0||wire!=8||
                   v3->FieldFind(api->Context,mark,vk,&mf,&wire)!=Abi.Ok||mf!=1||wire!=4||
                   v3->FieldFind(api->Context,score,hk,&missing,&unchanged)!=Abi.NotFound||
                   missing!=123||unchanged!=456)return Abi.Invalid;
            }
            state.Component=score;state.Mark=mark;state.Tag=tag;
            state.ScoreField=sf;state.TokenField=tf;state.MarkField=mf;return Abi.Ok;
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint ProjectedVisit(void* opaque,Entity* entities,void* wire,uint count,ulong rowBytes)
    {
        try {
            var state=(VisitorState*)opaque;
            if(entities==null||wire==null||count==0||rowBytes!=16)return Abi.Invalid;
            for(uint i=0;i<count;++i){
                var row=new ReadOnlySpan<byte>((byte*)wire+16*i,16);
                ulong exact=BinaryPrimitives.ReadUInt64LittleEndian(row);
                uint mark=BinaryPrimitives.ReadUInt32LittleEndian(row[8..]);
                uint score=BinaryPrimitives.ReadUInt32LittleEndian(row[12..]);
                uint native;
                if(exact!=ulong.MaxValue||mark!=score*2+1||
                   state->Api->EntityRead(state->Api->Context,entities[i],state->Component,&native,4)!=Abi.Ok||
                   BinaryPrimitives.ReadUInt32LittleEndian(new ReadOnlySpan<byte>(&native,4))!=score||
                   state->Api->EntityDespawn(state->Api->Context,entities[i])!=Abi.BadState)return Abi.Invalid;
                ++state->Probe->QueryCount;++state->Probe->QueryGuards;state->Probe->QuerySum+=mark+score;
            }
            QuerySpecV3 nested=new();
            return ((ApiV3*)state->Api)->QueryProjected(state->Api->Context,&nested,&ProjectedVisit,opaque)==Abi.BadState?Abi.Ok:Abi.Invalid;
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint ProjectedTick(void* token,Api* api,ulong delta)
    {
        try {
            var state=Get(token);var p=(Probe*)state.Probe;
            if(delta==0||api->Version!=Abi.Version3||api->Size!=(uint)sizeof(ApiV3))return Abi.Invalid;
            ++p->Ticks;p->QueryCount=0;p->QuerySum=0;p->QueryGuards=0;
            uint* required=stackalloc uint[3]{state.Tag,state.Component,state.Mark};
            uint* markFields=stackalloc uint[2]{state.TokenField,state.MarkField};
            uint scoreField=state.ScoreField;
            QueryProjectionV3* columns=stackalloc QueryProjectionV3[3];
            columns[0]=new(){Component=state.Mark,Fields=markFields,FieldCount=2};
            columns[1]=new(){Component=state.Component,Fields=&scoreField,FieldCount=1};
            columns[2]=new(){Component=state.Tag};
            Entity* entities=stackalloc Entity[2];byte* wire=stackalloc byte[32];
            QuerySpecV3 query=new(){Required=required,RequiredCount=3,Projections=columns,
                ProjectionCount=3,Capacity=2,Entities=entities,Wire=wire,WireCapacity=32};
            VisitorState visit=new(){Probe=p,Api=api,Component=state.Component};
            return ((ApiV3*)api)->QueryProjected(api->Context,&query,&ProjectedVisit,&visit);
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static void Detach(void* token,Api* api)
    {
        try {var p=(Probe*)Get(token).Probe;++p->Detached;
            // Reads/authoring permitted, mutations are not.
            p->CleanupStatus=api->EntityDespawn(api->Context,p->Own);
        } catch { /* No exception crosses ABI. */ }
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static void Destroy(void* token)
    {
        try {var handle=GCHandle.FromIntPtr((nint)token);var state=(Session)handle.Target!;
            ++((Probe*)state.Probe)->Destroyed;handle.Free();
        }catch { /* No exception crosses ABI. */ }
    }
}
