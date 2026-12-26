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
    private sealed class Session {public nint Probe;public uint Component;}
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
