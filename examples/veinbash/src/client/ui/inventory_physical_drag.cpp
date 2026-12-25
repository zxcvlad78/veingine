#include "client/ui/inventory_physical_drag.hpp"
#include "client/app/state.hpp"
#include "simulation/world/world_identity.hpp"
namespace veingine::examples::veinbash::client {
namespace {
bool equal(ui::DragToken a,ui::DragToken b){return a==b;}
bool active(const Client &c,const InventoryModel &m){
    return m.physical&&c.content->storage_grid_profile&&c.config->inventory_popup.physical.grid.present&&
           m.target_identity&&m.inventory_revision&&match_can_change_equipment(*c.match,m.owner,m.target);
}
bool nearby(const InventoryRow &r){return r.key.kind==InventoryRowKind::ground_item||r.key.kind==InventoryRowKind::ground_stack;}
bool slot(const InventoryModel &m,const InventoryRow &r){return r.key.kind==InventoryRowKind::slot&&r.slot<m.slot_count;}
void drag_source(const Client &c,ui::DragSource &out,ui::DragToken token,ui::ImageNode image){
    const auto &s=c.config->inventory_popup;const float size=float(s.drag_preview_size);image.intrinsic={size,size};
    out={token,float(s.drag_threshold),image,{-size*.5f,-size*.5f},true};
}
}
bool inventory_vicinity_drop_point(const Client &c,const InventoryModel &m,float *x,float *z){
    if(!x||!z||!active(c,m))return false;
    const auto &w=c.match->world;const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,m.target,w.scene.local));
    const float radius=actor_collision_radius(w,m.target);
    if(!pose||!isfinite(radius)||radius<=0||c.match->ground_item_reach<=radius)return false;
    // One body diameter is a usable default on all authored scales; compass
    // directions are geometry rather than item/race-dependent offsets.
    const float distance=fminf(radius*2,c.match->ground_item_reach);
    constexpr float diagonal=.7071067811865475f;
    constexpr float directions[][2]{{1,0},{diagonal,diagonal},{0,1},{-diagonal,diagonal},{-1,0},{-diagonal,-diagonal},{0,-1},{diagonal,-diagonal}};
    for(const auto &dir:directions){
        const float px=pose->translation.x+dir[0]*distance,pz=pose->translation.z+dir[1]*distance;float y{};
        if(map_sample_walkable(w.map,px,pz,&y)&&match_ground_observable(*c.match,m.owner,m.target,px,y,pz)){*x=px;*z=pz;return true;}
    }
    return false;
}
void inventory_vicinity_target(const Client &c,const InventoryModel &m,ui::DropTarget &target){
    if(active(c,m)&&c.match->ground_item_reach>0)target={uint64_t(PhysicalDragToken::source),physical_vicinity_token(m),true};
}
void inventory_vicinity_bind(const Client &c,const InventoryModel &m,const InventoryRow &r,ui::DragSource &source,ui::DropTarget &target,const ui::ImageNode &image){
    if(!active(c,m))return;
    if(r.key.kind==InventoryRowKind::storage_header||r.key.kind==InventoryRowKind::storage_item){
        if(r.container_identity&&r.native_revision){
            target={uint64_t(PhysicalDragToken::source),physical_storage_token(m,r),true};
            if(r.key.kind==InventoryRowKind::storage_item&&r.identity&&r.quantity)drag_source(c,source,physical_ground_source(m,r),image);
        }
    }else if(r.key.kind==InventoryRowKind::corpse_slot){
        if(r.container_identity&&r.native_revision&&r.quantity)drag_source(c,source,physical_corpse_source(m,r),image);
    }else if(nearby(r)&&c.match->ground_item_reach>0){
        inventory_vicinity_target(c,m,target);
        if(r.identity&&r.native_revision&&r.quantity)drag_source(c,source,physical_ground_source(m,r),image);
    }else if(slot(m,r)){
        target={uint64_t(PhysicalDragToken::source),physical_slot_target(m.target_identity,r.slot,m.inventory_revision),true};
        if(r.quantity&&(r.identity||m.slots[r.slot].grip))
            drag_source(c,source,physical_slot_source(m.target_identity,r.slot,m.inventory_revision),image);
    }
}
bool inventory_vicinity_gesture(Client &c,const InventoryModel &m,const ui::UiDragDrop &drop,const InventoryRow *from,const InventoryRow *to,InventoryStatus *out,bool commit){
    if(!out||!from||drop.source.token.type!=uint64_t(PhysicalDragToken::source))return false;
    if(from->key.kind==InventoryRowKind::corpse_slot){
        *out=INVENTORY_STALE;
        if(!to||!active(c,m)||!slot(m,*to)||!equal(drop.source.token,physical_corpse_source(m,*from))||
           !equal(drop.target.token,physical_slot_target(m.target_identity,to->slot,m.inventory_revision)))return true;
        if(from->identity){
            *out=match_loot_slot_instance(c.match,m.owner,m.target,from->container_identity,from->identity,from->slot,to->slot,
                from->native_revision,m.inventory_revision,commit);
        }else{
            uint64_t room{};
            if(!inventory_endpoint_available(logistics_inventory(c.match->logistics),{m.target,to->slot},from->resource,&room)){*out=INVENTORY_TOOL;return true;}
            const auto quantity=room<from->quantity?room:from->quantity;
            if(!quantity){*out=INVENTORY_CAPACITY;return true;}
            *out=match_loot_grip(c.match,m.owner,m.target,from->container_identity,{from->resource,quantity},from->slot,to->slot,
                from->native_revision,m.inventory_revision,commit);
        }
        return true;
    }
    if(to&&active(c,m)){
        const bool equip=from->key.kind==InventoryRowKind::storage_item&&slot(m,*to)&&drop.target.token.type==uint64_t(PhysicalDragToken::slot);
        const bool store=slot(m,*from)&&(to->key.kind==InventoryRowKind::storage_header||to->key.kind==InventoryRowKind::storage_item)&&drop.target.token.type==uint64_t(PhysicalDragToken::storage);
        if(equip||store){
            *out=INVENTORY_STALE;
            const auto &external=equip?*from:*to;const auto &body=equip?*to:*from;
            const auto expected_source=equip?physical_ground_source(m,*from):physical_slot_source(m.target_identity,body.slot,m.inventory_revision);
            const auto expected_target=equip?physical_slot_target(m.target_identity,body.slot,m.inventory_revision):physical_storage_token(m,*to);
            if(!equal(drop.source.token,expected_source)||!equal(drop.target.token,expected_target))return true;
            const auto identity=equip?external.identity:body.identity;
            if(!identity){*out=INVENTORY_TOOL;return true;}
            *out=match_storage_instance_transfer(c.match,m.owner,m.target,external.container_identity,identity,body.slot,equip,
                equip?external.native_revision:m.inventory_revision,equip?m.inventory_revision:external.native_revision,commit);
            return true;
        }
    }
    const bool pick=nearby(*from)&&to&&slot(m,*to)&&drop.target.token.type==uint64_t(PhysicalDragToken::slot);
    const bool release=slot(m,*from)&&drop.target.token.type==uint64_t(PhysicalDragToken::vicinity);
    if(!pick&&!release)return false;
    *out=INVENTORY_STALE;
    if(!active(c,m))return true;
    auto *stock=logistics_inventory(c.match->logistics);
    if(pick){
        if(!equal(drop.source.token,physical_ground_source(m,*from))||!equal(drop.target.token,physical_slot_target(m.target_identity,to->slot,m.inventory_revision)))return true;
        const auto ground=world_resolve_identity(c.match->world,from->identity);
        const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(c.match->world.ecs,ground,c.match->world.scene.local));
        if(!pose||!match_ground_observable(*c.match,m.owner,m.target,pose->translation.x,pose->translation.y,pose->translation.z))return true;
        if(!inventory_slot_accepts(stock,m.target,to->slot,from->resource)){*out=INVENTORY_TOOL;return true;}
        if(from->key.kind==InventoryRowKind::ground_item){
            if(to->quantity){*out=INVENTORY_TOOL;return true;}
            if(m.totals.mass_kg+from->mass_kg>m.body_lift_kg){*out=INVENTORY_CAPACITY;return true;}
            *out=commit?match_pickup_item_instance(c.match,m.owner,m.target,from->identity,to->slot,from->native_revision,m.inventory_revision):INVENTORY_OK;
        }else{
            uint64_t room{};if(!inventory_endpoint_available(stock,{m.target,to->slot},from->resource,&room)){*out=INVENTORY_TOOL;return true;}
            const uint64_t quantity=room<from->quantity?room:from->quantity;
            if(!quantity){*out=INVENTORY_CAPACITY;return true;}
            *out=match_pickup_stack(c.match,m.owner,m.target,from->identity,{m.target,to->slot},quantity,from->native_revision,m.inventory_revision,commit);
        }
        return true;
    }
    if(!equal(drop.source.token,physical_slot_source(m.target_identity,from->slot,m.inventory_revision))||
       !equal(drop.target.token,physical_vicinity_token(m))||!from->quantity)return true;
    float x{},z{};if(!inventory_vicinity_drop_point(c,m,&x,&z)){*out=INVENTORY_INVALID;return true;}
    if(from->identity){
        *out=commit?match_drop_item_instance(c.match,m.owner,m.target,from->identity,from->slot,m.inventory_revision,x,z):INVENTORY_OK;
    }else{
        ecs::EcsEntity created{};*out=match_drop_stack(c.match,m.owner,m.target,{m.target,from->slot},
            {from->resource,from->quantity},m.inventory_revision,x,z,&created,commit);
    }
    return true;
}
}
