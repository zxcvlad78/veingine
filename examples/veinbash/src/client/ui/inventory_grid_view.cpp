#include "client/ui/inventory_grid_view.hpp"
#include "client/ui/inventory_physical_drag.hpp"
#include "client/ui/overlay_tree.hpp"
#include "client/app/state.hpp"
#include "client/app/util.hpp"
#include "simulation/world/world_identity.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
namespace {
template<typename T>T *get(ecs::EcsWorld *w,ecs::EcsEntity e,ecs::EcsComponent id){return static_cast<T *>(ecs::ecs_get(w,e,id));}
struct GridItemVisual {ecs::EcsEntity root{},icon{},badge{};char text[32]{};};
bool equal(ui::DragToken a,ui::DragToken b){return a==b;}
}
struct GridPane {
    ecs::EcsWorld *world{};ui::UiComponents ids{};
    ecs::EcsEntity root{},heading{},surface{};
    ecs::EcsEntity *cells{};GridItemVisual *items{};InventoryGridEntryView *rows{};
    ui::GridTrack *tracks{};uint32_t budget{},count{};
    uint64_t bag{},bag_revision{},body_revision{},body_identity{};
    StorageGrid layout{};bool visible{},valid{},interactive{},can_change{};float height{};
    char title[256]{};
};
struct InventoryGridView {
    ecs::EcsWorld *world{};ui::UiComponents ids{};ecs::EcsEntity root{},frame{},track{},thumb{};
    GridPane **panes{};GridPane *highlighted{};uint32_t capacity{},count{};
    uint64_t body{},selected{};bool focus_pending{},rotate{};ui::DragToken rotate_scope{};
};
namespace {
ui::DragToken slot_source(const GridPane &v,uint32_t slot){return physical_slot_source(v.body_identity,slot,v.body_revision);}
ui::DragToken entry_source(const GridPane &v,const InventoryGridEntryView &r){
    // Commodity identities are ledger-local; unique identities belong to
    // the world. The zero key explicitly distinguishes their namespaces.
    return {uint64_t(PhysicalDragToken::source),{r.instance?0:v.bag,r.identity},v.body_revision};
}
ui::DragToken cell_target(const GridPane &v,uint32_t cell){return {uint64_t(PhysicalDragToken::cell),{v.bag,cell},v.bag_revision};}
ui::DragToken entry_target(const GridPane &v,const InventoryGridEntryView &r){return {uint64_t(r.instance?PhysicalDragToken::instance:PhysicalDragToken::stack),{v.bag,r.identity},v.bag_revision};}
ui::DragToken slot_target(const GridPane &v,uint32_t slot){return physical_slot_target(v.body_identity,slot,v.body_revision);}
bool label(GridPane &v,ecs::EcsEntity entity,const char *s){
    auto *text=get<ui::Text>(v.world,entity,v.ids.text);if(!text)return false;*text={s,strlen(s)};return true;
}
bool shown(GridPane &v,ecs::EcsEntity entity,bool on){
    auto *node=get<ui::Node>(v.world,entity,v.ids.node);if(!node)return false;node->display=on?ui::Display::Flex:ui::Display::None;return true;
}
const InventoryGridEntryView *entry_row(const GridPane &v,ecs::EcsEntity entity){
    for(uint32_t i=0;i<v.count;++i)if(v.items[i].root==entity)return v.rows+i;
    return nullptr;
}
bool slot_row(const InventoryModel &m,const InventoryRow &row){
    return row.key.kind==InventoryRowKind::slot&&row.slot<m.slot_count;
}
}
namespace {
uint32_t pane_nodes(uint32_t cells){return 4*cells+3;}
void destroy_pane(GridPane *);
GridPane *create_pane(Client &c,ecs::EcsWorld *world,const ui::UiComponents &ids,ecs::EcsEntity parent,uint32_t cells,uint32_t index){
    const auto &s=c.config->inventory_popup;const auto &style=s.physical.grid;
    if(!style.present)return nullptr;
    auto *v=static_cast<GridPane *>(calloc(1,sizeof(GridPane)));if(!v)return nullptr;
    v->world=world;v->ids=ids;v->budget=cells;
    v->cells=static_cast<ecs::EcsEntity *>(calloc(v->budget,sizeof(*v->cells)));
    v->items=static_cast<GridItemVisual *>(calloc(v->budget,sizeof(*v->items)));
    v->rows=static_cast<InventoryGridEntryView *>(calloc(v->budget,sizeof(*v->rows)));
    v->tracks=static_cast<ui::GridTrack *>(calloc(2*v->budget,sizeof(*v->tracks)));
    const auto &p=c.config->colors;const auto *atlas=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    auto init=[&](){
        if(!v->cells||!v->items||!v->rows||!v->tracks||!atlas)return false;
        ui::Node root{};root.display=ui::Display::None;root.flex_direction=ui::FlexDirection::Column;root.row_gap=ui::px(float(s.gap));root.flex_shrink=0;root.width=ui::percent(100);root.min_width=ui::px(0);
        ui::Node heading{};heading.height=ui::px(float(s.row_height));heading.flex_shrink=0;heading.overflow_x=ui::Overflow::Clip;
        ui::Node surface{};surface.display=ui::Display::None;surface.flex_shrink=0;surface.align_self=ui::Align::Center;surface.overflow_x=surface.overflow_y=ui::Overflow::Clip;
        v->tracks[0]=ui::track_px(1);v->tracks[v->budget]=ui::track_px(1);
        if(!overlay_node(world,ids,root,parent,int32_t(index),&v->root)||!overlay_node(world,ids,heading,v->root,0,&v->heading)||
           !overlay_label(world,ids,v->heading,&c.font.font,float(s.font_size),v->title,color(p.ui_accent))||
           !overlay_node(world,ids,surface,v->root,1,&v->surface)||
           !overlay_add(world,v->surface,ids.grid,ui::GridTemplate{v->tracks,1,v->tracks+v->budget,1}))return false;
        ui::Node cell{};cell.display=ui::Display::None;cell.border=ui::all(ui::px(1));
        for(uint32_t i=0;i<v->budget;++i){
            if(!overlay_node(world,ids,cell,v->surface,int32_t(i),v->cells+i)||
               !overlay_add(world,v->cells[i],ids.placement,ui::GridPlacement{})||
               !overlay_add(world,v->cells[i],ids.background,ui::BackgroundColor{color(p.ui_panel,.9f)})||
               !overlay_add(world,v->cells[i],ids.border,ui::BorderColor{color(p.ui_muted,.65f)})||
               !overlay_add(world,v->cells[i],ids.interaction,ui::Interaction{})||
               !overlay_add(world,v->cells[i],ids.drop_target,ui::DropTarget{}))return false;
            auto &item=v->items[i];ui::Node tile=cell;tile.flex_direction=ui::FlexDirection::Column;tile.align_items=ui::Align::Center;tile.justify_content=ui::Justify::Center;
            ui::Node icon{};icon.flex_shrink=0;icon.align_self=ui::Align::Center;icon.aspect_ratio=1;
            ui::Node badge{};badge.position_type=ui::PositionType::Absolute;badge.bottom=ui::px(0);badge.right=ui::px(2);badge.width=ui::percent(100);badge.height=ui::px(float(s.font_size+2));badge.flex_shrink=0;
            if(!overlay_node(world,ids,tile,v->surface,int32_t(v->budget+i),&item.root)||
               !overlay_add(world,item.root,ids.placement,ui::GridPlacement{})||
               !overlay_add(world,item.root,ids.background,ui::BackgroundColor{color(p.ui_panel,.97f)})||
               !overlay_add(world,item.root,ids.border,ui::BorderColor{color(p.ui_accent,.85f)})||
               !overlay_add(world,item.root,ids.interaction,ui::Interaction{})||
               !overlay_add(world,item.root,ids.drag_source,ui::DragSource{})||
               !overlay_add(world,item.root,ids.drop_target,ui::DropTarget{})||
               !overlay_node(world,ids,icon,item.root,0,&item.icon)||
               !overlay_add(world,item.icon,ids.image,ui::ImageNode{atlas->id,hud_tile_uv(c.config->hud_art,c.config->hud_art.frame[HUD_SLOT]),{1,1},{1,1,1,1}})||
               !overlay_node(world,ids,badge,item.root,1,&item.badge)||
               !overlay_label(world,ids,item.badge,&c.font.font,float(s.font_size),item.text,color(p.ui_accent)))return false;
            auto *alignment=get<ui::TextLayout>(world,item.badge,ids.text_layout);if(!alignment)return false;alignment->align=ui::TextAlign::Right;
        }
        return true;
    };
    if(!init()){destroy_pane(v);return nullptr;}
    return v;
}
void destroy_pane(GridPane *v){if(v){free(v->cells);free(v->items);free(v->rows);free(v->tracks);free(v);}}
bool pane_active(const GridPane *v){return v&&v->visible&&v->valid&&v->interactive;}
bool refresh_pane(GridPane *v,Client &c,const InventoryModel &m,const InventoryRow *r){
    if(!r){v->bag=0;v->count=0;v->visible=v->valid=v->interactive=false;v->height=0;return shown(*v,v->root,false);}
    v->visible=true;const bool within=uint64_t(r->grid.width)*r->grid.height<=v->budget;
    if(v->bag!=r->container_identity||v->bag_revision!=r->native_revision||!v->valid){
        v->count=0;
        if(within&&!inventory_grid_read(logistics_inventory(c.match->logistics),m.owner,world_resolve_identity(c.match->world,r->container_identity),v->rows,v->budget,&v->count))return false;
    }
    v->bag=r->container_identity;v->bag_revision=r->native_revision;v->body_revision=m.inventory_revision;v->body_identity=m.target_identity;v->layout=r->grid;
    v->valid=within;v->can_change=match_can_change_equipment(*c.match,m.owner,m.target);const auto &style=c.config->inventory_popup.physical.grid;
    if(c.config->inventory_popup.physical.layout.present&&r->resource<c.content->resource_count)
        snprintf(v->title,sizeof(v->title),"%s  |  %.1f/%.1f kg",prefab_name(*c.content->resources[r->resource]),r->mass_kg,r->capacity.mass_kg);
    else snprintf(v->title,sizeof(v->title),"%s: %s (%u × %u)",style.heading,m.slots[r->slot].id,r->grid.width,r->grid.height);
    return shown(*v,v->root,true)&&label(*v,v->heading,within?v->title:style.unavailable);
}
bool layout_pane(GridPane *v,Client &c,float available_width,float available_height,float maximum_cell){
    if(!v||!v->visible)return true;
    v->interactive=false;
    auto *surface=get<ui::Node>(v->world,v->surface,v->ids.node);auto *grid=get<ui::GridTemplate>(v->world,v->surface,v->ids.grid);
    auto *root=get<ui::Node>(v->world,v->root,v->ids.node);
    if(!surface||!grid||!root)return false;
    const auto &s=c.config->inventory_popup;const auto &style=s.physical.grid;
    // A tall compartment is scrolled rather than made illegible or hidden.
    const float height_cell=fmaxf(float(style.min_cell_px),available_height/float(v->layout.height));
    const float cell=floorf(fminf(maximum_cell,fminf(available_width/float(v->layout.width),height_cell)));
    if(!v->valid||cell<float(style.min_cell_px)){surface->display=ui::Display::None;v->height=float(s.row_height);root->height=ui::px(v->height);return label(*v,v->heading,style.unavailable);}
    v->interactive=v->can_change;surface->display=ui::Display::Grid;surface->width=ui::px(cell*v->layout.width);surface->height=ui::px(cell*v->layout.height);
    v->height=float(s.row_height+s.gap)+cell*v->layout.height;root->height=ui::px(v->height);
    for(uint32_t i=0;i<v->layout.width;++i)v->tracks[i]=ui::track_px(cell);
    for(uint32_t i=0;i<v->layout.height;++i)v->tracks[v->budget+i]=ui::track_px(cell);
    *grid={v->tracks,v->layout.width,v->tracks+v->budget,v->layout.height};
    const uint32_t cells=v->layout.width*v->layout.height;const auto &art=c.config->hud_art;
    for(uint32_t i=0;i<v->budget;++i){
        const bool active=i<cells;auto *placement=get<ui::GridPlacement>(v->world,v->cells[i],v->ids.placement);
        auto *drop=get<ui::DropTarget>(v->world,v->cells[i],v->ids.drop_target);
        if(!placement||!drop||!shown(*v,v->cells[i],active))return false;
        *drop={};if(active){*placement={i%v->layout.width,i/v->layout.width,1,1};*drop={uint64_t(PhysicalDragToken::source),cell_target(*v,i),v->interactive};}
        auto &item=v->items[i];const bool occupied=i<v->count;
        if(!shown(*v,item.root,occupied))return false;
        auto *ip=get<ui::GridPlacement>(v->world,item.root,v->ids.placement);auto *source=get<ui::DragSource>(v->world,item.root,v->ids.drag_source);
        auto *target=get<ui::DropTarget>(v->world,item.root,v->ids.drop_target);auto *image=get<ui::ImageNode>(v->world,item.icon,v->ids.image);
        auto *icon=get<ui::Node>(v->world,item.icon,v->ids.node);
        if(!ip||!source||!target||!image||!icon)return false;
        *source={};*target={};if(!occupied)continue;
        const auto &r=v->rows[i];if(r.amount.resource>=c.content->resource_count)return false;
        const auto *shape=prefab_storage_footprint(*c.content->resources[r.amount.resource]);if(!shape)return false;
        *ip={r.placement.x,r.placement.y,r.placement.rotated?shape->height:shape->width,r.placement.rotated?shape->width:shape->height};
        icon->width=icon->height=ui::px(cell*.8f);image->uv=hud_tile_uv(art,hud_icon(art.resource_icons,art.resource_count,c.content->resources[r.amount.resource]->id,art.fallback));
        if(r.maximum)snprintf(item.text,sizeof(item.text),"%u%%",unsigned(uint64_t(r.durability)*100/r.maximum));
        else snprintf(item.text,sizeof(item.text),"%llu",(unsigned long long)r.amount.quantity);
        if(!label(*v,item.badge,item.text))return false;
        auto preview=*image;const float size=float(s.drag_preview_size);preview.intrinsic={size,size};
        *source={entry_source(*v,r),float(s.drag_threshold),preview,{-size*.5f,-size*.5f},v->interactive,true};
        *target={uint64_t(PhysicalDragToken::source),entry_target(*v,r),v->interactive};
    }
    return label(*v,v->heading,v->title);
}
bool bind_pane_slot(const GridPane *v,Client &c,const InventoryModel &m,const InventoryRow &row,ui::DragSource &source,ui::DropTarget &target,const ui::ImageNode &image){
    if(!pane_active(v)||!slot_row(m,row)||!match_can_change_equipment(*c.match,m.owner,m.target))return true;
    target={uint64_t(PhysicalDragToken::source),slot_target(*v,row.slot),true};
    if(row.quantity&&row.resource<c.content->resource_count&&
       (row.identity||m.slots[row.slot].grip)&&!prefab_inventory_capacity(*c.content->resources[row.resource])&&
       prefab_storage_footprint(*c.content->resources[row.resource])){
        auto preview=image;const auto &s=c.config->inventory_popup;const float size=float(s.drag_preview_size);preview.intrinsic={size,size};
        source={slot_source(*v,row.slot),float(s.drag_threshold),preview,{-size*.5f,-size*.5f},true};
    }
    return true;
}
bool pane_point(const GridPane *v,bool stack,bool instance,uint64_t id,ui::UiPoint *out){
    if(!v||!out||!v->visible||!v->valid)return false;
    ecs::EcsEntity entity{};
    if(stack){for(uint32_t i=0;i<v->count;++i)if(v->rows[i].identity==id&&v->rows[i].instance==instance){entity=v->items[i].root;break;}}
    else if(id<uint64_t(v->layout.width)*v->layout.height)entity=v->cells[id];
    const auto *node=entity.generation?get<ui::ComputedNode>(v->world,entity,v->ids.computed):nullptr;
    if(!node||!node->visible||!node->laid_out)return false;
    const float x0=fmaxf(node->rect.x,node->clip.x),y0=fmaxf(node->rect.y,node->clip.y);
    const float x1=fminf(node->rect.x+node->rect.width,node->clip.x+node->clip.width),y1=fminf(node->rect.y+node->rect.height,node->clip.y+node->clip.height);
    if(!(x1>x0&&y1>y0))return false;
    *out={(x0+x1)*.5f,(y0+y1)*.5f};return true;
}
bool choose_free_grip(const Client &c,const InventoryModel &m,uint32_t resource,uint64_t requested,bool incoming,uint32_t *slot,uint64_t *quantity,ecs::EcsEntity unique={}){
    if(resource>=c.content->resource_count||!requested||!slot||!quantity)return false;
    auto *stock=logistics_inventory(c.match->logistics);double mass=prefab_unit_mass(*c.content->resources[resource]);
    if(unique.generation){const auto *native=static_cast<const ItemMass *>(ecs::ecs_get_const(c.match->world.ecs,unique,c.match->world.item_mass));if(!native||!isfinite(native->unit_mass)||native->unit_mass<=0)return false;mass=native->unit_mass;}
    for(uint32_t i=0;i<m.slot_count;++i){
        const auto *grip=m.slots[i].grip;uint32_t current{};
        if(!grip||!inventory_slot_resource(stock,m.target,i,&current)||current!=inventory_no_item||
           !inventory_slot_accepts(stock,m.target,i,resource))continue;
        uint64_t room{};
        if(incoming&&!unique.generation){if(!inventory_endpoint_available(stock,{m.target,i},resource,&room))continue;}
        else if(requested<=grip->units&&static_cast<long double>(requested)*mass<=grip->mass_kg)room=requested;
        if(!room)continue;
        *slot=i;*quantity=room<requested?room:requested;return true;
    }
    return false;
}
InventoryStatus exact_grid_quantity(Client &c,const InventoryModel &m,const InventoryGridQuantity &q,uint64_t requested,InventoryGridMode mode){
    if(q.owner!=m.owner_identity||q.actor!=m.target_identity||q.scope.body_revision!=m.inventory_revision)return INVENTORY_STALE;
    if(!requested||requested>q.maximum)return INVENTORY_CAPACITY;
    uint32_t hand{};uint64_t amount{};
    if(!choose_free_grip(c,m,q.resource,requested,false,&hand,&amount)||amount!=requested)return INVENTORY_TOOL;
    return match_grid_transfer(c.match,m.owner,m.target,q.source,q.destination,hand,q.scope,q.stack,requested,q.placement,q.merge,mode);
}
bool run_grid_gesture(GridPane *v,const GridPane *source_pane,Client &c,const InventoryModel &m,const ui::UiDragDrop &drop,
                                 const InventoryRow *source_slot,const InventoryRow *target_slot,bool rotate,InventoryStatus *out,InventoryGridMode mode,InventoryGridQuantity *quantity=nullptr){
    if(!v||!out||drop.source.token.type!=uint64_t(PhysicalDragToken::source))return false;
    *out=INVENTORY_STALE;
    if(!pane_active(v)||m.inventory_revision!=v->body_revision)return true;
    const auto *from=source_pane?entry_row(*source_pane,drop.source.entity):nullptr,*to=entry_row(*v,drop.target.entity);
    const bool from_slot=source_slot&&slot_row(m,*source_slot)&&source_slot->quantity&&equal(drop.source.token,slot_source(*v,source_slot->slot));
    const bool from_entry=from&&pane_active(source_pane)&&equal(drop.source.token,entry_source(*source_pane,*from));
    const bool from_ground=source_slot&&(source_slot->key.kind==InventoryRowKind::ground_stack||source_slot->key.kind==InventoryRowKind::ground_item)&&equal(drop.source.token,physical_ground_source(m,*source_slot));
    if(!from_slot&&!from_entry&&!from_ground)return true;
    const InventoryGridGesture scope{v->body_revision,v->bag_revision};
    auto *stock=logistics_inventory(c.match->logistics);const auto bag=world_resolve_identity(c.match->world,v->bag);
    const bool preview=mode==InventoryGridMode::preview;
    const bool between=from_entry&&source_pane!=v;
    const auto transfer=[&](StoragePlacement placement,uint64_t merge_stack,uint64_t merge_room){
        const auto unique=from->instance?world_resolve_identity(c.match->world,from->identity):ecs::EcsEntity{};
        uint64_t requested=from->amount.quantity;
        if(merge_stack&&requested>merge_room)requested=merge_room;
        if(!requested)return INVENTORY_CAPACITY;
        const InventoryGridTransferGesture transfer_scope{v->body_revision,source_pane->bag_revision,v->bag_revision};
        if(from->instance){
            uint32_t hand{};uint64_t amount{};
            if(!choose_free_grip(c,m,from->amount.resource,requested,false,&hand,&amount,unique))return INVENTORY_TOOL;
            return match_grid_transfer_instance(c.match,m.owner,m.target,source_pane->bag,v->bag,hand,transfer_scope,from->identity,placement,mode);
        }
        const InventoryGridQuantity q{m.owner_identity,m.target_identity,source_pane->bag,v->bag,from->identity,merge_stack,requested,
            transfer_scope,placement,from->amount.resource};
        if(quantity){
            const auto code=exact_grid_quantity(c,m,q,1,InventoryGridMode::preview);
            if(code==INVENTORY_OK)*quantity=q;
            return code;
        }
        return exact_grid_quantity(c,m,q,requested,mode);
    };
    const auto pick_ground=[&](StoragePlacement placement,uint64_t merge_stack,uint64_t merge_room){
        const auto *shape=prefab_storage_footprint(*c.content->resources[source_slot->resource]);if(!shape)return INVENTORY_CAPACITY;
        const auto ground=world_resolve_identity(c.match->world,source_slot->identity);
        const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(c.match->world.ecs,ground,c.match->world.scene.local));
        if(!pose||!match_ground_observable(*c.match,m.owner,m.target,pose->translation.x,pose->translation.y,pose->translation.z))return INVENTORY_INVALID;
        if(source_slot->key.kind==InventoryRowKind::ground_item){
            if(merge_stack)return INVENTORY_CAPACITY;
            uint32_t hand{};uint64_t amount{};if(!choose_free_grip(c,m,source_slot->resource,1,true,&hand,&amount,ground))return INVENTORY_TOOL;
            return preview?inventory_grid_pickup_instance(stock,m.owner,ground,source_slot->native_revision,bag,{m.target,hand},scope,placement,mode):
                match_grid_pickup_instance(c.match,m.owner,m.target,source_slot->identity,source_slot->native_revision,v->bag,hand,scope,placement);
        }
        uint64_t requested=source_slot->quantity<shape->max_stack?source_slot->quantity:shape->max_stack;
        if(merge_stack&&requested>merge_room)requested=merge_room;
        uint32_t hand{};uint64_t amount{};if(!choose_free_grip(c,m,source_slot->resource,requested,true,&hand,&amount))return INVENTORY_TOOL;
        return preview?inventory_grid_pickup_stack(stock,m.owner,ground,source_slot->native_revision,bag,{m.target,hand},scope,amount,placement,merge_stack,mode):
            match_grid_pickup_stack(c.match,m.owner,m.target,source_slot->identity,source_slot->native_revision,v->bag,hand,scope,amount,placement,merge_stack);
    };
    if(from_entry&&equal(drop.target.token,physical_vicinity_token(m))){
        uint32_t hand{};uint64_t amount{};
        const auto unique=from->instance?world_resolve_identity(c.match->world,from->identity):ecs::EcsEntity{};
        if(!choose_free_grip(c,m,from->amount.resource,from->amount.quantity,false,&hand,&amount,unique)){*out=INVENTORY_TOOL;return true;}
        float x{},z{};if(!inventory_vicinity_drop_point(c,m,&x,&z)){*out=INVENTORY_INVALID;return true;}
        if(from->instance){
            *out=preview?inventory_grid_drop_instance(stock,m.owner,bag,unique,{m.target,hand},scope,x,z,mode):
                match_grid_drop_instance(c.match,m.owner,m.target,v->bag,hand,scope,from->identity,x,z);
            return true;
        }
        ecs::EcsEntity created{};*out=preview?inventory_grid_drop_stack(stock,m.owner,bag,from->identity,{m.target,hand},scope,amount,x,z,&created,mode):
            match_grid_drop_stack(c.match,m.owner,m.target,v->bag,hand,scope,from->identity,amount,x,z,&created);
        return true;
    }
    if(target_slot&&slot_row(m,*target_slot)&&equal(drop.target.token,slot_target(*v,target_slot->slot))){
        if(from_entry){
            if(from->instance)*out=preview?inventory_grid_take_instance(stock,m.owner,bag,world_resolve_identity(c.match->world,from->identity),{m.target,target_slot->slot},scope,mode):
                match_grid_take_instance(c.match,m.owner,m.target,v->bag,target_slot->slot,scope,from->identity);
            else *out=preview?inventory_grid_take(stock,m.owner,bag,from->identity,{m.target,target_slot->slot},scope,from->amount.quantity,mode):
                match_grid_take(c.match,m.owner,m.target,v->bag,target_slot->slot,scope,from->identity,from->amount.quantity);
        }
        return true;
    }
    if(to&&equal(drop.target.token,entry_target(*v,*to))){
        *out=INVENTORY_CAPACITY;
        if(from_ground&&source_slot->key.kind==InventoryRowKind::ground_stack&&!to->instance&&source_slot->resource==to->amount.resource){
            const auto *shape=prefab_storage_footprint(*c.content->resources[to->amount.resource]);
            if(shape&&shape->max_stack>=to->amount.quantity)*out=pick_ground(to->placement,to->identity,shape->max_stack-to->amount.quantity);
        }else if(from_entry&&from->identity!=to->identity&&!from->instance&&!to->instance&&from->amount.resource==to->amount.resource){
            const auto *shape=prefab_storage_footprint(*c.content->resources[to->amount.resource]);
            if(shape&&shape->max_stack>=to->amount.quantity)*out=transfer(to->placement,to->identity,shape->max_stack-to->amount.quantity);
        }else if(from_slot&&!source_slot->identity&&!to->instance)*out=preview?inventory_grid_stow(stock,m.owner,{m.target,source_slot->slot},bag,scope,{source_slot->resource,source_slot->quantity},to->placement,to->identity,mode):
            match_grid_stow(c.match,m.owner,m.target,v->bag,source_slot->slot,scope,{source_slot->resource,source_slot->quantity},to->placement,to->identity);
        return true;
    }
    const uint32_t cells=v->layout.width*v->layout.height;
    for(uint32_t i=0;i<cells;++i)if(v->cells[i]==drop.target.entity&&equal(drop.target.token,cell_target(*v,i))){
        const StoragePlacement p{i%v->layout.width,i/v->layout.width,bool((from_entry&&from->placement.rotated)!=rotate)};
        if(from_ground)*out=pick_ground(p,0,0);
        else if(from_slot){
            if(source_slot->identity)*out=preview?inventory_grid_stow_instance(stock,m.owner,{m.target,source_slot->slot},bag,scope,world_resolve_identity(c.match->world,source_slot->identity),p,mode):
                match_grid_stow_instance(c.match,m.owner,m.target,v->bag,source_slot->slot,scope,source_slot->identity,p);
            else *out=preview?inventory_grid_stow(stock,m.owner,{m.target,source_slot->slot},bag,scope,{source_slot->resource,source_slot->quantity},p,0,mode):
                match_grid_stow(c.match,m.owner,m.target,v->bag,source_slot->slot,scope,{source_slot->resource,source_slot->quantity},p);
        }else if(between||quantity)*out=transfer(p,0,0);
        else if(from->instance)*out=preview?inventory_grid_reposition_instance(stock,m.owner,bag,world_resolve_identity(c.match->world,from->identity),scope.bag_revision,p,mode):
            match_grid_reposition_instance(c.match,m.owner,m.target,v->bag,from->identity,scope.bag_revision,p);
        else *out=preview?inventory_grid_reposition(stock,m.owner,bag,from->identity,scope.bag_revision,p,mode):
            match_grid_reposition(c.match,m.owner,m.target,v->bag,from->identity,scope.bag_revision,p);
        return true;
    }
    return true;
}
}
namespace {
void clear_highlight(GridPane &v,const Client &c){
    const auto &p=c.config->colors;
    for(uint32_t i=0;i<v.budget;++i){
        get<ui::BorderColor>(v.world,v.cells[i],v.ids.border)->color=color(p.ui_muted,.65f);
        get<ui::BorderColor>(v.world,v.items[i].root,v.ids.border)->color=color(p.ui_accent,.85f);
    }
}
GridPane *source_pane(const InventoryGridView &g,ecs::EcsEntity entity){
    for(uint32_t i=0;i<g.count;++i)if(entry_row(*g.panes[i],entity))return g.panes[i];
    return nullptr;
}
GridPane *target_pane(const InventoryGridView &g,const ui::UiDragDrop &drop,GridPane *source){
    for(uint32_t i=0;i<g.count;++i){auto *v=g.panes[i];
        if(entry_row(*v,drop.target.entity))return v;
        if(!v->valid)continue;
        const uint32_t cells=v->layout.width*v->layout.height;
        for(uint32_t j=0;j<cells;++j)if(v->cells[j]==drop.target.entity)return v;
    }
    return source;
}
GridPane *selected_pane(const InventoryGridView *g){
    if(!g||!g->count)return nullptr;
    for(uint32_t i=0;i<g->count;++i)if(g->panes[i]->bag==g->selected)return g->panes[i];
    return g->panes[0];
}
void tint_target(GridPane &v,const GridPane *source,Client &c,ui::UiDragView drag,const InventoryRow *source_slot,bool rotate,InventoryStatus result){
    const auto &p=c.config->colors;const auto tint=color(result==INVENTORY_OK?p.ui_valid:p.ui_warning);
    for(uint32_t i=0;i<v.count;++i)if(v.items[i].root==drag.target.entity){
        get<ui::BorderColor>(v.world,v.items[i].root,v.ids.border)->color=tint;return;
    }
    const uint32_t cells=v.layout.width*v.layout.height;
    for(uint32_t i=0;i<cells;++i)if(v.cells[i]==drag.target.entity){
        const auto *from=source?entry_row(*source,drag.source.entity):nullptr;
        const uint32_t resource=from?from->amount.resource:source_slot?source_slot->resource:inventory_no_item;
        const auto *shape=resource<c.content->resource_count?prefab_storage_footprint(*c.content->resources[resource]):nullptr;
        const bool rotated=bool((from&&from->placement.rotated)!=rotate);
        const uint32_t w=shape?(rotated?shape->height:shape->width):1,h=shape?(rotated?shape->width:shape->height):1;
        const uint32_t x=i%v.layout.width,y=i/v.layout.width;
        for(uint32_t dy=0;dy<h&&dy<v.layout.height-y;++dy)for(uint32_t dx=0;dx<w&&dx<v.layout.width-x;++dx)
            get<ui::BorderColor>(v.world,v.cells[(y+dy)*v.layout.width+x+dx],v.ids.border)->color=tint;
        return;
    }
}
}
bool inventory_grid_view_budget(const Client &c,InventoryGridBudget *out){
    if(!out)return false;
    *out={};
    const auto &style=c.config->inventory_popup.physical.grid;
    if(!style.present||!c.content||!c.content->storage_grid_profile)return true;
    const auto &economy=c.match->economy;
    for(uint32_t i=0;i<economy.prefab_count;++i){
        const auto &e=economy.prefabs[i];uint32_t panes=0;
        for(uint32_t j=0;j<e.slot_count;++j){
            const auto &slot=e.slots[j];bool grid=false;
            for(uint32_t k=0;k<slot.allowed_count;++k){
                if(slot.allowed[k]>=c.content->resource_count)return false;
                const auto *shape=prefab_storage_grid(*c.content->resources[slot.allowed[k]]);
                if(!shape)continue;
                grid=true;const uint64_t cells=uint64_t(shape->width)*shape->height;
                if(cells<=style.max_cells&&cells>out->cells)out->cells=uint32_t(cells);
            }
            if(grid)++panes;
        }
        if(panes>out->panes)out->panes=panes;
    }
    const auto instances=inventory_stats(logistics_inventory(c.match->logistics)).max_instances;
    if(out->panes>instances)out->panes=instances;
    if(!out->panes){*out={};return true;}
    if(!out->cells)out->cells=1; // heading still shows authored oversized grid
    const uint64_t nodes=1+(c.config->inventory_popup.physical.layout.present?3u:0u)+uint64_t(out->panes)*pane_nodes(out->cells);
    if(nodes>UINT32_MAX||out->panes>INT32_MAX)return false;
    out->nodes=uint32_t(nodes);return true;
}
InventoryGridView *inventory_grid_view_create(Client &c,ecs::EcsWorld *world,const ui::UiComponents &ids,ecs::EcsEntity parent,InventoryGridBudget budget){
    if(!budget.panes||!budget.cells)return nullptr;
    auto *g=static_cast<InventoryGridView *>(calloc(1,sizeof(InventoryGridView)));if(!g)return nullptr;
    g->world=world;g->ids=ids;g->capacity=budget.panes;
    g->panes=static_cast<GridPane **>(calloc(g->capacity,sizeof(*g->panes)));
    ui::Node root{};root.display=ui::Display::None;root.flex_direction=ui::FlexDirection::Column;
    const bool embedded=c.config->inventory_popup.physical.layout.present;
    root.width=embedded?ui::percent(100):ui::px(0);root.min_width=ui::px(0);root.flex_grow=embedded?1:3;
    if(embedded){root.height=ui::px(0);root.min_height=ui::px(0);}
    root.row_gap=ui::px(float(c.config->inventory_popup.gap));
    root.overflow_y=ui::Overflow::Scroll;root.overflow_x=ui::Overflow::Clip;
    const auto &s=c.config->inventory_popup;const auto &p=c.config->colors;
    if(embedded){
        ui::Node frame{};frame.display=ui::Display::None;frame.flex_grow=1;frame.width=ui::percent(100);frame.height=ui::px(0);frame.min_height=ui::px(0);frame.flex_direction=ui::FlexDirection::Column;
        if(!overlay_node(world,ids,frame,parent,5,&g->frame)){inventory_grid_view_destroy(g);return nullptr;}
        parent=g->frame;
    }
    if(!g->panes||!overlay_node(world,ids,root,parent,embedded?0:2,&g->root)||!overlay_add(world,g->root,ids.scroll,ui::ScrollPosition{})){
        inventory_grid_view_destroy(g);return nullptr;
    }
    if(embedded){
        ui::Node track{};track.display=ui::Display::None;track.position_type=ui::PositionType::Absolute;
        track.right=ui::px(0);track.top=ui::px(0);track.width=ui::px(float(s.gap));track.height=ui::percent(100);
        ui::Node thumb{};thumb.position_type=ui::PositionType::Absolute;thumb.width=ui::percent(100);thumb.height=ui::px(0);thumb.top=ui::px(0);
        if(!overlay_node(world,ids,track,g->frame,1,&g->track)||!overlay_add(world,g->track,ids.background,ui::BackgroundColor{color(p.ui_muted,.35f)})||
           !overlay_node(world,ids,thumb,g->track,0,&g->thumb)||!overlay_add(world,g->thumb,ids.background,ui::BackgroundColor{color(p.ui_accent,.9f)})){
            inventory_grid_view_destroy(g);return nullptr;
        }
    }
    for(uint32_t i=0;i<g->capacity;++i){g->panes[i]=create_pane(c,world,ids,g->root,budget.cells,i);
        if(!g->panes[i]){inventory_grid_view_destroy(g);return nullptr;}}
    return g;
}
void inventory_grid_view_destroy(InventoryGridView *g){
    if(!g)return;
    if(g->panes)for(uint32_t i=0;i<g->capacity;++i)destroy_pane(g->panes[i]);
    free(g->panes);free(g);
}
bool inventory_grid_view_reset(InventoryGridView *g){
    if(!g)return true;
    auto *scroll=get<ui::ScrollPosition>(g->world,g->root,g->ids.scroll);if(!scroll)return false;
    *scroll={};g->body=0;g->selected=0;g->focus_pending=false;g->rotate=false;g->rotate_scope={};return true;
}
uint64_t inventory_grid_view_selected(const InventoryGridView *g){return g?g->selected:0;}
bool inventory_grid_view_refresh(InventoryGridView *g,Client &c,const InventoryModel &m,InventoryRowKey selection){
    if(!g)return true;
    const uint64_t old_selected=g->body==m.target_identity?g->selected:0;g->count=0;
    uint64_t first=0,selected=0;bool old=false;
    if(m.physical&&c.content->storage_grid_profile)for(uint32_t i=0;i<m.count;++i){
        const auto &r=m.rows[i];if(r.key.kind!=InventoryRowKind::slot||!storage_grid_valid(r.grid))continue;
        if(g->count==g->capacity||!refresh_pane(g->panes[g->count++],c,m,&r))return false;
        if(!first)first=r.container_identity;
        if(r.key==selection)selected=r.container_identity;
        old|=old_selected==r.container_identity;
    }
    for(uint32_t i=g->count;i<g->capacity;++i)if(!refresh_pane(g->panes[i],c,m,nullptr))return false;
    auto *root=get<ui::Node>(g->world,g->root,g->ids.node);auto *scroll=get<ui::ScrollPosition>(g->world,g->root,g->ids.scroll);
    if(!root||!scroll)return false;
    root->display=g->count?ui::Display::Flex:ui::Display::None;
    if(g->frame.generation){
        auto *frame=get<ui::Node>(g->world,g->frame,g->ids.node);if(!frame)return false;
        frame->display=root->display;
    }
    if(g->body!=m.target_identity||!g->count)*scroll={};
    g->body=m.target_identity;g->selected=selected?selected:old?old_selected:first;
    g->focus_pending|=selected&&selected!=old_selected;
    return true;
}
bool inventory_grid_view_layout(InventoryGridView *g,Client &c,float width,float height){
    if(!g||!g->count)return true;
    const auto &style=c.config->inventory_popup;
    // Fit all visible compartments when their authored minimum dimensions
    // allow it; larger inventories retain readable cell sizes and scroll.
    uint64_t rows=0;float headers=float(g->count-1)*float(style.gap);
    for(uint32_t i=0;i<g->count;++i){
        const auto &v=*g->panes[i];headers+=float(style.row_height);
        if(v.valid){rows+=v.layout.height;headers+=float(style.gap);}
    }
    const auto &grid=style.physical.grid;
    const float fit=rows?floorf((height-headers)/float(rows)):float(grid.cell_px);
    // Keep an authored gutter for the scroll thumb; no item hitbox overlaps it.
    if(g->track.generation)width=fmaxf(0,width-2*float(style.gap));
    const float maximum_cell=fit>=float(grid.min_cell_px)?fminf(fit,float(grid.cell_px)):float(grid.cell_px);
    float y=0,selected_y=0,selected_h=0;
    for(uint32_t i=0;i<g->count;++i){auto *v=g->panes[i];
        if(!layout_pane(v,c,width,height,maximum_cell))return false;
        if(v->bag==g->selected){selected_y=y;selected_h=v->height;}
        y+=v->height+float(style.gap);
    }
    auto *scroll=get<ui::ScrollPosition>(g->world,g->root,g->ids.scroll);if(!scroll)return false;
    if(g->focus_pending){
        if(selected_y<scroll->y)scroll->y=selected_y;
        else if(selected_y+selected_h>scroll->y+height)scroll->y=fmaxf(0,selected_y+selected_h-height);
        g->focus_pending=false;
    }
    if(g->track.generation){
        auto *track=get<ui::Node>(g->world,g->track,g->ids.node),*thumb=get<ui::Node>(g->world,g->thumb,g->ids.node);
        if(!track||!thumb)return false;
        const float total=fmaxf(0,y-float(style.gap)),range=fmaxf(0,total-height);
        scroll->y=fminf(range,fmaxf(0,scroll->y));
        const bool overflow=height>0&&range>0;
        track->display=overflow?ui::Display::Flex:ui::Display::None;
        if(overflow){
            const float length=fminf(height,fmaxf(float(style.gap)*2,height*height/total));
            thumb->height=ui::px(length);thumb->top=ui::px((height-length)*scroll->y/range);
        }
    }
    return true;
}
bool inventory_grid_view_bind_slot(const InventoryGridView *g,Client &c,const InventoryModel &m,const InventoryRow &row,ui::DragSource &source,ui::DropTarget &target,const ui::ImageNode &image){
    if(!g)return true;
    for(uint32_t i=0;i<g->count;++i)if(pane_active(g->panes[i]))return bind_pane_slot(g->panes[i],c,m,row,source,target,image);
    return true;
}
bool inventory_grid_view_scroll_point(const InventoryGridView *g,ui::UiPoint *out){
    if(!g||!out||!g->count)return false;
    const auto *node=get<ui::ComputedNode>(g->world,g->root,g->ids.computed);
    if(!node||!node->visible||!node->laid_out)return false;
    const float x0=fmaxf(node->rect.x,node->clip.x),y0=fmaxf(node->rect.y,node->clip.y);
    const float x1=fminf(node->rect.x+node->rect.width,node->clip.x+node->clip.width),y1=fminf(node->rect.y+node->rect.height,node->clip.y+node->clip.height);
    if(!(x1>x0&&y1>y0))return false;
    *out={x1-(x1-x0)*.05f,(y0+y1)*.5f};return true;
}
bool inventory_grid_view_point(const InventoryGridView *g,bool stack,bool instance,uint64_t id,ui::UiPoint *out,uint64_t bag){
    if(!g)return false;
    if(stack||bag){
        for(uint32_t i=0;i<g->count;++i)if((!bag||g->panes[i]->bag==bag)&&pane_point(g->panes[i],stack,instance,id,out))return true;
        return false;
    }
    return pane_point(selected_pane(g),false,false,id,out);
}
bool inventory_grid_view_rotate(InventoryGridView *g,const Client &c,const InventoryModel &m,ui::UiDragView drag,const InventoryRow *source_slot){
    if(!g||!g->count||!drag.dragging)return false;
    const auto *src=source_pane(*g,drag.source.entity);const auto *from=src?entry_row(*src,drag.source.entity):nullptr;
    uint32_t resource=inventory_no_item;
    if(source_slot&&slot_row(m,*source_slot)&&source_slot->quantity&&equal(drag.source.token,physical_slot_source(m.target_identity,source_slot->slot,m.inventory_revision)))resource=source_slot->resource;
    else if(from&&equal(drag.source.token,entry_source(*src,*from)))resource=from->amount.resource;
    else if(source_slot&&(source_slot->key.kind==InventoryRowKind::ground_stack||source_slot->key.kind==InventoryRowKind::ground_item)&&equal(drag.source.token,physical_ground_source(m,*source_slot)))resource=source_slot->resource;
    if(resource>=c.content->resource_count)return false;
    const auto *shape=prefab_storage_footprint(*c.content->resources[resource]);if(!shape||!shape->rotatable)return false;
    if(!equal(g->rotate_scope,drag.source.token)){g->rotate_scope=drag.source.token;g->rotate=false;}
    g->rotate=!g->rotate;return true;
}
bool inventory_grid_view_highlight(InventoryGridView *g,Client &c,const InventoryModel &m,ui::UiDragView drag,
        const InventoryRow *source_slot,const InventoryRow *target_slot,InventoryStatus *out,bool quantity){
    if(!g||!out)return false;
    if(!drag.source.entity.generation||!equal(g->rotate_scope,drag.source.token)){g->rotate_scope=drag.source.token;g->rotate=false;}
    if(g->highlighted){clear_highlight(*g->highlighted,c);g->highlighted=nullptr;}
    if(!drag.dragging||!drag.target.entity.generation)return false;
    auto *source=source_pane(*g,drag.source.entity);auto *target=target_pane(*g,{drag.source,drag.target},source);
    if(!target||!pane_active(target))return false;
    const bool rotate=g->rotate&&equal(g->rotate_scope,drag.source.token);
    const auto *from=source?entry_row(*source,drag.source.entity):nullptr,*to=entry_row(*target,drag.target.entity);
    InventoryGridQuantity request{};
    const bool exact=quantity&&from&&!from->instance&&(drag.target.token.type==uint64_t(PhysicalDragToken::cell)||(to&&!to->instance));
    if(!run_grid_gesture(target,source,c,m,{drag.source,drag.target},source_slot,target_slot,rotate,out,InventoryGridMode::preview,exact?&request:nullptr))return false;
    tint_target(*target,source,c,drag,source_slot,rotate,*out);g->highlighted=target;return true;
}
InventoryStatus inventory_grid_quantity_execute(Client &c,const InventoryModel &m,const InventoryGridQuantity &q,uint64_t amount,InventoryGridMode mode){
    return exact_grid_quantity(c,m,q,amount,mode);
}
bool inventory_grid_quantity_capture(InventoryGridView *g,Client &c,const InventoryModel &m,const ui::UiDragDrop &drop,InventoryGridQuantity *out,InventoryStatus *status){
    if(!g||!out||!status)return false;
    auto *source=source_pane(*g,drop.source.entity);auto *target=target_pane(*g,drop,source);
    const auto *from=source?entry_row(*source,drop.source.entity):nullptr;
    if(!from||from->instance||!target)return false;
    const auto *to=entry_row(*target,drop.target.entity);
    const bool cell=drop.target.token.type==uint64_t(PhysicalDragToken::cell);
    if(!cell&&(!to||to->instance))return false;
    *out={};const bool rotate=g->rotate&&equal(g->rotate_scope,drop.source.token);
    const bool handled=run_grid_gesture(target,source,c,m,drop,nullptr,nullptr,rotate,status,InventoryGridMode::preview,out);
    if(handled&&out->maximum){
        // Cold dialog capture only. Preview the actual capacity/handling
        // predicates to expose the largest currently supported exact amount.
        uint64_t lower=1,upper=out->maximum;
        while(lower<upper){
            const auto middle=lower+(upper-lower)/2+1;
            if(exact_grid_quantity(c,m,*out,middle,InventoryGridMode::preview)==INVENTORY_OK)lower=middle;
            else upper=middle-1;
        }
        out->maximum=lower;
    }
    return handled;
}
bool inventory_grid_view_execute(InventoryGridView *g,Client &c,const InventoryModel &m,const ui::UiDragDrop &drop,
        const InventoryRow *source_slot,const InventoryRow *target_slot,InventoryStatus *out){
    if(!out||drop.source.token.type!=uint64_t(PhysicalDragToken::source))return false;
    if(!g){*out=INVENTORY_STALE;return true;}
    auto *source=source_pane(*g,drop.source.entity);auto *target=target_pane(*g,drop,source);
    if(!target){*out=INVENTORY_STALE;return true;}
    const bool rotate=g->rotate&&equal(g->rotate_scope,drop.source.token);
    return run_grid_gesture(target,source,c,m,drop,source_slot,target_slot,rotate,out,InventoryGridMode::commit);
}
}
