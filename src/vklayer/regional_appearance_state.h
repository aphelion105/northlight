#pragma once

#include "../sky/grade_lut_worker.h"

struct StockAppearance {
    std::mutex lock;
    bool supported=false,waiting=false,logged=false;
    unsigned uploads=0;
    NorthlightTone::BakeKeys requested{};
    NorthlightGradeLut::Worker worker;
};
