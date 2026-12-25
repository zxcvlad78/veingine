// Managed ABI declarations for native_api.h/native_plugin.h. C ABI, not a
// second ECS schema. The matching host validates versions and table sizes.
using System.Runtime.InteropServices;
namespace Veingine.Ecsdb;
public static class Abi
{
    public const uint Version=1, PluginVersion=1;
    public const uint Ok=0, Invalid=1, Limit=2, Memory=3, NotFound=4, Stale=5,
        Denied=6, BadState=7, BackendError=8, Faulted=9;
    public const uint Read=1, Compose=2, Write=4, Despawn=8;
}
[StructLayout(LayoutKind.Sequential)]
public struct Entity { public ulong Session; public uint Index, Generation; }
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Api
{
    public uint Version, Size, Capabilities;
    public void* Context;
    public delegate* unmanaged[Cdecl]<void*,byte*,uint*,ulong*,uint> ComponentFind;
    public delegate* unmanaged[Cdecl]<void*,uint> DraftReset;
    public delegate* unmanaged[Cdecl]<void*,byte*,uint> DraftAdd;
    public delegate* unmanaged[Cdecl]<void*,byte*,byte*,byte*,uint> DraftProperty;
    public delegate* unmanaged[Cdecl]<void*,Entity*,uint> DraftSpawn;
    public delegate* unmanaged[Cdecl]<void*,Entity,uint,void*,ulong,uint> EntityRead;
    public delegate* unmanaged[Cdecl]<void*,Entity,uint,byte*,byte*,uint> EntityProperty;
    public delegate* unmanaged[Cdecl]<void*,Entity,uint> EntityDespawn;
    public delegate* unmanaged[Cdecl]<void*,byte*,ulong,uint> LastError;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Module
{
    public uint Version, Size, RequiredCapabilities;
    public delegate* unmanaged[Cdecl]<void*,Api*,uint> Attach;
    public delegate* unmanaged[Cdecl]<void*,Api*,ulong,uint> Tick;
    public delegate* unmanaged[Cdecl]<void*,Api*,void> Detach;
}
[StructLayout(LayoutKind.Sequential)]
public unsafe struct Plugin
{
    public uint Version, Size;
    public Module Module;
    public delegate* unmanaged[Cdecl]<void*,ulong,void**,uint> Create;
    public delegate* unmanaged[Cdecl]<void*,void> Destroy;
}
