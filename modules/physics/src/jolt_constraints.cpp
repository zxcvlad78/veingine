#include "jolt_internal.hpp"
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <stdlib.h>

namespace veingine::physics::jolt_detail {
namespace {
struct ExcludedPair {uint64_t key{};uint32_t refs{};};
uint64_t pair_key(uint32_t a,uint32_t b){
    return a<b?(uint64_t(a)<<32)|b:(uint64_t(b)<<32)|a;
}
// Integer hash finalizer; capacity is an explicit power of two derived
// from the joint budget. No quadratic full group/subgroup bit table.
uint32_t pair_home(uint64_t key,uint32_t mask){
    key^=key>>33;key*=UINT64_C(0xff51afd7ed558ccd);
    key^=key>>33;key*=UINT64_C(0xc4ceb9fe1a85ec53);key^=key>>33;
    return uint32_t(key)&mask;
}
// Jolt's native group-filter callback is the only SDK-specific virtual
// bridge. Its state is an ephemeral solver cache, never a serialized asset.
struct LinkedFilter final : JPH::GroupFilter {
    JPH_DECLARE_RTTI_VIRTUAL(,LinkedFilter)
    ExcludedPair *pairs{};
    uint32_t capacity{},count{};
    ~LinkedFilter() override {free(pairs);}
    bool CanCollide(const JPH::CollisionGroup &a,const JPH::CollisionGroup &b) const override;
};
JPH_IMPLEMENT_RTTI_VIRTUAL(LinkedFilter){JPH_ADD_BASE_CLASS(LinkedFilter,JPH::GroupFilter)}
uint32_t find_pair(const LinkedFilter &f,uint64_t key){
    const auto mask=f.capacity-1;
    for(uint32_t pos=pair_home(key,mask);;pos=(pos+1)&mask)
        if(!f.pairs[pos].key||f.pairs[pos].key==key)return pos;
}
bool blocked(const LinkedFilter &f,uint32_t a,uint32_t b){
    if(!f.count)return false;
    return f.pairs[find_pair(f,pair_key(a,b))].key!=0;
}
bool LinkedFilter::CanCollide(const JPH::CollisionGroup &a,const JPH::CollisionGroup &b) const{
    if(a.GetGroupFilter()!=this||b.GetGroupFilter()!=this)return true;
    return a.GetGroupID()!=b.GetGroupID()&&!blocked(*this,a.GetGroupID(),b.GetGroupID());
}
bool block(LinkedFilter &f,uint32_t a,uint32_t b,bool *changed){
    // A world with only collision-enabled joints does not pay for an
    // exclusion table. Allocate the bounded table on the first exclusion.
    if(!f.pairs){
        f.pairs=static_cast<ExcludedPair *>(calloc(f.capacity,sizeof(ExcludedPair)));
        if(!f.pairs)return false;
    }
    const auto key=pair_key(a,b);const auto pos=find_pair(f,key);
    auto &entry=f.pairs[pos];*changed=!entry.key;
    if(entry.refs==UINT32_MAX)return false;
    if(*changed){if(f.count>=f.capacity/2)return false;entry.key=key;++f.count;}
    ++entry.refs;return true;
}
bool unblock(LinkedFilter &f,uint32_t a,uint32_t b,bool *changed){
    if(!f.count)return false;
    const uint64_t key=pair_key(a,b);uint32_t hole=find_pair(f,key);
    auto &entry=f.pairs[hole];
    if(entry.key!=key||!entry.refs)return false;
    *changed=!--entry.refs;if(!*changed)return true;
    const auto mask=f.capacity-1;
    for(uint32_t pos=(hole+1)&mask;f.pairs[pos].key;pos=(pos+1)&mask){
        const auto start=pair_home(f.pairs[pos].key,mask);
        if(((pos-start)&mask)>=((pos-hole)&mask)){f.pairs[hole]=f.pairs[pos];hole=pos;}
    }
    f.pairs[hole]={};--f.count;return true;
}
struct JointSlot {
    JPH::TwoBodyConstraint *joint{};
    uint32_t a{},b{},pending{UINT32_MAX};
    bool excludes{};
};
void wake_and_refresh(Context &c,uint32_t a,uint32_t b,bool changed){
    auto &body=c.system.GetBodyInterface();
    const uint32_t endpoints[]{a,b};
    for(auto slot:endpoints){
        if(!valid_slot(c,slot))continue;
        const auto id=c.slots[slot];
        if(changed)body.InvalidateContactCache(id);
        if(body.GetMotionType(id)==JPH::EMotionType::Dynamic)body.ActivateBody(id);
    }
}
}
struct JointState {
    JointSlot *slots{};
    JPH::Constraint **pending{};
    uint32_t capacity{},pending_count{};
    JPH::Ref<LinkedFilter> filter{};
};
bool create_joints(Context &c,uint32_t capacity){
    if(!capacity)return true;
    if(capacity>UINT32_MAX/4)return false;
    JointState *j=nullptr;
    try{
        j=new JointState{};j->capacity=capacity;
        j->slots=new JointSlot[capacity]{};
        j->pending=new JPH::Constraint *[capacity]{};
        j->filter=new LinkedFilter();
        uint32_t table=2;while(table<capacity*2)table*=2;
        j->filter->capacity=table;c.joints=j;return true;
    }catch(...){if(j){delete[] j->pending;delete[] j->slots;delete j;}return false;}
}
void destroy_joints(Context &c){
    auto *j=c.joints;if(!j)return;
    // Each slot owns a native reference. Installed joints additionally
    // belong to Jolt's manager; pending joints have not entered it.
    // Always release both kinds before destroying any body.
    for(uint32_t i=0;i<j->capacity;++i){
        auto &slot=j->slots[i];if(!slot.joint)continue;
        if(slot.pending==UINT32_MAX)c.system.RemoveConstraint(slot.joint);
        slot.joint->Release();
    }
    delete[] j->pending;delete[] j->slots;delete j;c.joints=nullptr;
}
bool flush_joints(Context &c){
    auto *j=c.joints;if(!j||!j->pending_count)return true;
    // Validate the entire bounded staging list before native mutation.
    for(uint32_t i=0;i<j->pending_count;++i){
        const auto *joint=j->pending[i];if(!joint)return false;
        const auto slot=joint->GetUserData();
        if(slot>=j->capacity||j->slots[slot].joint!=joint||j->slots[slot].pending!=i)return false;
    }
    try{
        // Jolt 5.7.0 ConstraintManager::Add reserves an exact-size array.
        // One call per new batch reserves once, not once per added joint.
        // Its only allocating operation is reserve before the push loop.
        c.system.AddConstraints(j->pending,int(j->pending_count));
    }catch(...){c.failed=true;return false;}
    for(uint32_t i=0;i<j->pending_count;++i)
        j->slots[j->pending[i]->GetUserData()].pending=UINT32_MAX;
    j->pending_count=0;return true;
}
JPH::CollisionGroup linked_group(const Context &c,uint32_t slot){
    return c.joints?JPH::CollisionGroup(c.joints->filter.GetPtr(),slot,0):JPH::CollisionGroup{};
}
bool linked_collision(const Context &c,uint32_t a,uint32_t b){
    return !c.joints||!blocked(*c.joints->filter,a,b);
}
bool add_constraint(void *opaque,uint32_t i,uint32_t a,uint32_t b,const Constraint3D &p){
    auto &c=*static_cast<Context *>(opaque);auto *j=c.joints;
    if(c.failed||!j||i>=j->capacity||j->slots[i].joint||j->pending_count>=j->capacity||a==b||!valid_slot(c,a)||!valid_slot(c,b)||!constraint_valid(p))return false;
    auto &body=c.system.GetBodyInterface();
    if(body.GetMotionType(c.slots[a])!=JPH::EMotionType::Dynamic&&body.GetMotionType(c.slots[b])!=JPH::EMotionType::Dynamic)return false;
    if(!flush_bodies(c))return false;
    JPH::Ref<JPH::TwoBodyConstraint> joint;
    try{
        if(p.kind==ConstraintKind3D::point){
            JPH::PointConstraintSettings settings;settings.mSpace=JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1=position(p.anchor_a);settings.mPoint2=position(p.anchor_b);
            joint=body.CreateConstraint(&settings,c.slots[a],c.slots[b]);
        }else if(p.kind==ConstraintKind3D::fixed){
            JPH::FixedConstraintSettings settings;settings.mSpace=JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1=position(p.anchor_a);settings.mPoint2=position(p.anchor_b);
            const auto qa=rotation(p.rotation_a),qb=rotation(p.rotation_b);
            settings.mAxisX1=qa.RotateAxisX();settings.mAxisY1=qa.RotateAxisY();
            settings.mAxisX2=qb.RotateAxisX();settings.mAxisY2=qb.RotateAxisY();
            joint=body.CreateConstraint(&settings,c.slots[a],c.slots[b]);
        }else return false;
        if(joint==nullptr)return false;
        bool changed=false;
        if(!p.collide_connected&&!block(*j->filter,a,b,&changed))return false;
        // The actual native joint is created now; the slot retains it
        // and the batch is installed before the next SDK Update.
        joint->SetUserData(i);joint->AddRef();
        j->slots[i]={joint.GetPtr(),a,b,j->pending_count,!p.collide_connected};
        j->pending[j->pending_count++]=joint.GetPtr();
        wake_and_refresh(c,a,b,changed);
        return true;
    }catch(...){return false;}
}
bool remove_constraint(void *opaque,uint32_t i){
    auto &c=*static_cast<Context *>(opaque);auto *j=c.joints;
    if(!j||i>=j->capacity||!j->slots[i].joint)return false;
    const auto old=j->slots[i];bool changed=false;
    try{
        if(old.pending==UINT32_MAX)c.system.RemoveConstraint(old.joint);
        else{
            if(old.pending>=j->pending_count||j->pending[old.pending]!=old.joint){c.failed=true;return false;}
            const auto *moved=j->pending[j->pending_count-1];
            if(!moved||moved->GetUserData()>=j->capacity){c.failed=true;return false;}
            const auto moved_slot=uint32_t(moved->GetUserData());
            if(j->slots[moved_slot].joint!=moved||j->slots[moved_slot].pending!=j->pending_count-1){c.failed=true;return false;}
            --j->pending_count;
            if(old.pending!=j->pending_count){
                j->pending[old.pending]=j->pending[j->pending_count];
                j->slots[moved_slot].pending=old.pending;
            }
        }
        old.joint->Release();j->slots[i]={};
        if(old.excludes&&!unblock(*j->filter,old.a,old.b,&changed)){c.failed=true;return false;}
        wake_and_refresh(c,old.a,old.b,changed);
        return true;
    }catch(...){c.failed=true;return false;}
}
} // namespace veingine::physics::jolt_detail
