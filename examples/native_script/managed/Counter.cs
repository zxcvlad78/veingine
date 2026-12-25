using System;
using System.Buffers.Binary;
using System.Buffers.Text;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Veingine.Ecsdb;
namespace Veingine.Examples;
// One state per native session; no parallel ECS representation. The ECSDB
// component is the authoritative value, read through its canonical wire codec.
public static unsafe class Counter
{
    private struct State {public uint Component;public Entity Entity;}
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    public static uint Entry(Plugin* plugin,uint size)
    {
        if(plugin==null||size!=(uint)sizeof(Plugin))return Abi.Invalid;
        *plugin=new Plugin {Version=Abi.PluginVersion,Size=size,
            Module=new Module {Version=Abi.Version,Size=(uint)sizeof(Module),
                RequiredCapabilities=Abi.Read|Abi.Compose|Abi.Write,
                Attach=&Attach,Tick=&Tick,Detach=&Detach},Create=&Create,Destroy=&Destroy};
        return Abi.Ok;
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint Create(void* configuration,ulong bytes,void** output)
    {
        if(configuration!=null||bytes!=0||output==null)return Abi.Invalid;
        try {*output=NativeMemory.AllocZeroed((nuint)sizeof(State));return *output==null?Abi.Memory:Abi.Ok;}
        catch(OutOfMemoryException){return Abi.Memory;}catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint Attach(void* user,Api* api)
    {
        try {
            if(api->Version!=Abi.Version||api->Size!=(uint)sizeof(Api))return Abi.Invalid;
            var state=(State*)user;ulong wire;
            fixed(byte* key="counter\0"u8){
                uint status=api->ComponentFind(api->Context,key,&state->Component,&wire);
                if(status!=Abi.Ok)return status;
                return wire==sizeof(uint)?api->DraftAdd(api->Context,key):Abi.Invalid;
            }
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static uint Tick(void* user,Api* api,ulong delta)
    {
        try {
            if(delta==0)return Abi.Invalid;
            var state=(State*)user;
            fixed(byte* field="value\0"u8){
                if(state->Entity.Session==0){
                    uint status=api->DraftSpawn(api->Context,&state->Entity);
                    if(status!=Abi.Ok)return status;
                }
                byte* data=stackalloc byte[sizeof(uint)];
                uint read=api->EntityRead(api->Context,state->Entity,state->Component,data,sizeof(uint));
                if(read!=Abi.Ok)return read;
                uint value=BinaryPrimitives.ReadUInt32LittleEndian(new ReadOnlySpan<byte>(data,sizeof(uint)));
                if(value==uint.MaxValue)return Abi.Limit;
                // Max uint32 decimal digits plus NUL; no allocation per tick.
                Span<byte> text=stackalloc byte[11];
                if(!Utf8Formatter.TryFormat(value+1,text[..^1],out int written))return Abi.BackendError;
                text[written]=0;
                fixed(byte* formatted=text)return api->EntityProperty(api->Context,state->Entity,state->Component,field,formatted);
            }
        }catch{return Abi.BackendError;}
    }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static void Detach(void* user,Api* api) { }
    [UnmanagedCallersOnly(CallConvs=new[]{typeof(CallConvCdecl)})]
    private static void Destroy(void* user) => NativeMemory.Free(user);
}
