// GPU time of the point shadow stages and of all timed layer stages, per PACING summary window.
// Overlapping stages count once, so the times can be compared with a frame interval, unlike a sum of stage times.
#pragma once
#include "diagnostics_switch.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace nlvk {

// Not thread safe. The layer calls it under hostLock.
class GpuStageWindow {
public:
    enum Metric{Faces,Actors,Lighting,AllStages,Metrics};
    // Which recording a query slot was filled by, and the frame it was recorded in. Zero: not tracked.
    struct Tag{uint64_t recording=0,frame=0;};
    // Raw timestamps, not yet masked to the queue's valid bits.
    struct Stage{const char* name;uint64_t begin,end;};

    // A recording that will report through resolve() or abandon().
    Tag begin(){
        if(!NorthlightDiagnostics::enabled())return {};
        const Tag tag{++lastRecording_,frame_};
        current().outstanding.push_back(tag.recording);
        return tag;
    }
    // A stage or a whole recording in the current frame that gets no timestamps.
    void untimed(){
        if(!NorthlightDiagnostics::enabled())return;
        ++current().untimed;
    }
    // complete=false: some of the recording's stages have no result.
    void resolve(Tag tag,const std::vector<Stage>& stages,bool complete,uint64_t mask,double msPerTick){
        Frame* frame=take(tag);
        if(!frame)return;
        msPerTick_=msPerTick;
        ++frame->resolved;
        frame->incomplete|=!complete;
        for(const auto& stage:stages){
            const uint64_t length=(stage.end-stage.begin)&mask;
            const int64_t begin=unwrap(stage.begin&mask,mask);
            const Interval interval{begin,begin+int64_t(length)};
            frame->stages.push_back({metricOf(stage.name),interval});
        }
    }
    // The recording never ran, so it took no GPU time.
    void abandon(Tag tag){
        if(Frame* frame=take(tag))++frame->dropped;
    }

    // At every present. windowEnds: the frame that ends here is the last of its window. A window waits for its last results
    // until the next one ends, then whatever is still missing makes its frame incomplete.
    std::vector<std::string> present(unsigned long long number,bool windowEnds){
        std::vector<std::string> lines;
        if(!started_){   // recorded before the clock of the first window started
            started_=true;
            frames_.clear();
            ++frame_;
            return lines;
        }
        current();
        ++frame_;
        settle();
        if(windowEnds){
            if(closing_){
                expire(closingEnd_);
                lines.push_back(line(closed_,closingPresent_,""));
            }
            closing_=true;closingEnd_=frame_;closingPresent_=number;
            std::swap(closed_,open_);open_.clear();
        }
        if(closing_&&(frames_.empty()||frames_.front().number>=closingEnd_)){
            lines.push_back(line(closed_,closingPresent_,""));
            closing_=false;
        }
        return lines;
    }
    // The device goes away: reports the unfinished windows, with missing results marked incomplete.
    std::vector<std::string> finish(unsigned long long number){
        std::vector<std::string> lines;
        if(!NorthlightDiagnostics::enabled()){pause();return lines;}
        if(closing_){
            expire(closingEnd_);
            lines.push_back(line(closed_,closingPresent_,""));
        }
        closing_=false;
        ++frame_;
        expire(frame_);
        if(open_.frames())lines.push_back(line(open_,number," (device destroyed)"));
        pause();
        return lines;
    }
    // Drops everything. Results of recordings from before the pause are ignored.
    void pause(){
        if(!started_&&frames_.empty())return;
        started_=closing_=false;
        frames_.clear();
        open_.clear();closed_.clear();
        ++frame_;
    }

private:
    struct Interval{int64_t begin,end;};
    // Sorted and disjoint. Intervals arrive nearly in order, so the search starts at the back.
    struct Union{
        std::vector<Interval> parts;
        void add(Interval item){
            size_t last=parts.size();
            while(last&&parts[last-1].begin>item.end)--last;
            size_t first=last;
            while(first&&parts[first-1].end>=item.begin)--first;
            if(first==last){parts.insert(parts.begin()+std::ptrdiff_t(first),item);return;}
            parts[first]={std::min(parts[first].begin,item.begin),std::max(parts[last-1].end,item.end)};
            parts.erase(parts.begin()+std::ptrdiff_t(first)+1,parts.begin()+std::ptrdiff_t(last));
        }
        double ticks()const{double total=0;for(const auto& part:parts)total+=double(part.end-part.begin);return total;}
    };
    struct Frame{
        uint64_t number=0;
        std::vector<uint64_t> outstanding;
        std::vector<std::pair<Metric,Interval>> stages;
        unsigned resolved=0,dropped=0,untimed=0;
        bool incomplete=false;
    };
    struct Window{
        std::array<Union,Metrics> time;
        std::array<unsigned long long,Metrics> calls{};
        unsigned measured=0,incomplete=0,missing=0,dropped=0,untimed=0;
        unsigned frames()const{return measured+incomplete+missing;}
        void clear(){
            for(auto& item:time)item.parts.clear();
            calls.fill(0);
            measured=incomplete=missing=dropped=untimed=0;
        }
    };

