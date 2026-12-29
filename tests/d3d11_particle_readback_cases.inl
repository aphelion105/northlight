// Script the two staging slots without depending on driver completion timing.
static void testParticleReadbacks(ID3D11Device1 *,ID3D11DeviceContext1 *) {
    struct Packet { unsigned id=0; HRESULT fence=S_OK,mapping=S_OK; };
    ParticleReadbacks<Packet> ring;
    unsigned polls=0,reads=0,consumed=0,copies=0;
    auto query=[&](const Packet &p){++polls;return p.fence;};
    auto finish=[&](unsigned id,HRESULT fence=S_OK,HRESULT mapping=S_OK) {
        ring.finish(id!=0,query,[&](Packet &p){++copies;p={id,fence,mapping};});
    };
    auto slot=[&](unsigned id) -> auto & {
        for (auto &s:ring.slots) if (s.packet.id==id) return s;
        throw std::runtime_error("Missing particle packet");
    };
    auto sample=[&] {
        return ring.sample(query,[&](const Packet &p) {
            ++reads;
            if (p.mapping==S_OK) consumed=p.id;
            return p.mapping;
        });
    };

    check(ring.selectMap("A"),"Initial particle scene");
    finish(1);
    check(ring.selectMap("B"),"Particle scene changed");
    finish(0);
    check(ring.selectMap("A") && !sample() && !reads,"No age-two particle from an earlier visit");
    finish(2,S_FALSE);
    check(!ring.selectMap("A") && !sample() && !reads,"Pending particle event");
    slot(2).packet.fence=S_OK; slot(2).packet.mapping=DXGI_ERROR_WAS_STILL_DRAWING;
    check(!sample() && reads==1,"Busy particle map preserves its packet");
    slot(2).packet.mapping=S_OK;
    check(sample() && consumed==2 && reads==2,"A repeated poll can consume the same particle packet");

    finish(3);
    finish(4,S_OK,DXGI_ERROR_WAS_STILL_DRAWING);
    check(sample() && consumed==3,"Latest busy particle permits an age-two fallback");
    slot(4).packet.mapping=S_OK;
    finish(0);
    check(sample() && consumed==4,"Age-two particle retries a busy map");
    finish(5);
    finish(6);
    check(sample() && consumed==6 && !sample(),"A newer particle supersedes an older completion");

    finish(7,E_FAIL);
    const auto before=reads;
    check(!sample() && !sample() && reads==before && !slot(7).pending,"Failed event retires without mapping");
    finish(8,S_OK,E_FAIL);
    check(!sample() && !sample() && reads==before+1 && !slot(8).pending,"Failed map retires once");

    finish(9,S_FALSE);
    finish(10,S_FALSE);
    const auto full=copies;
    ring.selectMap("B");
    finish(11);
    check(copies==full,"Scene change cannot overwrite either in-flight staging slot");
    slot(9).packet.fence=E_FAIL;
    finish(12);
    check(copies==full+1 && sample() && consumed==12,"An expired failed query releases its slot");
    check(polls>reads,"Unavailable GPU packets do not reach the CPU");
}
