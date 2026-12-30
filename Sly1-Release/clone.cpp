#include "clone.h"
#include "jt.h"
#include "tail.h"
#include "ik.h"
#include "rog.h"
#include "suv.h"
#include "mgv.h"
#include "jetpack.h"
#include "tank.h"
#include "lgn.h"
#include "puffer.h"
#include "rwm.h"
#include "blip.h"
#include "emitter.h"
#include "sm.h"
#include "rchm.h"
#include "bomb.h"
#include "missile.h"
#include "decoy.h"
#include "explg.h"
#include "explo.h"
#include <cstring>
#include <unordered_map>

struct LoCloneScope::Context
{
    bool presentation = false;
    std::unordered_map<LO*, LO*> objects;

    template<class T> bool Redirect(T*& pointer) const
    {
        auto found = objects.find(reinterpret_cast<LO*>(pointer));
        if (found != objects.end() && reinterpret_cast<LO*>(pointer)!=found->second) {
            pointer = reinterpret_cast<T*>(found->second);
            return true;
        }
        return false;
    }

    void FixEmission(std::shared_ptr<EMITB>& recipe) const
    {
        if (!recipe) return;
        // Recipes may be shared until their bound references become personal.
        // Repair a private copy; never redirect the source owner's skeleton,
        // collision/render targets or a second owner's spline sink in place.
        auto value=*recipe;
        bool changed=Redirect(value.emito.paloReference);
        for (auto& segment:value.emito.skelOrigin.askelp)
            for (auto*& joint:segment.apalo) changed|=Redirect(joint);
        changed|=Redirect(value.emitp.emitblip.pexploSplineTarget);
        changed|=Redirect(value.emitp.emitrip.paloRender);
        changed|=Redirect(value.emitp.emitrip.paloNextRender);
        changed|=Redirect(value.emitp.emitrip.psoTouch);
        if (changed) {
            value.cref=1;
            recipe=std::make_shared<EMITB>(std::move(value));
        }
    }