    static Metric metricOf(const char* name){
        if(!std::strcmp(name,"point shadow faces"))return Faces;
        if(!std::strcmp(name,"point shadow actors"))return Actors;
        if(!std::strcmp(name,"point shadow lighting"))return Lighting;
        return AllStages;
    }
    Frame& current(){
        if(frames_.empty()||frames_.back().number!=frame_){
            frames_.emplace_back();
            frames_.back().number=frame_;
        }
        return frames_.back();
    }
    // The frame still waiting for this recording, if any.
    Frame* take(Tag tag){
        if(!tag.recording)return nullptr;
        for(auto& frame:frames_){
            if(frame.number!=tag.frame)continue;
            const auto item=std::find(frame.outstanding.begin(),frame.outstanding.end(),tag.recording);
            if(item==frame.outstanding.end())return nullptr;
            frame.outstanding.erase(item);
            return &frame;
        }
        return nullptr;
    }
    // Queues may count in fewer than 64 bits. Picks the value nearest to the previous timestamp.
    int64_t unwrap(uint64_t value,uint64_t mask){
        const uint64_t forward=(value-uint64_t(lastTick_))&mask;
        lastTick_=int64_t(uint64_t(lastTick_)+(forward>mask/2?forward-mask-1:forward));
        return lastTick_;
    }
    // Moves the finished frames at the front into their window, oldest first.
    void settle(){
        while(!frames_.empty()&&frames_.front().number<frame_&&frames_.front().outstanding.empty()){
            const Frame& frame=frames_.front();
            Window& window=closing_&&frame.number<closingEnd_?closed_:open_;
            window.dropped+=frame.dropped;window.untimed+=frame.untimed;
            if(frame.incomplete||frame.untimed)++window.incomplete;
            else if(!frame.resolved)++window.missing;
            else{
                ++window.measured;
                for(const auto& [metric,interval]:frame.stages){
                    window.time[AllStages].add(interval);++window.calls[AllStages];
                    if(metric!=AllStages){window.time[metric].add(interval);++window.calls[metric];}
                }
            }
            frames_.pop_front();
        }
    }
    void expire(uint64_t end){
        for(auto& frame:frames_)if(frame.number<end&&!frame.outstanding.empty()){
            frame.outstanding.clear();
            frame.incomplete=true;
        }
        settle();
    }
    std::string line(const Window& window,unsigned long long number,const char* note)const{
        char text[512];
        std::snprintf(text,sizeof text,"PACING gpu stages present=%llu frames=%u measured=%u incomplete=%u missing=%u%s | ms per measured frame:",
                      number,window.frames(),window.measured,window.incomplete,window.missing,note);
        std::string out=text;
        static constexpr const char* names[Metrics]={"point shadow faces","actors","lighting","all stages"};
        for(unsigned i=0;i<Metrics;++i){
            if(window.measured)std::snprintf(text,sizeof text,"%s %s %.3f (%llu)",i?",":"",names[i],
                                             window.time[i].ticks()*msPerTick_/double(window.measured),window.calls[i]);
            else std::snprintf(text,sizeof text,"%s %s n/a",i?",":"",names[i]);
            out+=text;
        }
        std::snprintf(text,sizeof text," | dropped recordings=%u untimed stages=%u",window.dropped,window.untimed);
        return out+text;
    }

    std::deque<Frame> frames_;   // not counted in a window yet, oldest first
    Window open_,closed_;
    uint64_t lastRecording_=0,frame_=1,closingEnd_=0;   // closingEnd_: first frame after the closing window
    unsigned long long closingPresent_=0;
    bool started_=false,closing_=false;
    int64_t lastTick_=0;
    double msPerTick_=0;
};

}   // namespace nlvk
