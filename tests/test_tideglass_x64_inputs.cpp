#include "tideglass_x64_inputs.h"
#include "tideglass_rain_packets.h"
#include "water_fog_range.h"
#include "tideglass_ripple_clock.h"
#include "tideglass_ground_wetness.h"
#include "tideglass_reflection_levels.h"
#include "frame/reflection_object.h"
#include <cassert>
#include <limits>

namespace {
using NorthlightTideglassX64::Contacts;

void checkRippleGrid(){
    using namespace ripples;
    assert(OriginFor(0.f)==OriginFor(.3f)&&OriginFor(0.f)!=OriginFor(.7f));
    assert(FrameSeconds(-1.f,-1.f,.25)==.25&&FrameSeconds(2.f,-1.f,.25)==0.&&FrameSeconds(2.f,2.f,.25)==0.);
    assert(FrameSeconds(2.5f,2.f,9.)==.5&&FrameSeconds(1.f,2.f,9.)==0.);

    const float origin[2]={-76.8f,-76.8f};
    GridState grid;
    auto plan=AdvanceGrid(grid,origin,1.,false);
    assert(plan.clear&&plan.passes==0&&grid.valid&&grid.backlog==0.);
    plan=AdvanceGrid(grid,origin,.05001,false);
    assert(!plan.clear&&plan.passes==3&&!plan.transportOnly);
    plan=AdvanceGrid(grid,origin,2.,false);
    assert(plan.passes==kMaxRippleStepsPerFrame&&grid.backlog<kRippleStepSeconds);

    GridState fast{true,{origin[0],origin[1]},0.};
    int steps=0;
    for(int frame=0;frame<600;++frame){
        const auto next=AdvanceGrid(fast,origin,1./300.,false);
        assert(fast.backlog>=0.);
        steps+=next.transportOnly?0:next.passes;
    }
    assert(steps>=119&&steps<=120);
    fast.backlog=0;
    plan=AdvanceGrid(fast,origin,0.,false);
    assert(plan.passes==0);
    plan=AdvanceGrid(fast,origin,0.,true);
    assert(plan.passes==1&&plan.transportOnly);
    const float moved[2]={origin[0]+.6f,origin[1]};
    plan=AdvanceGrid(fast,moved,0.,false);
    assert(plan.passes==1&&plan.transportOnly&&std::fabs(plan.shift[0]-4.f)<1e-3f&&plan.shift[1]==0.f);

    WaterMover mover{{1.f,2.f,3.f},.25f,.5f,1u};
    float rows[kRippleRows][4];
    const GridPlan two{false,false,2,{4.f,0.f}};
    StepRows(rows,WaterPhysics(1.f),fast,two,0,10.f,&mover,1);
    assert(rows[1][2]==4.f&&rows[2][0]==1.f&&rows[2][1]==1.f&&rows[2][2]==0.f&&rows[3][0]==10.f);
    assert(rows[4][2]==3.f&&rows[4][3]==.5f&&rows[20][0]==.25f&&rows[20][1]==1.f&&rows[36][1]==kContactFoamFade);
    StepRows(rows,WaterPhysics(1.f),fast,two,1,10.f,&mover,1);
    assert(rows[1][2]==0.f&&rows[2][1]==0.f&&rows[3][0]>10.f);
    const auto slime=SlimePhysics(.6f,1.f,0.f);
    assert(slime.damping<kRippleDamping&&slime.viscosity>0.f&&!slime.usesGround);

    const float away[2]={origin[0]+kRippleArea,origin[1]};
    plan=AdvanceGrid(grid,away,.01,false);
    assert(plan.clear&&plan.passes==0);
}

void checkContacts(){
    constexpr unsigned Water=1,Slime=3;
    const float camera[3]={};
    WaterMover out[kWaterMaxMovers];
    const auto pool=[](const float* at){return at[0]<20.f?Contacts::Surface{Water,-1.f}:Contacts::Surface{Slime,-3.f};};
    const auto swim=[&](Contacts& contacts,float x,float z,unsigned now){
        const float root[]={x,0.f,z};
        contacts.sample(root,1,camera,now,pool);
        return contacts.movers(Water,out);
    };
    Contacts contacts;
    assert(swim(contacts,5.f,-1.f,1000)==0);
    assert(swim(contacts,5.25f,-1.f,1050)==1&&out[0].continuous&&out[0].strength>0.f&&out[0].position[0]>5.25f);
    assert(contacts.movers(Slime,out)==0);

    // Stops: the wake ends, then slow rings.
    unsigned now=1050;
    int rings=0,wakes=0;
    for(int i=0;i<60;++i)if(swim(contacts,5.25f,-1.f,now+=50)){(out[0].continuous?wakes:rings)++;}
    assert(wakes>0&&wakes<15&&rings>=2&&rings<=3);

    // In the air, on the sea floor, and on dry land.
    assert(swim(contacts,5.5f,1.f,now+=50)==0);
    contacts.reset();
    swim(contacts,5.f,-4.5f,now+=50);
    assert(swim(contacts,5.25f,-4.5f,now+=50)==0);
    const float dry[]={5.5f,0.f,-1.f};
    contacts.sample(dry,1,camera,now+=50,[](const float*){return Contacts::Surface{};});
    assert(contacts.movers(Water,out)==0);

    // A root that comes back after a pause, or somewhere else, does not count as a swim between the two places.
    contacts.reset();
    swim(contacts,5.f,-1.f,now+=50);
    assert(swim(contacts,7.f,-1.f,now+=Contacts::ForgetMs+1)==0);
    assert(swim(contacts,17.f,-1.f,now+=50)==0);
    contacts.reset();
    assert(contacts.movers(Water,out)==0&&swim(contacts,17.3f,-1.f,now+=50)==0);

    // A prop never moves. A rider, a mount and a weapon are one contact. Water and slime stay apart.
    contacts.reset();
    for(unsigned i=0;i<5;++i){
        const float x=float(i)*.3f;
        const float roots[]={10.f,8.f,-1.f, 5.f+x,0.f,-1.1f, 5.f+x,.2f,-.6f, 5.4f+x,0.f,-.9f, 25.f+x,0.f,-3.f, 60.f+x,0.f,-1.f};
        contacts.sample(roots,6,camera,now+=50,pool);
    }
    assert(contacts.movers(Water,out)==1&&out[0].position[2]==-1.1f);
    assert(contacts.movers(Slime,out)==1&&out[0].position[0]>25.f&&out[0].position[0]<30.f);

    // A fall into the water splashes once.
    contacts.reset();
    swim(contacts,5.f,2.f,now+=50);swim(contacts,5.2f,1.f,now+=50);
    assert(swim(contacts,5.4f,-.4f,now+=50)==1&&!out[0].continuous&&out[0].strength>.2f);
    assert(swim(contacts,5.6f,-1.6f,now+=50)==1&&out[0].continuous);

    contacts.reset();
    std::vector<float> crowd;
    for(unsigned frame=0;frame<3;++frame){
        crowd.clear();
        for(int i=0;i<25;++i)crowd.insert(crowd.end(),{1.f+frame*.3f,float(i-12)*1.5f,-1.f});
        contacts.sample(crowd.data(),25,camera,now+=50,pool);
    }
    assert(contacts.movers(Water,out)==kWaterMaxMovers);
    for(const auto& mover:out)assert(std::fabs(mover.position[1])<=12.f);
}

void checkRippleView(){
    NorthlightTideglassX64::RippleView before{"Azeroth",320,180},same=before,other{"Kalimdor",320,180},wide{"Azeroth",640,180};
    assert(!same.breaks(before,.1)&&!std::strcmp(same.breaks(before,6.),"gap"));
    assert(!std::strcmp(other.breaks(before,.1),"map")&&!std::strcmp(wide.breaks(before,.1),"resize"));
}

void checkGroundWetness(){
    const auto within=[](float a,float b){return std::fabs(a-b)<1e-3f;};
    using NorthlightTideglass::GroundWetness;
    GroundWetness ground;
    std::uint64_t now=5000;
    const auto run=[&](GroundWetness& state,float rain,unsigned ticks,const char* map="Azeroth"){
        for(unsigned i=0;i<ticks;++i)state.advance(map,now+=250,rain,90.f,240.f);
    };
    run(ground,1.f,1);
    assert(ground.value()==0.f&&ground.rain()==1.f);
    run(ground,1.f,4*45);assert(within(ground.value(),.5f));
    GroundWetness drizzle;
    run(drizzle,.5f,1+4*90);assert(within(drizzle.value(),.5f));
    run(ground,1.f,4*60);assert(ground.value()==1.f);
    run(ground,0.f,4*120);assert(within(ground.value(),.5f)&&ground.rain()==0.f);
    run(ground,0.f,4*240);assert(ground.value()==0.f);

    // A long pause counts as one second, a clock that stands still or runs back as nothing.
    run(ground,1.f,4*9);const float before=ground.value();
    ground.advance("Azeroth",now+=60000,1.f,90.f,240.f);assert(within(ground.value(),before+1.f/90.f));
    const float held=ground.value();
    ground.advance("Azeroth",now,1.f,90.f,240.f);ground.advance("Azeroth",now-=500,1.f,90.f,240.f);
    assert(ground.value()==held);

    ground.advance("",now+=1000,1.f,90.f,240.f);assert(within(ground.value(),held+1.f/90.f));
    ground.advance("Northrend",now+=1000,1.f,90.f,240.f);assert(ground.value()==0.f);
    run(ground,1.f,4,"Northrend");assert(within(ground.value(),1.f/90.f));

    // Two devices keep their own state, and a frame counts once however often it's asked for.
    GroundWetness first,second;
    for(std::uint64_t frame=1;frame<=10;++frame)for(int pass=0;pass<3;++pass){
        assert(first.advanceOnce(frame,"Azeroth",frame*1000+pass*300,1.f,90.f,240.f)==(pass==0));
        if(frame<=4)second.advanceOnce(frame,"Azeroth",frame*1000+pass*300,1.f,90.f,240.f);
    }
    assert(within(first.value(),9.f/90.f)&&within(second.value(),3.f/90.f));
}
}