    void Fix(LO* object) const
    {
        if (FIsBasicDerivedFrom(object,CID_EXPL))
            Redirect(static_cast<EXPL*>(object)->pexplgParent);
        if (FIsBasicDerivedFrom(object,CID_EXPLO))
            FixEmission(static_cast<EXPLO*>(object)->pemitb);
        if (object->pvtlo->cid==CID_EXPLG)
            for (auto*& member:static_cast<EXPLG*>(object)->apexpl) Redirect(member);
        if (FIsBasicDerivedFrom(object,CID_BOMB)) {
            auto* bomb=static_cast<BOMB*>(object);
            Redirect(bomb->pexpl);
            for (auto*& fragment:bomb->apbrkp) Redirect(fragment);
        }
        if (object->pvtlo->cid==CID_DECOY)
            Redirect(static_cast<DECOY*>(object)->pexplDestroy);
        if (object->pvtlo->cid==CID_RCHM) {
            auto* reach=static_cast<RCHM*>(object);
            Redirect(reach->paloHost);Redirect(reach->paloTouch);
            for (auto& blend:reach->ablrch) Redirect(blend.paseg);
        }
        if (object->pvtlo->cid==CID_SM)
            for (auto& transition : static_cast<SM*>(object)->asmt) Redirect(transition.paseg);
        if (FIsBasicDerivedFrom(object, CID_ALO))
        {
            auto* alo = static_cast<ALO*>(object);
            Redirect(alo->pikh);
            for (auto& bone : alo->globset.abnd)
                Redirect(bone.palo);
            for (auto& glob : alo->globset.aglob)
            {
                if (glob.pwarpGlob)
                    Redirect(glob.pwarpGlob->pwr);
                if (glob.pwrbg)
                    Redirect(glob.pwrbg->pwr);
            }
            if (alo->pshadow)
                Redirect(alo->pshadow->pdysh);
            if (alo->palox)
            {
                auto& x = *alo->palox;
                Redirect(x.foster.paloParent);
                Redirect(x.ikj.paloIkh);
                Redirect(x.ikh.paloShoulder);
                Redirect(x.ikh.paloElbow);
                Redirect(x.ikh.paloCommon);
                Redirect(x.scj.paloSchRot);
                Redirect(x.scj.paloSchPos);
                Redirect(x.sch.paloScjStart);
                Redirect(x.sch.paloScjEnd);
                Redirect(x.sch.paloSchPrev);
                Redirect(x.sch.paloCommon);
                for (auto*& member : x.sch.apalo)
                    Redirect(member);
                Redirect(x.looker.ppntFocus);
                Redirect(x.looker.ppntTarget);
                Redirect(x.joint.paloParent);
                Redirect(x.joint.paloChild);
            }
        }
        if (FIsBasicDerivedFrom(object, CID_PO))
        {
            auto* po = static_cast<PO*>(object);
            Redirect(po->pzi.paloBag);
            Redirect(po->pzi.paloCollect);
            for (auto*& charm : po->pzi.mpccharmpaloCharm)
                Redirect(charm);
            Redirect(po->paloUseCharm);
        }
        if (FIsBasicDerivedFrom(object, CID_STEP))
        {
            auto* step = static_cast<STEP*>(object);
            Redirect(step->paloLeftFoot);
            Redirect(step->paloRightFoot);
            Redirect(step->paloLeftHand);
            Redirect(step->paloRightHand);
            Redirect(step->paloLeftHeel);
            Redirect(step->paloRightHeel);
            Redirect(step->paloLeftBall);
            Redirect(step->paloRightBall);
            Redirect(step->psoBaseXp);
            Redirect(step->psoPhys);
        }
        if (FIsBasicDerivedFrom(object, CID_JT))
        {
            auto* jt = static_cast<JT*>(object);
            // A prefab import can clone authored animation definitions into a
            // different world before cloning Sly. Redirect all typed SNIP
            // references, including animation blend arrays, through that same
            // scope. Ordinary same-world clones have no definition mappings.
            for (const auto& snip : s_asnipLoad) {
                LO* reference=nullptr;
                auto* address=reinterpret_cast<unsigned char*>(jt)+snip.ib;
                std::memcpy(&reference,address,sizeof(reference));
                Redirect(reference);
                std::memcpy(address,&reference,sizeof(reference));
            }
            for (auto*& shape : jt->mpjtspso) Redirect(shape);
            for (auto*& shape : jt->mpjthkpso) Redirect(shape);
            for (auto*& shape : jt->mpjtbspso) Redirect(shape);
            Redirect(jt->paloSkinStandard);
            Redirect(jt->paloSkinElectric);
            Redirect(jt->paloSkinFire);
            Redirect(jt->paloTool);
            Redirect(jt->paloHook);
            Redirect(jt->paloKey);
            Redirect(jt->paloShadow);
            Redirect(jt->paloGut);
            for (auto*& target : jt->paloCollectTarget) Redirect(target);
            for (auto*& hat : jt->apaloMineHat) Redirect(hat);
            Redirect(jt->plboneMineOrigin);
            Redirect(jt->pmine);
            Redirect(jt->pdecoy);
            Redirect(jt->psoSweepEffect);
            Redirect(jt->psoSmashEffect);
            Redirect(jt->psoRushEffect);
            Redirect(jt->psoDiveEffect);
            Redirect(jt->psoBallEffect);
            Redirect(jt->ptnKeyCelebration);
            Redirect(jt->ptailTail);
            Redirect(jt->ptailMask);
            Redirect(jt->sqtrmCane.palo);
        }
        if (FIsBasicDerivedFrom(object, CID_TAIL))
        {
            auto* tail = static_cast<TAIL*>(object);
            Redirect(tail->ptailFirst);
            for (auto& segment : tail->atsd)
                Redirect(segment.ptail);
        }
        if (FIsBasicDerivedFrom(object, CID_IKH))
            Redirect(static_cast<IKH*>(object)->ploTarget);
        if (object->pvtlo->cid==CID_ROV) {
            auto* vehicle=static_cast<ROV*>(object);
            Redirect(vehicle->paloTurret);Redirect(vehicle->paloProp);
            Redirect(vehicle->pemitterLeftGun);Redirect(vehicle->pemitterRightGun);
            for (auto*& emitter : vehicle->apemitterProp) Redirect(emitter);
        }
        if (FIsBasicDerivedFrom(object, CID_SUV)) {
            auto* vehicle=static_cast<SUV*>(object);
            Redirect(vehicle->paloShadow);Redirect(vehicle->psoPuncher);Redirect(vehicle->pmurray);
            Redirect(vehicle->paloFrontAxle);Redirect(vehicle->paloRearAxle);
            Redirect(vehicle->pemitterBoost);Redirect(vehicle->pexplDirt);Redirect(vehicle->pexplDust);
            for (auto& wheel : vehicle->asxp) {
                Redirect(wheel.paloWheel);Redirect(wheel.paloHub);Redirect(wheel.ppntTop);
            }
        }
        if (object->pvtlo->cid==CID_PUFFER) {
            auto* p=static_cast<PUFFER*>(object);
            Redirect(p->psmShoot);Redirect(p->psm);Redirect(p->pvolCollect);Redirect(p->pvolFire);
            for (auto*& point:p->appntFloor) Redirect(point);
            Redirect(p->paloFireGun);Redirect(p->paloFireGunTarget);Redirect(p->pemitterFire);
            Redirect(p->pemitterSpray);Redirect(p->ppntFireNatural);Redirect(p->pexploSplineTarget);
            Redirect(p->paloJt);Redirect(p->paloGut);Redirect(p->paloHead);
        }
        if (object->pvtlo->cid==CID_LGN) {
            auto* vehicle=static_cast<LGN*>(object);
            Redirect(vehicle->psm);Redirect(vehicle->paloTurret);Redirect(vehicle->paloPlatform);
            Redirect(vehicle->paloJt);Redirect(vehicle->paloGut);Redirect(vehicle->palo);
        }
        if (object->pvtlo->cid==CID_MGV) {
            auto* vehicle=static_cast<MGV*>(object);
            Redirect(vehicle->psoAimTarget);Redirect(vehicle->pblipgController);
        }
        if (object->pvtlo->cid==CID_TANK) {
            auto* vehicle=static_cast<TANK*>(object);
            Redirect(vehicle->paloJt);Redirect(vehicle->paloGut);Redirect(vehicle->paloHead);
            Redirect(vehicle->psm);Redirect(vehicle->ppntAnchor);
        }
        if (object->pvtlo->cid==CID_JETPACK) {
            auto* vehicle=static_cast<JETPACK*>(object);
            Redirect(vehicle->prwm);Redirect(vehicle->paloTargetOrigin);
            Redirect(vehicle->paloAimBasis);Redirect(vehicle->paloAimLimit);Redirect(vehicle->paloMovementBasis);
            Redirect(vehicle->paloBodyLeft);Redirect(vehicle->paloBodyRight);
            Redirect(vehicle->paloBody);Redirect(vehicle->paloEffectBasis);
            Redirect(vehicle->paloJt);Redirect(vehicle->paloEffect);
            for (auto*& thruster : vehicle->apaloThruster) Redirect(thruster);
        }
        if (FIsBasicDerivedFrom(object,CID_MISSILE)) {
            auto* missile=static_cast<MISSILE*>(object);
            Redirect(missile->psoIgnore);Redirect(missile->paloTarget);
        }
        if (object->pvtlo->cid==CID_RWM) {
            auto* weapon=static_cast<RWM*>(object);
            Redirect(weapon->rwfi.ppnt);Redirect(weapon->rwfi.pxfm);Redirect(weapon->rwfi.palo);
            Redirect(weapon->rwti.palo);Redirect(weapon->rwti.ptarget);
            Redirect(weapon->rwac.pxfm);Redirect(weapon->rwac.palo);
            Redirect(weapon->paloFireContext);Redirect(weapon->psoAmmo);
            for (auto& cache : weapon->arwc) for (auto*& ammo : cache.apso) Redirect(ammo);
        }
        if (object->pvtlo->cid==CID_BLIPG)
            Redirect(static_cast<BLIPG*>(object)->pemitter);
        if (object->pvtlo->cid==CID_EMITTER) {
            auto* emitter=static_cast<EMITTER*>(object);
            FixEmission(emitter->pemitb);
            Redirect(emitter->pblipg);Redirect(emitter->pripg);
        }
    }
};

thread_local LoCloneScope::Context* LoCloneScope::current = nullptr;

LoCloneScope::LoCloneScope(bool presentation)
{
    if (current == nullptr)
    {
        owned = std::make_unique<Context>();
        owned->presentation = presentation;
        current = owned.get();
    }
    context = current;
}
bool LoCloneScope::IsPresentation() { return current && current->presentation; }

LoCloneScope::~LoCloneScope()
{
    if (owned)
        current = nullptr;
}

void LoCloneScope::Record(LO* source, LO* target)
{
    context->objects.emplace(source, target);
}

LO* LoCloneScope::Find(LO* source) const
{
    auto found = context->objects.find(source);
    return found == context->objects.end() ? nullptr : found->second;
}

void LoCloneScope::Finish()
{
    if (owned)
        ResolveReferences();
}

void LoCloneScope::ResolveReferences()
{
    for (const auto& [source, target] : context->objects)
        context->Fix(target);
}
