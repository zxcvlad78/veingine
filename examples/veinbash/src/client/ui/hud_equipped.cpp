#include "client/ui/hud_equipped.hpp"
#include "client/app/state.hpp"
#include "client/ui/hud.hpp"
#include "simulation/economy/inventory.hpp"
#include "content/content.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
#include <stdio.h>
namespace veingine::examples::veinbash::client {
namespace {
struct Preview {
    Client &client;
    ui::UiTexture texture;
    ui::UiRect area;
    char *hover;
    size_t hover_capacity;
    uint32_t columns,capacity,count{};
    float cell,gap;
};
ui::UiRect tile(const Preview &v,uint32_t index){
    return {v.area.x+(index%v.columns)*(v.cell+v.gap),v.area.y+(index/v.columns)*(v.cell+v.gap),v.cell,v.cell};
}
bool visit(void *ctx,uint32_t,uint32_t resource){
    auto &v=*static_cast<Preview *>(ctx);
    auto &c=v.client;
    if(resource>=c.content->resource_count)return false;
    const auto index=v.count++;
    if(index>=v.capacity)return true;
    const auto box=tile(v,index);
    const auto &art=c.config->hud_art;
    hud_sprite(c.hud,v.texture,art,hud_icon(art.resource_icons,art.resource_count,c.content->resources[resource]->id,art.fallback),box,{1,1,1,1});
    if(hud_contains(box,c.mx,c.my))snprintf(v.hover,v.hover_capacity,"%s",prefab_name(*c.content->resources[resource]));
    return true;
}
}
bool hud_equipped_preview(Client &c,ecs::EcsEntity target,const InventoryLedger *stock,ui::UiRect area,char *hover,size_t hover_capacity){
    // Derived only from the actual equipment list. No slot buffers, no copied inventory authority.
    constexpr float cell=30,gap=4;
    const uint32_t columns=uint32_t(fmaxf(0,floorf((area.width+gap)/(cell+gap))));
    const uint32_t rows=uint32_t(fmaxf(0,floorf((area.height+gap)/(cell+gap))));
    if(!columns||!rows)return true;
    const auto *atlas=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    if(!atlas)return false;
    Preview preview{c,atlas->id,area,hover,hover_capacity,columns,columns*rows,0,cell,gap};
    if(!inventory_visit_equipped(stock,target,visit,&preview))return false;
    if(preview.count<=preview.capacity)return true;
    const auto box=tile(preview,preview.capacity-1);const auto &p=c.config->colors;
    const ui::UiColor panel{p.ui_panel[0],p.ui_panel[1],p.ui_panel[2],1},accent{p.ui_accent[0],p.ui_accent[1],p.ui_accent[2],1};
    char more[32]{};const uint32_t omitted=preview.count-preview.capacity+1;
    snprintf(more,sizeof(more),"+%u",omitted);
    if(hud_contains(box,c.mx,c.my))snprintf(hover,hover_capacity,"%u more equipped items. Open inventory.",omitted);
    return ui::ui_fill(c.hud,box,panel)&&ui::ui_border(c.hud,box,1,accent)&&
        hud_label(c.hud,c.font.font,{box.x+3,box.y,box.width-6,box.height},more,accent,.65f);
}
}
