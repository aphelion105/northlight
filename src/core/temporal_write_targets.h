#pragma once

namespace NorthlightTemporalTargets {
enum class Plane { Color, Distance };

// Prepare just the outputs of a temporal pass. An absent plane is not
// consumed, and a previously published plane may still be read by another
// pass. Roll back only allocations made by this attempt. Callers serialize
// publication and select the writable slot before entering this helper.
template<class Image,class Ready,class Create,class Release>
bool ensure(Image* color,Image* distance,Ready ready,Create create,Release release){
    const bool needColor=color&&!ready(*color);
    if(needColor&&!create(*color,Plane::Color)){
        release(*color);
        return false;
    }
    if(distance&&!ready(*distance)&&!create(*distance,Plane::Distance)){
        release(*distance);
        if(needColor)release(*color);
        return false;
    }
    return true;
}
} // namespace NorthlightTemporalTargets
