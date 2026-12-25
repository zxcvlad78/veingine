#include "client/ui/inventory_vicinity_view.hpp"
#include <stdio.h>
namespace v=veingine::examples::veinbash::client;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"%d: %s\n",__LINE__,#test);return 1;}}while(0)
int main(){
    v::InventoryModel m{};v::InventoryRow rows[4]{};m.rows=rows;m.count=m.carried_count=4;
    rows[0].key={v::InventoryRowKind::ground_item,1};rows[1].key={v::InventoryRowKind::ground_stack,2};
    rows[2].key={v::InventoryRowKind::corpse_header,3};rows[3].key={v::InventoryRowKind::storage_item,4};
    v::InventoryVicinityView view{};
    CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::ground)&&view.count==2&&v::inventory_vicinity_row(view,m,1)==rows+1);
    auto revision=view.revision;auto *buffer=view.rows;
    CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::ground)&&view.revision==revision&&view.rows==buffer);
    // Same-count canonical replacement & reorder without a model revision.
    rows[0].key={v::InventoryRowKind::storage_header,5};rows[3].key={v::InventoryRowKind::ground_item,6};
    CHECK(!v::inventory_vicinity_row(view,m,0)&&v::inventory_vicinity_rebind(view,m,v::VicinityFilter::ground)&&
          view.revision>revision&&view.count==2&&v::inventory_vicinity_row(view,m,0)==rows+1&&v::inventory_vicinity_row(view,m,1)==rows+3);
    revision=view.revision;rows[3].native_revision=9;
    CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::ground)&&view.revision==revision&&v::inventory_vicinity_row(view,m,1)->native_revision==9);
    CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::storage)&&view.revision>revision&&view.count==1&&v::inventory_vicinity_row(view,m,0)==rows);
    CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::bodies)&&view.count==1&&v::inventory_vicinity_row(view,m,0)==rows+2);
    CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::all)&&view.count==4);
    ++m.revision;CHECK(!v::inventory_vicinity_row(view,m,0)&&v::inventory_vicinity_rebind(view,m,v::VicinityFilter::all));
    m.count=m.carried_count=0;CHECK(v::inventory_vicinity_rebind(view,m,v::VicinityFilter::all)&&!view.count&&!v::inventory_vicinity_row(view,m,0));
    v::inventory_vicinity_destroy(view);CHECK(!view.rows&&!view.count);return 0;
}
