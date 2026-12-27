#pragma once

namespace nlvk {
// Decides when the Tideglass passes can be left out because everything in front of the water hides it.
// The GPU's answer for a frame arrives a few frames later, so any doubt means the water is drawn.
class HiddenWater {
public:
    static constexpr unsigned Confirm=30;   // hidden answers in a row before the first skipped frame
    static constexpr unsigned Refresh=60;   // skipped frames between two drawn ones, the remembered sky and scenery need them

    // This frame's liquid draws. Returns the number its answer has to come back with.
    unsigned frame(unsigned draws){
        if(draws>draws_)restart();   // new water came into view
        draws_=draws;
        return epoch_;
    }
    void answer(unsigned epoch,bool visible){
        if(visible)hidden_=0;
        else if(epoch==epoch_&&hidden_<Confirm)++hidden_;
    }
    // Older hidden answers no longer count.
    void restart(){++epoch_;hidden_=0;}
    // Once per frame, after frame().
    bool skip(){
        if(hidden_<Confirm||skipped_>=Refresh){skipped_=0;return false;}
        ++skipped_;
        return true;
    }
private:
    unsigned epoch_=1,draws_=0,hidden_=0,skipped_=0;
};
}