int main(){
    {
        using namespace NorthlightTideglass;
        RainPackets packets;
        RainVertex data[6]{};
        for(unsigned i=0;i<6;++i)
            data[i]={i<3?1.f:100.f,2,3,(i%3)<<24,.5f,.75f};
        const float eye[]={0,0,2};
        std::vector<WaterSplash> hits;
        assert(packets.capture(data,2,10.,.25f));
        packets.sample(10.,eye,hits);assert(hits.empty());
        assert(packets.capture(data,2,10.512,.75f));
        data[1].corner=0;
        assert(!packets.capture(data,2,10.512,.75f));
        packets.sample(10.512,eye,hits);
        assert(hits.size()==1&&hits[0].x==1&&hits[0].z==3&&std::abs(hits[0].age-.25f)<.001f);
        packets.sample(11.,eye,hits);assert(hits.size()==1);
        packets.sample(13.,eye,hits);assert(hits.empty());

        // GPU-visible memory is slow to read, and the game draws the same packet for many frames.
        data[1].corner=1u<<24;
        unsigned copied=0;
        const auto upload=[&](unsigned first,unsigned count,RainVertex* out){
            copied+=count;std::memcpy(out,data+first,count*sizeof *out);return true;
        };
        RainPackets shared;
        assert(shared.capture(upload,2,20.,.25f)&&copied>=6);
        copied=0;
        assert(shared.capture(upload,2,20.512,.75f)&&copied==3);
        shared.sample(20.512,eye,hits);assert(hits.size()==1&&hits[0].x==1);
    }
    using namespace NorthlightTideglassX64;
    checkRippleGrid();
    checkContacts();
    checkRippleView();
    checkGroundWetness();
    assert(goldenHour(0.f)==0.f&&goldenHour(.5f)==0.f);
    assert(goldenHour(6.f/24.f)>.9f&&goldenHour(21.f/24.f)>.9f);
    assert(goldenHour(4.5f/24.f)>0.f&&goldenHour(4.5f/24.f)<.1f);

    const auto range=NorthlightWater::fogRange(-.125f,1.5f,100.f);
    assert(range.start==4.f && range.end==12.f);
    const auto disabled=NorthlightWater::fogRange(0.f,1.f,100.f);
    assert(disabled.start==100.f && disabled.end==200.f);
    const auto invalid=NorthlightWater::fogRange(-1.f,std::numeric_limits<float>::infinity(),{4.f,9.f});
    assert(invalid.start==4.f && invalid.end==9.f);
    struct Settings {int waterAtmosphere=2;bool waterGameFog=true;} settings;
    float row[4]{};
    for(float forward:{1.f,-1.f}){
        const auto fog=NorthlightWater::surfaceFog(-.125f*forward,1.5f,4.f,forward);
        fog.controls(settings,row);
        assert(row[0]==1&&row[1]==4&&row[2]==-.125f&&row[3]==1.5f);
        assert(std::pow(8.f*row[2]+row[3],row[1])==.0625f);
        assert(4.f*row[2]+row[3]==1&&12.f*row[2]+row[3]==0);
    }
    NorthlightWater::surfaceFog(0.f,1.f,4.f).controls(settings,row);
    assert(!row[0]&&row[1]==1&&row[2]==0&&row[3]==1);
    settings.waterGameFog=false;
    NorthlightWater::surfaceFog(-.125f,1.5f,4.f).controls(settings,row);
    assert(!row[0]&&row[2]==0&&row[3]==1);
    float ramp[]={.125f,1.5f,4.f,1.f}, rgb[]={.5f,.2f,1.f};
    const auto measured=NorthlightWater::observedSurfaceFog(ramp,rgb,-1);
    assert(measured.valid()&&measured.color==0xff8033ff&&measured.end==12.f);
    ramp[3]=0;assert(!NorthlightWater::observedSurfaceFog(ramp,rgb,-1).valid());

    RippleClock clock;
    assert(clock.advance(1000)==0);
    assert(clock.advance(1008)==0);
    assert(clock.advance(1017)==1);
    assert(clock.advance(1017)==0);
    assert(clock.advance(1034)==1);
    assert(clock.advance(2050)==4);
    assert(clock.advance(2051)==0);
    RippleClock wrap;
    assert(wrap.advance(UINT32_MAX-9)==0);
    assert(wrap.advance(8)==1);

    ReflectionLevels levels;
    levels.add(40.0f,5.0f);
    levels.add(18.0f,4.0f);
    levels.add(18.1f,3.0f);
    levels.add(30.0f,7.0f);
    levels.add(33.0f,6.0f);
    levels.add(10.0f,1.0f);
    levels.add(15.0f,8.0f);
    levels.add(std::numeric_limits<float>::infinity(),0.0f);
    assert(levels.count==levels.limit);
    assert(levels.heights[0]==10.0f&&levels.heights[1]==18.1f&&levels.heights[2]==40.0f&&levels.heights[3]==33.0f);

    Inputs inputs;
    inputs.materials[0]={1,WaterHostLiquidMagma,-2};
    inputs.materials[1]={2,WaterHostLiquidSlime,-1};
    inputs.materials[2]={3,WaterHostLiquidMagma,-1};
    inputs.materials[3]={3,WaterHostLiquidSlime,-1};
    inputs.materialCount=4;
    assert(inputs.material(1).ramp==-2);
    assert(inputs.material(2).kind==WaterHostLiquidSlime);
    assert(inputs.material(3).kind==WaterHostLiquidUnknown);
    assert(inputs.material(4).kind==WaterHostLiquidUnknown);

    inputs.shipCount=1;
    auto& ship=inputs.ships[0];
    ship={42,{100,50,0},10};
    Wakes wakes;
    auto sample=[&](unsigned now){
        WaterFrameValues frame{};
        wakes.sample(inputs,now,frame);
        return frame;
    };
    assert(sample(1000).boatCount==0);
    ship.position[0]=110;
    auto output=sample(2000);
    assert(output.boatCount==1&&output.boats[0].direction[0]==1);
    const auto& trail=output.boats[0].trail;
    assert(output.boats[0].trailCount==2&&trail[0].x==110&&trail[1].x==100);
    assert(trail[1].age==1.f&&trail[1].speed==10);
    ship.speed=0;
    output=sample(3000);
    assert(output.boatCount==1&&output.boats[0].speed==7.5f);
    assert(output.boats[0].trail[0].age==1.f&&output.boats[0].trail[0].speed==10.f);
    inputs.shipCount=0;
    output=sample(4000);
    assert(output.boatCount==1&&output.boats[0].speed==0.f);
    assert(output.boats[0].trail[0].age==2.f&&std::fabs(output.boats[0].trail[1].age-3.f)<.00001f);
    inputs.shipCount=1;
    ship.speed=10;
    ship.position[0]=300;
    assert(sample(5000).boatCount==0);
    ship.position[0]=310;
    assert(sample(9500).boatCount==0);
    ship.position[0]=900;
    assert(sample(9700).boatCount==0);
    ship.position[0]=320;
    ship.speed=std::numeric_limits<float>::infinity();
    assert(sample(10000).boatCount==0);
    wakes.reset();
    ship.speed=10;
    assert(sample(11000).boatCount==0);
    ship.position[0]=328;
    assert(sample(12000).boatCount==1);
    inputs.shipCount=0;
    assert(sample(57000).boatCount==1);
    assert(sample(57001).boatCount==0);

    // Transport reflections: only ships whose route time just moved, near the camera, with a verified pose.
    inputs={};
    inputs.shipCount=2;
    auto& close=inputs.ships[0];
    auto& distant=inputs.ships[1];
    const float pose[16]={2,0,0,0, 0,2,0,0, 0,0,2,0, 1000,0,0,1};
    close.guid=0x1fc0000000000001;close.display=7087;close.routeTime=100;std::copy_n(pose,16,close.transform);
    distant=close;distant.guid=0x1fc0000000000002;distant.transform[12]=2000;
    Transports transports;
    auto objects=[&](unsigned now){
        WaterHostWorldFrame frame{};
        frame.reflectionObjectCount=9;
        transports.sample(inputs,now,frame);
        return frame;
    };
    assert(objects(1000).reflectionObjectCount==0);
    assert(objects(1100).reflectionObjectCount==0);
    close.routeTime=distant.routeTime=200;
    auto frame=objects(1200);
    assert(frame.reflectionObjectCount==1&&frame.reflectionObjects[0].identity==close.guid&&
           frame.reflectionObjects[0].display==7087&&frame.reflectionObjects[0].transform[0]==2&&
           frame.reflectionObjects[0].transform[12]==1000);
    assert(objects(2199).reflectionObjectCount==1);
    assert(objects(2200).reflectionObjectCount==0);
    close.display=0;close.routeTime=300;
    assert(objects(2300).reflectionObjectCount==0);
    close.display=7087;close.routeTime=400;
    assert(objects(2400).reflectionObjectCount==1);
    inputs.shipCount=0;
    objects(6500);
    inputs.shipCount=1;close.routeTime=500;
    assert(objects(6600).reflectionObjectCount==0);
    // A ship the object manager knows (the server may move it) needs no route time change, only the range.
    close.known=distant.known=true;inputs.shipCount=2;
    frame=objects(6700);
    assert(frame.reflectionObjectCount==1&&frame.reflectionObjects[0].identity==close.guid);
    assert(objects(60000).reflectionObjectCount==1);
    close.display=0;
    assert(objects(60100).reflectionObjectCount==0);

    // The Vulkan layer takes the poses themselves. A docked ship stays, a moving one is always where the client has it.
    const float eye[3]={0,0,0};
    ReflectionObject selected[kMaxReflectionObjects];
    close.display=7087;
    for(unsigned tick=0;tick<5;++tick)assert(transports.select(inputs,60200+tick*1000,eye,selected)==1&&selected[0].transform[12]==1000);
    for(float x:{990.f,980.f}){
        close.transform[12]=x;
        assert(transports.select(inputs,66000,eye,selected)==1&&selected[0].identity==close.guid&&selected[0].transform[12]==x);
    }
    close.transform[12]=kReflectionObjectRange;
    assert(transports.select(inputs,66100,eye,selected)==1);
    close.transform[12]=kReflectionObjectRange+1;
    assert(transports.select(inputs,66100,eye,selected)==0);
    // Another map: a ship that is only listed must move again before it counts.
    close.transform[12]=1000;close.known=false;close.routeTime=900;
    transports.select(inputs,66200,eye,selected);
    close.routeTime=901;
    assert(transports.select(inputs,66300,eye,selected)==1);
    transports.reset();
    assert(transports.select(inputs,66400,eye,selected)==0);
    // Poses a source-linked client gives directly come first and need no proof.
    inputs.transportCount=1;
    inputs.transports[0]={77,8254,{1,0,0,0, 0,1,0,0, 0,0,1,0, 5,6,7,1}};
    assert(transports.select(inputs,66500,eye,selected)==1&&selected[0].identity==77&&selected[0].transform[13]==6);

    // x86 and source-linked clients share the bounded selection and scale normalization.
    {
        ReflectionObject nearby[kMaxReflectionObjects]{};
        const float camera[3]={0,0,0};
        unsigned count=0;
        ReflectionObject ferry{99,7446,{0,2,0,0, -2,0,0,0, 0,0,2,0, 10,20,0,1}};
        assert(SetReflectionObjectScale(ferry,2) && ferry.transform[1]==2 && ferry.transform[4]==-2);
        assert(ferry.transform[12]==10 && ferry.transform[13]==20);
        for(unsigned i=0;i<kMaxReflectionObjects;++i){
            ReflectionObject other{i+1,7087,{1,0,0,0, 0,1,0,0, 0,0,1,0, float(100+i),0,0,1}};
            KeepNearestReflectionObject(nearby,count,camera,other);
        }
        assert(count==kMaxReflectionObjects);
        auto outside=ferry;outside.transform[12]=kReflectionObjectRange+1;
        KeepNearestReflectionObject(nearby,count,camera,outside);
        assert(nearby[count-1].display==7087);
        KeepNearestReflectionObject(nearby,count,camera,ferry);
        assert(count==kMaxReflectionObjects && nearby[count-1].identity==ferry.identity);
    }

    // The core's live display slots follow the displays nearest the camera.
    {
        ReflectionObject live[6]{};
        const float camera[3]={0,0,0};
        auto place=[&](unsigned i,std::uint32_t display,float x){
            live[i]={i+1ull,display,{1,0,0,0, 0,1,0,0, 0,0,1,0, x,0,0,1}};
        };
        auto has=[](const std::array<std::uint32_t,4>& slots,std::uint32_t display){
            return std::find(slots.begin(),slots.end(),display)!=slots.end();
        };
        place(0,10,1000);place(1,11,900);place(2,12,800);place(3,13,700);
        std::array<std::uint32_t,4> slots{};
        SelectLiveDisplays(slots,live,4,camera);
        assert(has(slots,10)&&has(slots,11)&&has(slots,12)&&has(slots,13));
        // A nearer display takes the farthest one's slot; the others keep theirs.
        const auto before=slots;
        place(4,14,100);
        SelectLiveDisplays(slots,live,5,camera);
        assert(has(slots,14)&&!has(slots,10));
        for(unsigned i=0;i<4;++i)if(before[i]!=10)assert(slots[i]==before[i]);
        // A repeated display counts once, and a frame without objects keeps the slots.
        place(5,14,50);
        const auto settled=slots;
        SelectLiveDisplays(slots,live,6,camera);
        assert(slots==settled);
        SelectLiveDisplays(slots,live,0,camera);
        assert(slots==settled);
        // Invalid poses are ignored.
        live[4].transform[15]=0;live[5].transform[15]=0;
        SelectLiveDisplays(slots,live,6,camera);
        assert(has(slots,10)&&!has(slots,14));
    }
}
